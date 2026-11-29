#include "txt_book.h"

#include "Utf8.h"
#include "epub_text.h"
#include "vn_legacy.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <dirent.h>
#include <sys/stat.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <nvs.h>

#define TAG "TxtBook"

#ifndef INKDESK_CACHE_DIR
#define INKDESK_CACHE_DIR "/sd/.inkdesk"
#endif

namespace {

constexpr const char* kNvsNamespace = "reader";
constexpr const char* kCacheDir = INKDESK_CACHE_DIR; // normalised text of each book
// Bump whenever the conversion changes the text: saved positions and TOC
// offsets are byte offsets into it, and old caches must be rebuilt.
// v3: whole books (no PSRAM limit), TXT cached too, chapter-title TOC fallback.
// v4: EPUB italic/bold style marks (U+E001..E004).
// v5: EPUB pictures (picture paragraphs U+E005 ..., image file <stem>.img).
// v6: pictures of picture-only chapters (covers) get a page of their own
//     ('!' at the end of their line).
// v7: footnote reference marks (U+E006), note targets and the hyphenation
//     flag in the index.
// Positions saved against an older cache are mapped by skipping what the
// newer versions added (MapOldPosition).
// v8: the cover named in the package, decoded into the image file and
//     noted in the index ("cover" line); the text is the same as v7.
// v9: TOC anchors in picture-only chapters moved past the added '!' bytes;
//     the text is the same as v8.
// v10: downscaled JPEG pictures no longer get a dark last row/column; the
//     text is the same as v9.
constexpr int kCacheVersion = 10;
// TXT caches have their own version (EPUB caches stay valid when only TXT changes).
// v8: old Vietnamese encodings (Windows-1258, TCVN3, VNI) decoded; UTF-8 text unchanged.
// v9: TCVN3 capitals in the control range (0x01 = Ú ...) decoded; other text unchanged.
constexpr int kTxtCacheVersion = 9;

// Offset in the new text (cache file) of byte `old_pos` of the text an older
// cache version produced: the old text is the new one minus note marks
// (v7), minus the own-page flag '!' of picture lines (v6), minus whole
// picture lines before 5 and minus style marks before 4. An inline picture
// also splits its paragraph, which shifts the mapping by one byte
// (corrected below).
size_t MapOldPosition(const std::string& text_path, size_t old_pos, int old_version) {
    const bool skip_styles = old_version < 4;
    const bool old_has_pictures = old_version >= 5;
    const bool old_has_own_page = old_version >= 6;
    FILE* f = fopen(text_path.c_str(), "rb");
    if (f == nullptr) return old_pos;
    std::string buf(64 * 1024, '\0');
    size_t plain = 0, pos = 0; // bytes of old text seen, bytes of file seen
    int skip = 0;              // remaining bytes of a style mark split across reads
    bool in_picture = false;   // inside a picture line, up to and including its '\n'
    bool done = false;
    while (!done) {
        const size_t got = fread(buf.data(), 1, buf.size(), f);
        if (got == 0) break;
        for (size_t i = 0; i < got; ++i, ++pos) {
            if (skip > 0) {
                --skip;
                continue;
            }
            if (in_picture) {
                in_picture = buf[i] != '\n';
                if (!old_has_pictures || (buf[i] == '!' && !old_has_own_page)) continue; // not in the old text
                if (plain == old_pos) {
                    done = true;
                    break;
                }
                ++plain;
                continue;
            }
            const auto c = static_cast<uint8_t>(buf[i]);
            if (c == 0xEE) {
                // Peek the next two bytes (may cross the buffer end: read them from the file).
                uint8_t next[2];
                bool have = i + 2 < got;
                if (have) {
                    next[0] = static_cast<uint8_t>(buf[i + 1]);
                    next[1] = static_cast<uint8_t>(buf[i + 2]);
                } else {
                    const long here = ftell(f);
                    fseek(f, static_cast<long>(pos + 1), SEEK_SET);
                    have = fread(next, 1, 2, f) == 2;
                    fseek(f, here, SEEK_SET);
                }
                if (have && next[0] == 0x80 && next[1] == 0x85) {
                    in_picture = true;
                    if (!old_has_pictures) continue; // otherwise counted like text below
                }
                if (skip_styles && have && next[0] == 0x80 && next[1] >= 0x81 && next[1] <= 0x84) {
                    skip = 2;
                    continue;
                }
                if (have && next[0] == 0x80 && next[1] == 0x86) { // note marks are new in v7
                    skip = 2;
                    continue;
                }
            }
            if (plain == old_pos) {
                done = true;
                break;
            }
            ++plain;
        }
    }
    // Saved positions are page starts, i.e. word starts. The paragraph split
    // by an inline picture or the blank line after a picture-only chapter can
    // leave the mapping a byte early: move on to the next word start.
    // A blank line at the target is such an inserted line: skip it too.
    char around[33];
    if (done && pos > 0 && fseek(f, static_cast<long>(pos - 1), SEEK_SET) == 0) {
        const size_t got = fread(around, 1, sizeof(around), f);
        if (got > 0 && around[0] != ' ' && around[0] != '\n') {
            for (size_t k = 1; k < got; ++k) {
                if (around[k - 1] == ' ' || around[k - 1] == '\n') {
                    pos += k - 1;
                    break;
                }
            }
        } else {
            for (size_t k = 1; k < got && around[k - 1] == '\n' && around[k] == '\n'; ++k) ++pos;
        }
    }
    fclose(f);
    return pos;
}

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

std::string OneLine(std::string s) {
    for (char& c : s) {
        if (c == '\n' || c == '\t') c = ' ';
    }
    return s;
}

// Streams a TXT file into normalised text: UTF-16 (with BOM) or an old
// Vietnamese encoding (vn_legacy.h, guessed from the first chunk) to UTF-8,
// NormaliseLineEnds, NFC. Works paragraph by paragraph, so the file size
// is not limited by memory.
bool ConvertTxt(FILE* in, FILE* out, size_t* written, size_t* ascii_letters, size_t* other_chars) {
    constexpr size_t kChunk = 64 * 1024;
    enum class Enc { Utf8, Utf16Le, Utf16Be, Legacy };
    Enc enc = Enc::Utf8;
    std::unique_ptr<LegacyDecoder> legacy;
    std::string raw(kChunk, '\0');
    std::string units;  // UTF-16 bytes not decoded yet
    uint32_t high = 0;  // pending high surrogate
    std::string text;   // decoded, not yet normalised
    std::string ready;  // normalised, waiting for the end of a paragraph
    std::string seg;
    *written = 0;
    // NFC-compose ready[0, n) (it only shrinks) and write it.
    auto flush = [&](size_t n) {
        seg.assign(ready, 0, n);
        utf8ComposeNfcInPlace(seg.data());
        const size_t len = strlen(seg.c_str());
        for (size_t i = 0; i < len; ++i) { // to tell English text (hyphenation)
            const auto c = static_cast<unsigned char>(seg[i]);
            if (c < 0x80 && isalpha(c)) ++*ascii_letters;
            else if (c >= 0xC0) ++*other_chars;
        }
        ready.erase(0, n);
        *written += len;
        return fwrite(seg.data(), 1, len, out) == len;
    };
    for (bool first = true;; first = false) {
        const size_t got = fread(raw.data(), 1, kChunk, in);
        const bool eof = got < kChunk;
        size_t p = 0;
        if (first) {
            const auto b = [&](size_t i) { return i < got ? static_cast<uint8_t>(raw[i]) : 0; };
            if (b(0) == 0xFF && b(1) == 0xFE) {
                enc = Enc::Utf16Le;
                p = 2;
            } else if (b(0) == 0xFE && b(1) == 0xFF) {
                enc = Enc::Utf16Be;
                p = 2;
            } else if (b(0) == 0xEF && b(1) == 0xBB && b(2) == 0xBF) {
                p = 3;
            } else {
                const TextEncoding guess = DetectTextEncoding(raw.data(), got, eof);
                if (guess != TextEncoding::Utf8) {
                    enc = Enc::Legacy;
                    legacy = std::make_unique<LegacyDecoder>(guess);
                }
                ESP_LOGI(TAG, "TXT encoding: %s", TextEncodingName(guess));
            }
        }
        if (enc == Enc::Utf8) {
            text.append(raw, p, got - p);
        } else if (enc == Enc::Legacy) {
            legacy->Decode(raw.data() + p, got - p, text);
            if (eof) legacy->Finish(text);
        } else {
            units.append(raw, p, got - p);
            size_t i = 0;
            for (; i + 1 < units.size(); i += 2) {
                const auto a = static_cast<uint8_t>(units[i]), c = static_cast<uint8_t>(units[i + 1]);
                const uint32_t u = enc == Enc::Utf16Be ? (a << 8 | c) : (c << 8 | a);
                if (u >= 0xDC00 && u <= 0xDFFF) {
                    if (high) utf8AppendCodepoint(0x10000 + ((high - 0xD800) << 10) + (u - 0xDC00), text);
                    high = 0; // a lone low surrogate is dropped
                    continue;
                }
                high = 0; // a lone high surrogate is dropped
                if (u >= 0xD800 && u <= 0xDBFF) {
                    high = u;
                    continue;
                }
                utf8AppendCodepoint(u, text);
            }
            units.erase(0, i);
        }
        // Hold back a trailing CR: it may be the first half of a CRLF.
        const bool held_cr = !eof && !text.empty() && text.back() == '\r';
        if (held_cr) text.pop_back();
        NormaliseLineEnds(text);
        ready += text;
        text.assign(held_cr ? "\r" : "");
        if (eof) break;
        const size_t nl = ready.rfind('\n');
        if (nl != std::string::npos) {
            if (!flush(nl + 1)) return false;
        } else if (ready.size() > 4 * kChunk) {
            // A huge paragraph: cut it after an ASCII byte (never inside a character).
            size_t cut = ready.size();
            while (cut > 0 && (static_cast<uint8_t>(ready[cut - 1]) & 0x80)) --cut;
            if (cut == 0) { // no ASCII byte at all: cut before the last character's lead byte
                cut = ready.size() - 1;
                while (cut > 0 && (static_cast<uint8_t>(ready[cut]) & 0xC0) == 0x80) --cut;
            }
            // No character start at all (stray continuation bytes): not text,
            // write it as it is, or it would pile up until memory runs out.
            if (cut == 0) cut = ready.size();
            if (!flush(cut)) return false;
        }
    }
    return ready.empty() || flush(ready.size());
}

// Index file: title '\n' text-size '\n' toc-count '\n' {offset '\t' depth '\t' label '\n'}
// then optional lines: "hyphen\t1", {"note\t" ref-offset '\t' note-offset '\n'} and
// "cover\t" picture-mark.
bool WriteIndex(const std::string& index_path, const std::string& title, size_t size,
                const std::vector<TocEntry>& toc, bool hyphenate, const std::vector<std::pair<size_t, size_t>>& notes,
                const std::string& cover, const std::vector<std::pair<size_t, std::string>>& spine) {
    FILE* f = fopen(index_path.c_str(), "wb");
    if (f == nullptr) return false;
    bool ok = fprintf(f, "%s\n%u\n%u\n", OneLine(title).c_str(), static_cast<unsigned>(size),
                      static_cast<unsigned>(toc.size())) > 0;
    for (const TocEntry& e : toc) {
        ok = ok && fprintf(f, "%u\t%d\t%s\n", static_cast<unsigned>(e.offset), e.depth, OneLine(e.label).c_str()) > 0;
    }
    if (hyphenate) ok = ok && fprintf(f, "hyphen\t1\n") > 0;
    for (const auto& [ref, target] : notes) {
        ok = ok && fprintf(f, "note\t%u\t%u\n", static_cast<unsigned>(ref), static_cast<unsigned>(target)) > 0;
    }
    if (!cover.empty()) ok = ok && fprintf(f, "cover\t%s\n", cover.c_str()) > 0;
    for (const auto& [offset, entry] : spine) {
        ok = ok && fprintf(f, "spine\t%u\t%s\n", static_cast<unsigned>(offset), OneLine(entry).c_str()) > 0;
    }
    return fclose(f) == 0 && ok;
}

bool ReadIndex(const std::string& index_path, const std::string& text_path, std::string* title, size_t* size,
               std::vector<TocEntry>* toc, bool* hyphenate, std::vector<std::pair<size_t, size_t>>* notes,
               std::string* cover, std::vector<std::pair<size_t, std::string>>* spine) {
    FILE* f = fopen(index_path.c_str(), "rb");
    if (f == nullptr) return false;
    fseek(f, 0, SEEK_END);
    const long bytes = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (bytes <= 0 || bytes > 4 * 1024 * 1024) {
        fclose(f);
        return false;
    }
    std::string all(static_cast<size_t>(bytes), '\0');
    const bool read_ok = fread(all.data(), 1, all.size(), f) == all.size();
    fclose(f);
    size_t pos = 0;
    auto next_line = [&](std::string& line) {
        const size_t nl = all.find('\n', pos);
        if (nl == std::string::npos) return false;
        line.assign(all, pos, nl - pos);
        pos = nl + 1;
        return true;
    };
    std::string size_line, count_line, entry;
    if (!read_ok || !next_line(*title) || !next_line(size_line) || !next_line(count_line)) return false;
    *size = strtoul(size_line.c_str(), nullptr, 10);
    struct stat st = {};
    if (*size == 0 || stat(text_path.c_str(), &st) != 0 || static_cast<size_t>(st.st_size) != *size) return false;
    const long count = strtol(count_line.c_str(), nullptr, 10);
    if (count > bytes / 5) return false; // a damaged count: every entry line takes at least 5 bytes
    toc->clear();
    toc->reserve(count > 0 ? static_cast<size_t>(count) : 0);
    for (long i = 0; i < count; ++i) {
        if (!next_line(entry)) return false;
        const size_t t1 = entry.find('\t');
        const size_t t2 = t1 == std::string::npos ? t1 : entry.find('\t', t1 + 1);
        if (t2 == std::string::npos) return false;
        toc->push_back({static_cast<size_t>(strtoul(entry.c_str(), nullptr, 10)),
                        static_cast<int>(strtol(entry.c_str() + t1 + 1, nullptr, 10)), entry.substr(t2 + 1)});
    }
    *hyphenate = false;
    notes->clear();
    cover->clear();
    spine->clear();
    while (next_line(entry)) {
        if (entry == "hyphen\t1") {
            *hyphenate = true;
        } else if (entry.compare(0, 6, "cover\t") == 0) {
            *cover = entry.substr(6);
        } else if (entry.compare(0, 6, "spine\t") == 0) {
            char* end = nullptr;
            const size_t at = strtoul(entry.c_str() + 6, &end, 10);
            if (end && *end == '\t') spine->push_back({at, std::string(end + 1)});
        } else if (entry.compare(0, 5, "note\t") == 0) {
            char* end = nullptr;
            const size_t ref = strtoul(entry.c_str() + 5, &end, 10);
            if (end && *end == '\t') notes->push_back({ref, static_cast<size_t>(strtoul(end + 1, nullptr, 10))});
        }
    }
    return true;
}

// Delete this book's caches from older versions (or older copies of the
// file). Returns the newest version among the deleted text caches, 0 if none.
int RemoveStaleCaches(const std::string& key, const std::string& stem) {
    DIR* d = opendir(kCacheDir);
    if (d == nullptr) return 0;
    std::vector<std::string> stale;
    int old_version = 0;
    const std::string prefix = key + "-";
    while (const dirent* e = readdir(d)) {
        const std::string full = std::string(kCacheDir) + "/" + e->d_name;
        if (strncmp(e->d_name, prefix.c_str(), prefix.size()) == 0 && full.compare(0, stem.size(), stem) != 0) {
            stale.push_back(full);
            const char* v = strstr(e->d_name, "-v"); // <key>-<size>[-<time>]-v<N>.txt
            const char* ext = strrchr(e->d_name, '.');
            if (v && ext && strcmp(ext, ".txt") == 0) old_version = std::max(old_version, atoi(v + 2));
        }
    }
    closedir(d);
    for (const std::string& f : stale) {
        ESP_LOGI(TAG, "removing old cache %s", f.c_str());
        remove(f.c_str());
    }
    return old_version;
}

} // namespace

