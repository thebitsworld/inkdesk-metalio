#include "sd_fonts.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#define TAG "SdFonts"

namespace {

constexpr char kMagic[8] = {'C', 'P', 'F', 'O', 'N', 'T', 0, 0};
constexpr uint16_t kVersion = 4;
constexpr size_t kHeaderSize = 32, kTocSize = 32;
constexpr size_t kMaxFile = 6 * 1024 * 1024;

template <typename T>
T Read(const uint8_t* p) {
    T v;
    memcpy(&v, p, sizeof(T));
    return v;
}

// Remove the builds of `family` in `dir` ("<family>_<size>-<stamp>.cpfont",
// and their ".building" markers) made from other versions of its files.
void RemoveStaleBuilds(const std::string& dir, const std::string& family, const char* stamp) {
    DIR* d = opendir(dir.c_str());
    if (d == nullptr) return;
    std::vector<std::string> stale;
    const std::string prefix = family + "_";
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.compare(0, prefix.size(), prefix) != 0) continue;
        size_t at = prefix.size();
        while (at < name.size() && name[at] >= '0' && name[at] <= '9') ++at;
        if (at == prefix.size() || at + 9 > name.size() || name[at] != '-') continue;
        const std::string own = name.substr(at + 1, 8), rest = name.substr(at + 9);
        if (own.find_first_not_of("0123456789abcdef") != std::string::npos) continue;
        if (rest != ".cpfont" && rest != ".cpfont.building" && rest != ".cpfont.part") continue;
        if (own != stamp) stale.push_back(dir + "/" + name);
    }
    closedir(d);
    for (const std::string& f : stale) {
        if (remove(f.c_str()) == 0) ESP_LOGI(TAG, "stale build %s removed", f.c_str());
    }
}

} // namespace

SdFonts& SdFonts::Get() {
    static SdFonts instance;
    return instance;
}

void SdFonts::ScanDir(const std::string& dir, int depth) {
    DIR* d = opendir(dir.c_str());
    if (d == nullptr) return;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue; // ".", "..", ".cache" and hidden files
        const std::string full = dir + "/" + name;
        struct stat st = {};
        if (stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            if (depth < 3) ScanDir(full, depth + 1);
            continue;
        }
        std::string ttf_family;
        int style = 0;
        if (ParseTtfName(name, &ttf_family, &style)) { // a .ttf/.otf style of a family
            TtfFamily& fam = ttf_[ttf_family];
            if (fam.path[style].empty()) fam.path[style] = full;
            continue;
        }
        // <Name>_<size>.cpfont
        if (name.size() < 10 || name.compare(name.size() - 7, 7, ".cpfont") != 0) continue;
        const std::string stem = name.substr(0, name.size() - 7);
        const size_t us = stem.rfind('_');
        if (us == std::string::npos || us == 0) continue;
        const int size = atoi(stem.c_str() + us + 1);
        if (size < 6 || size > 72) continue;
        entries_.push_back({stem.substr(0, us), size, full});
        if (std::find(families_.begin(), families_.end(), entries_.back().family) == families_.end()) {
            families_.push_back(entries_.back().family);
        }
    }
    closedir(d);
}

void SdFonts::Scan() {
    entries_.clear();
    families_.clear();
    ttf_.clear();
    ScanDir(INKDESK_FONT_DIR, 0); // the folder and its subfolders (a family per folder is fine)
    for (auto& [family, files] : ttf_) {
        if (files.path[0].empty()) { // no regular: the first style there is stands in
            for (int s = 1; s < 4 && files.path[0].empty(); ++s) files.path[0] = files.path[s];
        }
        if (std::find(families_.begin(), families_.end(), family) == families_.end()) families_.push_back(family);
    }
    std::sort(families_.begin(), families_.end());
    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        return a.family != b.family ? a.family < b.family : a.size < b.size;
    });
    for (const std::string& f : families_) ESP_LOGI(TAG, "font family \"%s\" on the card", f.c_str());
}

void SdFonts::File::Close() {
    for (uint8_t*& d : data) {
        if (d) heap_caps_free(d);
        d = nullptr;
    }
    path.clear();
    for (bool& h : has) h = false;
}

