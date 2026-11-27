#include "txt_book.h"

#include "Utf8.h"
#include "epub_text.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <nvs.h>

#define TAG "TxtBook"

namespace {

constexpr const char* kNvsNamespace = "reader";
constexpr const char* kCacheDir = "/sd/.inkdesk"; // converted EPUB text

// NVS keys are at most 15 characters: "p" + 8 hex digits of FNV-1a(path).
std::string PositionKey(const std::string& path) {
    uint32_t h = 2166136261u;
    for (unsigned char c : path) {
        h ^= c;
        h *= 16777619u;
    }
    char key[16];
    snprintf(key, sizeof(key), "p%08lx", static_cast<unsigned long>(h));
    return key;
}

std::string Utf16ToUtf8(const std::string& in, bool big_endian) {
    std::string out;
    out.reserve(in.size() * 3 / 2);
    for (size_t i = 0; i + 1 < in.size(); i += 2) {
        auto unit = [&](size_t at) -> uint32_t {
            const auto a = static_cast<uint8_t>(in[at]), b = static_cast<uint8_t>(in[at + 1]);
            return big_endian ? (a << 8 | b) : (b << 8 | a);
        };
        uint32_t cp = unit(i);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 3 < in.size()) {
            const uint32_t lo = unit(i + 2);
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                i += 2;
            }
        }
        utf8AppendCodepoint(cp, out);
    }
    return out;
}

// CRLF / CR to LF, tabs to spaces, other control characters dropped.
void NormaliseLineEnds(std::string& s) {
    size_t w = 0;
    for (size_t r = 0; r < s.size(); ++r) {
        char c = s[r];
        if (c == '\r') {
            if (r + 1 < s.size() && s[r + 1] == '\n') continue;
            c = '\n';
        } else if (c == '\t') {
            c = ' ';
        } else if (static_cast<unsigned char>(c) < 0x20 && c != '\n') {
            continue;
        }
        s[w++] = c;
    }
    s.resize(w);
}

std::string TitleFromPath(const std::string& path) {
    size_t slash = path.find_last_of('/');
    std::string name = path.substr(slash == std::string::npos ? 0 : slash + 1);
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) name.resize(dot);
    return name;
}

} // namespace

void TxtBook::Release() {
    // Free the previous book before loading the next one: two multi-megabyte
    // texts at once can exhaust PSRAM.
    std::string().swap(text_);
    std::vector<TocEntry>().swap(toc_);
    path_.clear();
    title_.clear();
}

bool TxtBook::Open(const std::string& path) {
    Release();
    if (IsEpubPath(path)) return OpenEpub(path);
    const int64_t t0 = esp_timer_get_time();
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) {
        ESP_LOGW(TAG, "cannot open %s", path.c_str());
        return false;
    }
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0 || static_cast<size_t>(size) > kMaxBytes) {
        ESP_LOGW(TAG, "%s: size %ld not supported (max %u)", path.c_str(), size, static_cast<unsigned>(kMaxBytes));
        fclose(f);
        return false;
    }
    std::string raw;
    raw.resize(static_cast<size_t>(size));
    const size_t got = fread(raw.data(), 1, raw.size(), f);
    fclose(f);
    raw.resize(got);
    const int64_t t1 = esp_timer_get_time();

    if (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xFF && static_cast<uint8_t>(raw[1]) == 0xFE) {
        raw = Utf16ToUtf8(raw.substr(2), false);
    } else if (raw.size() >= 2 && static_cast<uint8_t>(raw[0]) == 0xFE && static_cast<uint8_t>(raw[1]) == 0xFF) {
        raw = Utf16ToUtf8(raw.substr(2), true);
    } else if (raw.size() >= 3 && memcmp(raw.data(), "\xEF\xBB\xBF", 3) == 0) {
        raw.erase(0, 3);
    }
    NormaliseLineEnds(raw); // also drops NUL and other control characters
    // NFC in place (it only shrinks): decomposed Vietnamese is common from
    // macOS and some converters. Avoids a second copy of a large book.
    utf8ComposeNfcInPlace(raw.data());
    raw.resize(strlen(raw.c_str()));
    text_ = std::move(raw);
    path_ = path;
    title_ = TitleFromPath(path);
    ESP_LOGI(TAG, "%s: %u bytes read in %lld ms, prepared in %lld ms", title_.c_str(), static_cast<unsigned>(got),
             static_cast<long long>((t1 - t0) / 1000), static_cast<long long>((esp_timer_get_time() - t1) / 1000));
    return true;
}

bool IsEpubPath(const std::string& path) {
    if (path.size() < 5) return false;
    std::string ext = path.substr(path.size() - 5);
    for (char& c : ext) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return ext == ".epub";
}