void TxtBook::Release() {
    std::string().swap(window_);
    window_base_ = 0;
    size_ = 0;
    std::vector<TocEntry>().swap(toc_);
    path_.clear();
    title_.clear();
    text_path_.clear();
    image_path_.clear();
    hyphenate_ = false;
    std::vector<std::pair<size_t, size_t>>().swap(notes_);
    std::vector<std::pair<size_t, std::string>>().swap(spine_);
}

size_t TxtBook::CountBreaks(size_t from, size_t to) const {
    size_t breaks = 0;
    if (text_path_.empty() || to <= from) return 0;
    FILE* f = fopen(text_path_.c_str(), "rb");
    if (f == nullptr || fseek(f, static_cast<long>(from), SEEK_SET) != 0) {
        if (f) fclose(f);
        return 0;
    }
    std::string buf(32 * 1024, '\0');
    for (size_t left = to - from; left > 0;) {
        const size_t got = fread(buf.data(), 1, std::min(left, buf.size()), f);
        if (got == 0) break;
        breaks += static_cast<size_t>(std::count(buf.begin(), buf.begin() + static_cast<long>(got), '\n'));
        left -= got;
    }
    fclose(f);
    return breaks;
}

size_t TxtBook::AfterBreaks(size_t from, size_t n) const {
    if (n == 0 || text_path_.empty()) return std::min(from, size_);
    FILE* f = fopen(text_path_.c_str(), "rb");
    if (f == nullptr || fseek(f, static_cast<long>(from), SEEK_SET) != 0) {
        if (f) fclose(f);
        return from;
    }
    std::string buf(32 * 1024, '\0');
    size_t at = from;
    while (true) {
        const size_t got = fread(buf.data(), 1, buf.size(), f);
        if (got == 0) break;
        for (size_t i = 0; i < got; ++i) {
            if (buf[i] == '\n' && --n == 0) {
                fclose(f);
                return at + i + 1;
            }
        }
        at += got;
    }
    fclose(f);
    return size_;
}