bool SdFonts::File::Open(const std::string& file) {
    if (file == path) return true;
    Close();
    FILE* f = fopen(file.c_str(), "rb");
    if (f == nullptr) return false;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    // Header: magic(8) version(2) flags(2) styleCount(1) reserved(19); then
    // per style: id(1) pad(3) intervals(4) glyphs(4) advanceY(1) ascender(2)
    // descender(2) kernL(2) kernR(2) kernLCls(1) kernRCls(1) ligatures(1)
    // dataOffset(4, at byte 24) reserved(4). A style's data: intervals,
    // glyphs, kern maps, kern matrix, ligatures, bitmaps (up to the next
    // style or the end of the file).
    uint8_t head[kHeaderSize + 4 * kTocSize];
    const size_t got = fread(head, 1, sizeof(head), f);
    if (n <= 0 || static_cast<size_t>(n) > kMaxFile || got < kHeaderSize || memcmp(head, kMagic, 8) != 0 ||
        Read<uint16_t>(head + 8) != kVersion || head[12] == 0 || head[12] > 4 || got < kHeaderSize + head[12] * kTocSize) {
        fclose(f);
        ESP_LOGW(TAG, "%s: not a .cpfont v4", file.c_str());
        return false;
    }
    const size_t size = static_cast<size_t>(n);
    const int count = head[12];
    uint32_t starts[4];
    for (int i = 0; i < count; ++i) starts[i] = Read<uint32_t>(head + kHeaderSize + i * kTocSize + 24);
    for (int i = 0; i < count; ++i) {
        const uint8_t* t = head + kHeaderSize + i * kTocSize;
        const int id = t[0];
        if (id > 3 || data[id] != nullptr) continue;
        size_t end = size;
        for (int k = 0; k < count; ++k) {
            if (starts[k] > starts[i] && starts[k] < end) end = starts[k];
        }
        if (starts[i] >= end) continue;
        const size_t bytes = end - starts[i];
        uint8_t* block = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (block == nullptr || fseek(f, starts[i], SEEK_SET) != 0 || fread(block, 1, bytes, f) != bytes) {
            if (block) heap_caps_free(block);
            ESP_LOGW(TAG, "%s: style %d unreadable", file.c_str(), id);
            continue;
        }
        data[id] = block;
        const uint32_t intervals = Read<uint32_t>(t + 4), glyphs = Read<uint32_t>(t + 8);
        const uint16_t kern_l = Read<uint16_t>(t + 17), kern_r = Read<uint16_t>(t + 19);
        const uint8_t kern_lc = t[21], kern_rc = t[22], ligs = t[23];
        // The tables' sizes come from the file: check them before using them.
        const uint64_t tables = 12ull * intervals + 16ull * glyphs + 3ull * kern_l + 3ull * kern_r +
                                static_cast<uint64_t>(kern_lc) * kern_rc + 8ull * ligs;
        if (tables > bytes) {
            ESP_LOGW(TAG, "%s: style %d is damaged", file.c_str(), id);
            heap_caps_free(block);
            data[id] = nullptr;
            continue;
        }
        size_t at = 0;
        EpdFontData& fd = styles[id];
        fd = EpdFontData{};
        fd.intervals = reinterpret_cast<const EpdUnicodeInterval*>(block + at);
        fd.intervalCount = intervals;
        at += 12u * intervals;
        fd.glyph = reinterpret_cast<const EpdGlyph*>(block + at);
        at += 16u * glyphs;
        fd.kernLeftClasses = kern_l ? reinterpret_cast<const EpdKernClassEntry*>(block + at) : nullptr;
        fd.kernLeftEntryCount = kern_l;
        at += 3u * kern_l;
        fd.kernRightClasses = kern_r ? reinterpret_cast<const EpdKernClassEntry*>(block + at) : nullptr;
        fd.kernRightEntryCount = kern_r;
        at += 3u * kern_r;
        fd.kernLeftClassCount = kern_lc;
        fd.kernRightClassCount = kern_rc;
        fd.kernMatrix = kern_lc && kern_rc ? reinterpret_cast<const int8_t*>(block + at) : nullptr;
        at += static_cast<size_t>(kern_lc) * kern_rc;
        fd.ligaturePairs = ligs ? reinterpret_cast<const EpdLigaturePair*>(block + at) : nullptr;
        fd.ligaturePairCount = ligs;
        at += 8u * ligs;
        fd.bitmap = block + at;
        fd.advanceY = t[12];
        fd.ascender = Read<int16_t>(t + 13);
        fd.descender = Read<int16_t>(t + 15);
        fd.is2Bit = true;
        // Every table and glyph bitmap must lie in the block, every interval
        // in the glyph table and every kerning class in the matrix.
        bool ok = at <= bytes && fd.advanceY > 0;
        for (uint32_t g = 0; ok && g < glyphs; ++g) {
            const EpdGlyph& gl = fd.glyph[g];
            ok = static_cast<uint64_t>(at) + gl.dataOffset + gl.dataLength <= bytes &&
                 gl.dataLength >= (static_cast<uint32_t>(gl.width) * gl.height + 3) / 4;
        }
        for (uint32_t i = 0; ok && i < intervals; ++i) {
            const EpdUnicodeInterval& iv = fd.intervals[i];
            ok = iv.first <= iv.last && static_cast<uint64_t>(iv.offset) + (iv.last - iv.first) < glyphs;
        }
        for (uint16_t k = 0; ok && k < kern_l; ++k) ok = fd.kernLeftClasses[k].classId <= kern_lc;
        for (uint16_t k = 0; ok && k < kern_r; ++k) ok = fd.kernRightClasses[k].classId <= kern_rc;
        if (!ok) {
            ESP_LOGW(TAG, "%s: style %d is damaged", file.c_str(), id);
            heap_caps_free(block);
            data[id] = nullptr;
            continue;
        }
        has[id] = true;
    }
    fclose(f);
    if (!has[0] && !has[1] && !has[2] && !has[3]) {
        Close();
        return false;
    }
    path = file;
    return true;
}