bool TxtBook::OpenEpub(const std::string& path) {
    // The converted text is cached on the card: converting a large book takes
    // seconds, reopening the cache does not. Bump kCacheVersion whenever the
    // conversion changes (saved positions are byte offsets into this text).
    // Cache layout: title '\n' toc-count '\n' {offset '\t' depth '\t' label '\n'} text
    constexpr int kCacheVersion = 2;
    struct stat st = {};
    if (stat(path.c_str(), &st) != 0) {
        ESP_LOGW(TAG, "cannot open %s", path.c_str());
        return false;
    }
    mkdir(kCacheDir, 0775);
    char cache[96];
    snprintf(cache, sizeof(cache), "%s/%s-%lx-v%d.txt", kCacheDir, PositionKey(path).c_str() + 1,
             static_cast<unsigned long>(st.st_size), kCacheVersion);
    toc_.clear();

    const int64_t t0 = esp_timer_get_time();
    if (FILE* f = fopen(cache, "rb")) {
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fseek(f, 0, SEEK_SET);
        std::string all(static_cast<size_t>(size > 0 ? size : 0), '\0');
        const size_t got = fread(all.data(), 1, all.size(), f);
        fclose(f);
        size_t pos = 0;
        auto next_line = [&](std::string& line) {
            const size_t nl = all.find('\n', pos);
            if (nl == std::string::npos) return false;
            line = all.substr(pos, nl - pos);
            pos = nl + 1;
            return true;
        };
        std::string title, count_line, entry;
        bool ok = got == all.size() && next_line(title) && next_line(count_line);
        const long count = ok ? strtol(count_line.c_str(), nullptr, 10) : 0;
        for (long i = 0; ok && i < count; ++i) {
            ok = next_line(entry);
            const size_t t1 = entry.find('\t'), t2 = entry.find('\t', t1 + 1);
            if (!ok || t1 == std::string::npos || t2 == std::string::npos) {
                ok = false;
                break;
            }
            toc_.push_back({static_cast<size_t>(strtoul(entry.c_str(), nullptr, 10)),
                            static_cast<int>(strtol(entry.c_str() + t1 + 1, nullptr, 10)), entry.substr(t2 + 1)});
        }
        if (ok) {
            title_ = title;
            all.erase(0, pos); // in place: no second copy of the book
            text_ = std::move(all);
            path_ = path;
            ESP_LOGI(TAG, "%s: cached text %u bytes, %u TOC entries in %lld ms", title_.c_str(),
                     static_cast<unsigned>(text_.size()), static_cast<unsigned>(toc_.size()),
                     static_cast<long long>((esp_timer_get_time() - t0) / 1000));
            return true;
        }
        toc_.clear();
    }

    EpubText epub;
    if (!EpubToText(path, epub)) return false;
    // epub_text already NFC-composes and normalises: TOC offsets depend on it.
    text_ = std::move(epub.text);
    toc_ = std::move(epub.toc);
    title_ = epub.title.empty() ? TitleFromPath(path) : utf8ComposeNfc(epub.title);
    for (char& c : title_) {
        if (c == '\n') c = ' ';
    }
    path_ = path;
    if (FILE* f = fopen(cache, "wb")) {
        bool ok = fprintf(f, "%s\n%u\n", title_.c_str(), static_cast<unsigned>(toc_.size())) > 0;
        for (const TocEntry& e : toc_) {
            std::string label = e.label;
            for (char& c : label) {
                if (c == '\n' || c == '\t') c = ' ';
            }
            ok = ok && fprintf(f, "%u\t%d\t%s\n", static_cast<unsigned>(e.offset), e.depth, label.c_str()) > 0;
        }
        ok = ok && fwrite(text_.data(), 1, text_.size(), f) == text_.size();
        fclose(f);
        if (!ok) remove(cache); // never keep a truncated cache
    }
    ESP_LOGI(TAG, "%s: EPUB converted in %lld ms", title_.c_str(),
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return true;
}

void TxtBook::OpenText(std::string text, std::string title) {
    toc_.clear();
    NormaliseLineEnds(text);
    text_ = utf8ComposeNfc(text);
    title_ = std::move(title);
    path_.clear();
}

size_t TxtBook::LoadPosition() const {
    if (path_.empty()) return 0;
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) return 0;
    uint32_t pos = 0;
    nvs_get_u32(h, PositionKey(path_).c_str(), &pos);
    nvs_close(h);
    if (pos >= text_.size()) return 0;
    // Never resume in the middle of a UTF-8 sequence.
    while (pos > 0 && (static_cast<uint8_t>(text_[pos]) & 0xC0) == 0x80) --pos;
    return pos;
}

void TxtBook::SavePosition(size_t offset) const {
    if (path_.empty()) return;
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, PositionKey(path_).c_str(), static_cast<uint32_t>(offset));
    nvs_commit(h);
    nvs_close(h);
}

void SaveLastBookPath(const std::string& path) {
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "last", path.c_str());
    nvs_commit(h);
    nvs_close(h);
}

std::string LoadLastBookPath() {
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) return {};
    char buf[300];
    size_t len = sizeof(buf);
    std::string out;
    if (nvs_get_str(h, "last", buf, &len) == ESP_OK) out = buf;
    nvs_close(h);
    return out;
}