size_t TxtBook::NoteTarget(size_t ref) const {
    const auto it = std::lower_bound(notes_.begin(), notes_.end(), std::make_pair(ref, size_t{0}));
    return it != notes_.end() && it->first == ref ? it->second : static_cast<size_t>(-1);
}

bool TxtBook::ReadImage(uint32_t offset, size_t bytes, uint8_t* out) const {
    if (image_path_.empty()) return false;
    FILE* f = fopen(image_path_.c_str(), "rb");
    if (f == nullptr) return false;
    const bool ok = fseek(f, static_cast<long>(offset), SEEK_SET) == 0 && fread(out, 1, bytes, f) == bytes;
    fclose(f);
    return ok;
}

bool TxtBook::Open(const std::string& path, const std::function<void(const std::string&)>& on_convert) {
    Release();
    struct stat st = {};
    if (stat(path.c_str(), &st) != 0 || st.st_size <= 0) {
        ESP_LOGW(TAG, "cannot open %s (or empty)", path.c_str());
        return false;
    }
    mkdir(kCacheDir, 0775);
    const std::string key = PositionKey(path).substr(1);
    // Named after the file's size and time: a book edited in place keeps its
    // size more often than not (a typo fixed in a TXT), and its old text must
    // not be shown.
    char name[64];
    snprintf(name, sizeof(name), "/%s-%lx-%llx-v%d", key.c_str(), static_cast<unsigned long>(st.st_size),
             static_cast<unsigned long long>(st.st_mtime), IsEpubPath(path) ? kCacheVersion : kTxtCacheVersion);
    const std::string stem = kCacheDir + std::string(name);
    const std::string text_path = std::string(stem) + ".txt";
    const std::string index_path = std::string(stem) + ".toc";
    const std::string image_path = std::string(stem) + ".img";

    const int64_t t0 = esp_timer_get_time();
    if (ReadIndex(index_path, text_path, &title_, &size_, &toc_, &hyphenate_, &notes_, &cover_, &spine_)) {
        ESP_LOGI(TAG, "%s: cached text %u bytes, %u TOC entries in %lld ms", title_.c_str(),
                 static_cast<unsigned>(size_), static_cast<unsigned>(toc_.size()),
                 static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    } else {
        // Convert once to the card. The index is written last: it marks a
        // complete cache, so an interrupted conversion is redone next time.
        if (on_convert) on_convert(TitleFromPath(path));
        remove(index_path.c_str());
        FILE* out = fopen(text_path.c_str(), "wb");
        if (out == nullptr) {
            ESP_LOGW(TAG, "cannot create %s", text_path.c_str());
            return false;
        }
        setvbuf(out, nullptr, _IOFBF, 16 * 1024);
        bool ok = false;
        toc_.clear();
        if (IsEpubPath(path)) {
            EpubText epub;
            FILE* images = fopen(image_path.c_str(), "wb");
            ok = EpubToText(path, out, epub, images);
            if (images && fclose(images) != 0) ok = false;
            if (epub.images == 0) remove(image_path.c_str());
            size_ = epub.text_size;
            toc_ = std::move(epub.toc);
            hyphenate_ = epub.hyphenate;
            notes_ = std::move(epub.notes);
            cover_ = std::move(epub.cover);
            spine_ = std::move(epub.spine);
            title_ = epub.title.empty() ? TitleFromPath(path) : OneLine(utf8ComposeNfc(epub.title));
        } else if (FILE* in = fopen(path.c_str(), "rb")) {
            size_t ascii = 0, other = 0;
            ok = ConvertTxt(in, out, &size_, &ascii, &other);
            fclose(in);
            hyphenate_ = other * 200 < ascii; // English-looking: under 0.5% non-ASCII
            title_ = TitleFromPath(path);
        }
        ok = fclose(out) == 0 && ok && size_ > 0;
        ok = ok && WriteIndex(index_path, title_, size_, toc_, hyphenate_, notes_, cover_, spine_);
        if (!ok) {
            ESP_LOGW(TAG, "%s: conversion failed", path.c_str());
            remove(text_path.c_str());
            remove(index_path.c_str());
            remove(image_path.c_str());
            Release();
            return false;
        }
        const int old_version = RemoveStaleCaches(key, stem);
        ESP_LOGI(TAG, "%s: converted to %u bytes of text in %lld ms", title_.c_str(), static_cast<unsigned>(size_),
                 static_cast<long long>((esp_timer_get_time() - t0) / 1000));
        // An EPUB read with an older cache version: keep its page.
        nvs_handle_t h;
        if (old_version > 0 && old_version < kCacheVersion && IsEpubPath(path) &&
            nvs_open(kNvsNamespace, NVS_READWRITE, &h) == ESP_OK) {
            const std::string pkey = PositionKey(path);
            uint32_t pos = 0;
            if (nvs_get_u32(h, pkey.c_str(), &pos) == ESP_OK && pos > 0) {
                const size_t mapped = MapOldPosition(text_path, pos, old_version);
                if (mapped != pos && mapped < size_) {
                    nvs_set_u32(h, pkey.c_str(), static_cast<uint32_t>(mapped));
                    nvs_commit(h);
                    ESP_LOGI(TAG, "saved position %u mapped to %u", static_cast<unsigned>(pos),
                             static_cast<unsigned>(mapped));
                }
            }
            nvs_close(h);
        }
    }
    path_ = path;
    text_path_ = text_path;
    struct stat ist = {};
    if (stat(image_path.c_str(), &ist) == 0 && ist.st_size > 0) image_path_ = image_path;
    window_.reserve(kWindowBytes); // once: the window is refilled in place
    window_base_ = 0;
    return true;
}

bool TxtBook::LoadWindow(size_t from, size_t to) const {
    if (to - from > kWindowBytes / 2) to = from + kWindowBytes / 2;
    // A quarter of the window behind `from` for paging back, the rest ahead.
    const size_t start = from > kWindowBytes / 4 ? from - kWindowBytes / 4 : 0;
    const size_t len = std::min(kWindowBytes, size_ - start);
    const int64_t t0 = esp_timer_get_time();
    FILE* f = fopen(text_path_.c_str(), "rb");
    bool ok = f != nullptr && fseek(f, static_cast<long>(start), SEEK_SET) == 0;
    window_.resize(len); // within the reserved capacity: no reallocation
    ok = ok && fread(window_.data(), 1, len, f) == len;
    if (f) fclose(f);
    if (!ok) {
        ESP_LOGW(TAG, "cannot read %s at %u", text_path_.c_str(), static_cast<unsigned>(start));
        window_.clear();
        window_base_ = from;
        return false;
    }
    // Start and end on paragraph boundaries, keeping [from, to).
    size_t head = 0;
    if (start > 0) {
        const size_t limit = from - start;
        if (const void* nl = memchr(window_.data(), '\n', limit)) {
            head = static_cast<const char*>(nl) - window_.data() + 1;
        } else { // a huge paragraph: at least never start inside a character
            while (head < limit && (static_cast<uint8_t>(window_[head]) & 0xC0) == 0x80) ++head;
        }
    }
    size_t tail = len;
    if (start + len < size_) {
        const size_t need = std::min(to, start + len) - start;
        const size_t nl = window_.rfind('\n');
        if (nl != std::string::npos && nl + 1 >= need && nl + 1 > head) {
            tail = nl + 1;
        } else {
            while (tail > need && (static_cast<uint8_t>(window_[tail - 1]) & 0x80)) --tail;
        }
    }
    window_.resize(tail);
    window_.erase(0, head);
    window_base_ = start + head;
    ESP_LOGI(TAG, "window %u..%u loaded in %lld ms", static_cast<unsigned>(window_base_),
             static_cast<unsigned>(window_base_ + window_.size()),
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return true;
}

const std::string& TxtBook::Window(size_t from, size_t to, size_t* base) const {
    if (to > size_) to = size_;
    if (from > to) from = to;
    const bool covered = from >= window_base_ && to <= window_base_ + window_.size();
    if (!covered && !text_path_.empty()) LoadWindow(from, to);
    *base = window_base_;
    return window_;
}

std::string BookKey(const std::string& path) { return PositionKey(path).substr(1); }

const char* BookCacheDir() { return kCacheDir; }

bool IsEpubPath(const std::string& path) {
    if (path.size() < 5) return false;
    std::string ext = path.substr(path.size() - 5);
    for (char& c : ext) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return ext == ".epub";
}

void TxtBook::OpenText(std::string text, std::string title) {
    Release();
    NormaliseLineEnds(text);
    window_ = utf8ComposeNfc(text);
    size_ = window_.size();
    title_ = std::move(title);
}

size_t TxtBook::LoadPosition() const {
    if (path_.empty()) return 0;
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) return 0;
    uint32_t pos = 0;
    nvs_get_u32(h, PositionKey(path_).c_str(), &pos);
    nvs_close(h);
    if (pos >= size_) return 0;
    // Never resume in the middle of a UTF-8 sequence.
    size_t base = 0;
    const std::string& w = Window(pos, pos + 1, &base);
    while (pos > base && pos - base < w.size() && (static_cast<uint8_t>(w[pos - base]) & 0xC0) == 0x80) --pos;
    return pos;
}

void TxtBook::SavePosition(size_t offset) const {
    if (path_.empty()) return;
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u32(h, PositionKey(path_).c_str(), static_cast<uint32_t>(offset));
    // Progress for the library (read without opening the book); a book
    // marked as read stays read until it is read again past the start.
    std::string qkey = PositionKey(path_);
    qkey[0] = 'q';
    const uint32_t permille = size_ > 0 ? static_cast<uint32_t>(static_cast<uint64_t>(offset) * 1000 / size_) : 0;
    uint32_t old = 0;
    if (!(nvs_get_u32(h, qkey.c_str(), &old) == ESP_OK && old == 1000 && permille == 0)) {
        nvs_set_u32(h, qkey.c_str(), std::max<uint32_t>(permille, 1)); // 1: opened, nothing read yet
    }
    nvs_commit(h);
    nvs_close(h);
}

int BookProgress(const std::string& path) {
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) return -1;
    std::string qkey = PositionKey(path);
    qkey[0] = 'q';
    uint32_t v = 0;
    const bool found = nvs_get_u32(h, qkey.c_str(), &v) == ESP_OK;
    nvs_close(h);
    return found ? static_cast<int>(std::min<uint32_t>(v, 1000)) : -1;
}