const EpdFontData* SdFonts::File::Style(int id) const {
    // Missing styles: bold italic -> bold -> regular; italic -> regular; bold -> regular.
    const int order[4][4] = {{0, 1, 2, 3}, {1, 0, 3, 2}, {2, 0, 3, 1}, {3, 1, 2, 0}};
    for (int s : order[id]) {
        if (has[s]) return &styles[s];
    }
    return nullptr;
}

std::string SdFonts::TtfSize(const std::string& family, int size) {
    const auto it = ttf_.find(family);
    if (it == ttf_.end()) return {};
    // The cache name changes with the files' sizes and times (a replaced
    // font is built again, even one of the same size).
    uint32_t stamp = 0;
    for (const std::string& p : it->second.path) {
        struct stat st = {};
        if (p.empty() || stat(p.c_str(), &st) != 0) continue;
        stamp = stamp * 31 + static_cast<uint32_t>(st.st_size);
        stamp = stamp * 31 + static_cast<uint32_t>(static_cast<uint64_t>(st.st_mtime));
    }
    const std::string dir = std::string(INKDESK_FONT_DIR) + "/.cache";
    mkdir(dir.c_str(), 0775);
    char hex[9];
    snprintf(hex, sizeof(hex), "%08lx", static_cast<unsigned long>(stamp));
    char name[64];
    snprintf(name, sizeof(name), "_%d-%s.cpfont", size, hex);
    const std::string path = dir + "/" + family + name;
    struct stat st = {};
    if (stat(path.c_str(), &st) == 0 && st.st_size > 0) return path;
    // stb_truetype trusts the offsets inside a font: a damaged .ttf can crash the
    // build, and the reading font is built at start, so it would crash every boot.
    // A marker counts the builds that never finished; after two it is skipped
    // (the built-in font is used) until the font file changes.
    const std::string marker = path + ".building";
    int attempts = 0;
    if (FILE* m = fopen(marker.c_str(), "rb")) {
        if (fscanf(m, "%d", &attempts) != 1) attempts = 1;
        fclose(m);
    }
    if (attempts >= 2) {
        ESP_LOGW(TAG, "%s %d: earlier builds did not finish (damaged font?), skipped", family.c_str(), size);
        return {};
    }
    if (FILE* m = fopen(marker.c_str(), "wb")) {
        fprintf(m, "%d", attempts + 1);
        fflush(m);
        fsync(fileno(m));
        fclose(m);
    }
    // Builds from the family's earlier files are never used again: free the card.
    RemoveStaleBuilds(dir, family, hex);
    if (busy_) busy_("Đang dựng phông " + family + " cỡ " + std::to_string(size) + "…");
    std::string error;
    const bool built = TtfToCpfont(it->second, size, path, &error);
    remove(marker.c_str());
    if (!built) {
        ESP_LOGW(TAG, "%s %d: %s", family.c_str(), size, error.c_str());
        return {};
    }
    return path;
}

bool SdFonts::Load(const std::string& family, int size, ReaderFontSet* out) {
    if (ttf_.count(family) != 0 &&
        std::none_of(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.family == family; })) {
        // A .ttf family: this size, and the next size up (two points) for headings.
        const int64_t t0 = esp_timer_get_time();
        const std::string body = TtfSize(family, size);
        if (body.empty() || !body_.Open(body)) return false;
        const std::string head = TtfSize(family, size + 2);
        const bool own_heading = !head.empty() && heading_.Open(head);
        if (!own_heading) heading_.Close();
        out->size = size;
        out->regular = body_.Style(0);
        out->bold = body_.Style(1);
        out->italic = body_.Style(2);
        out->bold_italic = body_.Style(3);
        out->heading = own_heading ? heading_.Style(1) : out->bold;
        ESP_LOGI(TAG, "%s %d pt (.ttf) in %lld ms", family.c_str(), size,
                 static_cast<long long>((esp_timer_get_time() - t0) / 1000));
        return out->regular != nullptr;
    }
    // The nearest size of the family, and the next one up for headings.
    const Entry* best = nullptr;
    const Entry* up = nullptr;
    for (const Entry& e : entries_) {
        if (e.family != family) continue;
        if (best == nullptr || std::abs(e.size - size) < std::abs(best->size - size)) best = &e;
    }
    if (best == nullptr) return false;
    for (const Entry& e : entries_) {
        if (e.family == family && e.size > best->size && (up == nullptr || e.size < up->size)) up = &e;
    }
    const int64_t t0 = esp_timer_get_time();
    if (!body_.Open(best->path)) return false;
    const bool own_heading = up != nullptr && heading_.Open(up->path);
    if (!own_heading) heading_.Close();
    out->size = best->size;
    out->regular = body_.Style(0);
    out->bold = body_.Style(1);
    out->italic = body_.Style(2);
    out->bold_italic = body_.Style(3);
    out->heading = own_heading ? heading_.Style(1) : out->bold;
    ESP_LOGI(TAG, "%s %d pt (heading %d pt) in %lld ms", family.c_str(), best->size, own_heading ? up->size : best->size,
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return out->regular != nullptr;
}
