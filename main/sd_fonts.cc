#include "sd_fonts.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>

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

} // namespace

SdFonts& SdFonts::Get() {
    static SdFonts instance;
    return instance;
}

void SdFonts::Scan() {
    entries_.clear();
    families_.clear();
    DIR* d = opendir(INKDESK_FONT_DIR);
    if (d == nullptr) return;
    while (dirent* e = readdir(d)) {
        // <Name>_<size>.cpfont
        const std::string name = e->d_name;
        if (name.size() < 10 || name.compare(name.size() - 7, 7, ".cpfont") != 0) continue;
        const std::string stem = name.substr(0, name.size() - 7);
        const size_t us = stem.rfind('_');
        if (us == std::string::npos || us == 0) continue;
        const int size = atoi(stem.c_str() + us + 1);
        if (size < 6 || size > 72) continue;
        entries_.push_back({stem.substr(0, us), size, std::string(INKDESK_FONT_DIR) + "/" + name});
        if (std::find(families_.begin(), families_.end(), entries_.back().family) == families_.end()) {
            families_.push_back(entries_.back().family);
        }
    }
    closedir(d);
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
        // Every table and glyph bitmap must lie in the block.
        bool ok = at <= bytes;
        for (uint32_t g = 0; ok && g < glyphs; ++g) ok = at + fd.glyph[g].dataOffset + fd.glyph[g].dataLength <= bytes;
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

bool SdFonts::Load(const std::string& family, int size, ReaderFontSet* out) {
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