void SetBookProgress(const std::string& path, int permille) {
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    std::string qkey = PositionKey(path);
    qkey[0] = 'q';
    if (permille < 0) {
        nvs_erase_key(h, qkey.c_str());
        nvs_erase_key(h, PositionKey(path).c_str());
    } else {
        nvs_set_u32(h, qkey.c_str(), static_cast<uint32_t>(std::min(permille, 1000)));
    }
    nvs_commit(h);
    nvs_close(h);
}

int ClearBookCache(const std::string& path) {
    const std::string prefix = BookKey(path) + "-"; // <key>-<size>-<time>-v<N>.<ext>: text, index, pictures
    DIR* d = opendir(kCacheDir);
    if (d == nullptr) return 0;
    std::vector<std::string> files;
    while (const dirent* e = readdir(d)) {
        if (strncmp(e->d_name, prefix.c_str(), prefix.size()) == 0) files.push_back(std::string(kCacheDir) + "/" + e->d_name);
    }
    closedir(d);
    int removed = 0;
    for (const std::string& f : files) removed += remove(f.c_str()) == 0;
    ESP_LOGI(TAG, "%s: %d cache files removed", path.c_str(), removed);
    return removed;
}

void SaveLastChapter(const std::string& chapter) {
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    std::string cut = chapter.substr(0, 120);
    cut.resize(static_cast<size_t>(utf8SafeTruncateBuffer(cut.data(), static_cast<int>(cut.size())))); // whole letters only
    nvs_set_str(h, "lastch", cut.c_str());
    nvs_commit(h);
    nvs_close(h);
}

std::string LoadLastChapter() {
    nvs_handle_t h;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &h) != ESP_OK) return {};
    // Saved cut to 120 bytes, but read at any length (as LoadLastBookPath):
    // a fixed buffer would lose a longer value with ESP_ERR_NVS_INVALID_LENGTH.
    std::string out;
    size_t len = 0;
    if (nvs_get_str(h, "lastch", nullptr, &len) == ESP_OK && len > 0) {
        std::string buf(len, '\0');
        if (nvs_get_str(h, "lastch", buf.data(), &len) == ESP_OK) out = buf.c_str();
    }
    nvs_close(h);
    return out;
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
    // Any length: a path of long Vietnamese names (three bytes a letter) in
    // folders can pass a fixed buffer, and the book would not reopen.
    std::string out;
    size_t len = 0;
    if (nvs_get_str(h, "last", nullptr, &len) == ESP_OK && len > 0) {
        std::string buf(len, '\0');
        if (nvs_get_str(h, "last", buf.data(), &len) == ESP_OK) out = buf.c_str();
    }
    nvs_close(h);
    return out;
}
