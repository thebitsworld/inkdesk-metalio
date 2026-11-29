#include "dictionary.h"

#include "txt_book.h"

#include <uzlib.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

#include <esp_log.h>
#include <esp_timer.h>

#define TAG "Dict"

namespace {

constexpr int kSampleEvery = 32;

// StarDict's order: ASCII case-insensitive first, then plain bytes.
int StarCompare(const char* a, const char* b) {
    for (const char *p = a, *q = b;; ++p, ++q) {
        const int ca = tolower(static_cast<unsigned char>(*p)), cb = tolower(static_cast<unsigned char>(*q));
        if (ca != cb) return ca - cb;
        if (*p == 0) break;
    }
    return strcmp(a, b);
}

bool CaseEqual(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i]))) return false;
    }
    return true;
}

bool EndsWith(const std::string& s, const char* tail) {
    const size_t n = strlen(tail);
    return s.size() > n && s.compare(s.size() - n, n, tail) == 0;
}

uint32_t BigEndian32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

bool FileExists(const std::string& path) {
    struct stat st = {};
    return stat(path.c_str(), &st) == 0;
}

void AppendCodepoint(uint32_t cp, std::string& out) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | cp >> 6);
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | cp >> 12);
        out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | cp >> 18);
        out += static_cast<char>(0x80 | (cp >> 12 & 0x3F));
        out += static_cast<char>(0x80 | (cp >> 6 & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// Lower case of ASCII and of the Latin capitals Vietnamese uses (Latin-1,
// Ă Đ Ĩ Ũ Ơ Ư, U+1EA0..1EF9); other bytes as they are.
std::string LowerLatin(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const auto c = static_cast<uint8_t>(s[i]);
        auto cont = [&](size_t k) { return i + k < s.size() && (static_cast<uint8_t>(s[i + k]) & 0xC0) == 0x80; };
        uint32_t cp = c;
        size_t n = 1;
        if (c >= 0xC2 && c < 0xE0 && cont(1)) {
            cp = (c & 0x1Fu) << 6 | (s[i + 1] & 0x3F);
            n = 2;
        } else if (c >= 0xE0 && c < 0xF0 && cont(1) && cont(2)) {
            cp = (c & 0x0Fu) << 12 | (s[i + 1] & 0x3F) << 6 | (s[i + 2] & 0x3F);
            n = 3;
        }
        uint32_t lower = cp;
        if (cp >= 'A' && cp <= 'Z') lower = cp + 0x20;
        else if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) lower = cp + 0x20;
        else if (cp == 0x0102 || cp == 0x0110 || cp == 0x0128 || cp == 0x0168 || cp == 0x01A0) lower = cp + 1;
        else if (cp == 0x01AF) lower = 0x01B0;
        else if (cp >= 0x1EA0 && cp <= 0x1EF9 && (cp & 1) == 0) lower = cp + 1;
        if (lower == cp) out.append(s, i, n);
        else AppendCodepoint(lower, out);
        i += n;
    }
    return out;
}

} // namespace

// One dictionary: its files and the sampled index.
struct Dictionary::Book {
    std::string base; // path without extension
    std::string name;
    std::string types;    // sametypesequence ("" = each field carries its type)
    int offset_bits = 32; // idxoffsetbits
    bool dz = false;
    bool loaded = false, broken = false;
    struct Sample {
        uint32_t idx_offset;
        std::string word;
    };
    std::vector<Sample> samples;
    // dictzip: chunk length and the file offset of each chunk.
    uint32_t chunk_len = 0;
    std::vector<uint32_t> chunk_at;

    bool Load();
    bool LoadSamples(const std::string& cache);
    bool Find(const std::string& key, std::string* head, uint32_t* off, uint32_t* size);
    bool ReadData(uint32_t off, uint32_t size, std::string* out);
    bool OpenDz(FILE* f);
};

Dictionary::Dictionary() = default;
Dictionary::~Dictionary() = default;
Dictionary::Dictionary(Dictionary&&) noexcept = default;
Dictionary& Dictionary::operator=(Dictionary&&) noexcept = default;

bool Dictionary::Book::LoadSamples(const std::string& cache) {
    FILE* f = fopen(cache.c_str(), "rb");
    if (f == nullptr) return false;
    struct stat st = {};
    const bool have_idx = stat((base + ".idx").c_str(), &st) == 0;
    char line[320];
    // Written for this .idx: its size and time (a newer edition of a
    // dictionary may have an index of the same size).
    long size = -1;
    long long mtime = -1;
    bool ok = have_idx && fgets(line, sizeof(line), f) && sscanf(line, "%ld %lld", &size, &mtime) == 2 &&
              size == static_cast<long>(st.st_size) && mtime == static_cast<long long>(st.st_mtime);
    while (ok && fgets(line, sizeof(line), f)) {
        char* tab = strchr(line, '\t');
        if (tab == nullptr) continue;
        *tab = 0;
        std::string w(tab + 1);
        while (!w.empty() && w.back() == '\n') w.pop_back();
        samples.push_back({static_cast<uint32_t>(strtoul(line, nullptr, 10)), w});
    }
    fclose(f);
    if (!ok) samples.clear();
    return ok && !samples.empty();
}

bool Dictionary::Book::Load() {
    if (loaded || broken) return loaded;
    const int64_t t0 = esp_timer_get_time();
    // Named after the path under the dictionary folder ("/sd/dict/en/en" ->
    // dict_en_en.qix); a name holding "_dict" ("en_dict/en_dict") must not
    // cut it short, or two dictionaries share one file.
    const size_t dir_len = strlen(INKDESK_DICT_DIR);
    std::string key;
    for (char c : base.compare(0, dir_len, INKDESK_DICT_DIR) == 0 ? base.substr(dir_len) : base) {
        key += (c == '/' || c == ' ') ? '_' : c;
    }
    const std::string cache = std::string(BookCacheDir()) + "/dict" + key + ".qix";
    if (!LoadSamples(cache)) {
        // Scan the .idx once: word '\0' offset size (4 or 8 + 4 bytes).
        FILE* f = fopen((base + ".idx").c_str(), "rb");
        if (f == nullptr) {
            broken = true;
            return false;
        }
        const int tail = (offset_bits == 64 ? 8 : 4) + 4;
        std::vector<char> buf(32 * 1024);
        std::string word;
        uint32_t pos = 0, entry_start = 0, count = 0;
        int skip = 0;
        size_t got;
        while ((got = fread(buf.data(), 1, buf.size(), f)) > 0) {
            for (size_t i = 0; i < got; ++i, ++pos) {
                if (skip > 0) {
                    if (--skip == 0) entry_start = pos + 1;
                    continue;
                }
                if (buf[i] != 0) {
                    if (word.size() < 250) word += buf[i];
                    continue;
                }
                if (count++ % kSampleEvery == 0) samples.push_back({entry_start, word});
                word.clear();
                skip = tail;
            }
        }
        fclose(f);
        // Written aside and renamed: a cut-off file (power lost) would look
        // valid and hide every word after its last sample.
        const std::string part = cache + ".part";
        struct stat st = {};
        if (stat((base + ".idx").c_str(), &st) == 0) {
            if (FILE* out = fopen(part.c_str(), "wb")) {
                bool ok = fprintf(out, "%ld %lld\n", static_cast<long>(st.st_size), static_cast<long long>(st.st_mtime)) > 0;
                for (const Sample& s : samples) {
                    ok = ok && fprintf(out, "%u\t%s\n", static_cast<unsigned>(s.idx_offset), s.word.c_str()) > 0;
                }
                ok = fclose(out) == 0 && ok;
                remove(cache.c_str());
                if (!ok || rename(part.c_str(), cache.c_str()) != 0) remove(part.c_str());
            }
        }
        ESP_LOGI(TAG, "%s: %u words indexed in %lld ms", name.c_str(), static_cast<unsigned>(count),
                 static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    }
    if (dz) {
        FILE* f = fopen((base + ".dict.dz").c_str(), "rb");
        const bool ok = f != nullptr && OpenDz(f);
        if (f) fclose(f);
        if (!ok) {
            ESP_LOGW(TAG, "%s: .dict.dz without a dictzip chunk table", name.c_str());
            broken = true;
            return false;
        }
    }
    loaded = !samples.empty();
    broken = !loaded;
    return loaded;
}

bool Dictionary::Book::OpenDz(FILE* f) {
    // gzip header with the dictzip "RA" extra field: chunk length and the
    // compressed size of each chunk (each chunk inflates on its own).
    uint8_t h[10];
    if (fread(h, 1, 10, f) != 10 || h[0] != 0x1F || h[1] != 0x8B || h[2] != 8 || !(h[3] & 4)) return false;
    uint8_t xl[2];
    if (fread(xl, 1, 2, f) != 2) return false;
    const uint32_t xlen = xl[0] | xl[1] << 8;
    std::vector<uint8_t> extra(xlen);
    if (fread(extra.data(), 1, xlen, f) != xlen) return false;
    std::vector<uint32_t> sizes;
    for (size_t p = 0; p + 4 <= xlen;) {
        const uint32_t len = extra[p + 2] | extra[p + 3] << 8;
        if (extra[p] == 'R' && extra[p + 1] == 'A' && len >= 6 && p + 4 + len <= xlen) {
            const uint8_t* d = &extra[p + 4];
            chunk_len = d[2] | d[3] << 8;
            const uint32_t count = d[4] | d[5] << 8;
            for (uint32_t i = 0; i < count && 6 + 2 * i + 1 < len; ++i) sizes.push_back(d[6 + 2 * i] | d[7 + 2 * i] << 8);
        }
        p += 4 + len;
    }
    if (chunk_len == 0 || sizes.empty()) return false;
    long data = 12 + static_cast<long>(xlen);
    if (h[3] & 8) { // file name
        fseek(f, data, SEEK_SET);
        int c;
        while ((c = fgetc(f)) != EOF && c != 0) ++data;
        ++data;
    }
    if (h[3] & 16) { // comment
        fseek(f, data, SEEK_SET);
        int c;
        while ((c = fgetc(f)) != EOF && c != 0) ++data;
        ++data;
    }
    if (h[3] & 2) data += 2; // header CRC
    chunk_at.clear();
    uint32_t at = static_cast<uint32_t>(data);
    for (uint32_t s : sizes) {
        chunk_at.push_back(at);
        at += s;
    }
    chunk_at.push_back(at); // end of the last chunk
    return true;
}

bool Dictionary::Book::Find(const std::string& key, std::string* head, uint32_t* off, uint32_t* size) {
    if (!Load()) return false;
    // The last sample at or before the key, then the entries after it.
    size_t lo = 0, hi = samples.size();
    while (hi - lo > 1) {
        const size_t mid = (lo + hi) / 2;
        if (StarCompare(samples[mid].word.c_str(), key.c_str()) <= 0) lo = mid;
        else hi = mid;
    }
    // A case-insensitive match may sit just before the sample (StarDict
    // orders "Book" before "book"): start one sample earlier.
    if (lo > 0) --lo;
    FILE* f = fopen((base + ".idx").c_str(), "rb");
    if (f == nullptr) return false;
    fseek(f, samples[lo].idx_offset, SEEK_SET);
    const int tail = (offset_bits == 64 ? 8 : 4) + 4;
    // Read up to and including the entry of the sample after the key (it
    // may still match in another case); long headwords (phrases) need more
    // than a fixed guess. A headword is at most 255 bytes.
    constexpr uint32_t kMaxEntry = 256 + 12;
    constexpr uint32_t kMaxSpan = 3 * kSampleEvery * kMaxEntry;
    uint32_t span = kMaxSpan;
    if (hi < samples.size() && samples[hi].idx_offset >= samples[lo].idx_offset) {
        span = std::min(kMaxSpan, samples[hi].idx_offset - samples[lo].idx_offset + kMaxEntry);
    }
    std::vector<uint8_t> buf(span);
    const size_t got = fread(buf.data(), 1, buf.size(), f);
    fclose(f);
    bool found = false;
    for (size_t p = 0; p < got;) {
        const void* nul = memchr(&buf[p], 0, got - p);
        if (nul == nullptr) break;
        const size_t end = static_cast<const uint8_t*>(nul) - buf.data();
        if (end + 1 + tail > got) break;
        const std::string word(reinterpret_cast<const char*>(&buf[p]), end - p);
        const uint8_t* t = &buf[end + 1];
        const uint32_t o = offset_bits == 64 ? BigEndian32(t + 4) : BigEndian32(t); // < 4 GB
        const uint32_t s = BigEndian32(t + tail - 4);
        if (CaseEqual(word, key)) {
            // Prefer the exact spelling, else the first case-insensitive match.
            if (!found || word == key) {
                *head = word;
                *off = o;
                *size = s;
                found = true;
            }
            if (word == key) break;
        } else if (StarCompare(word.c_str(), key.c_str()) > 0) {
            break;
        }
        p = end + 1 + tail;
    }
    return found;
}

bool Dictionary::Book::ReadData(uint32_t off, uint32_t size, std::string* out) {
    out->clear();
    if (size == 0 || size > 256 * 1024) return false;
    if (!dz) {
        FILE* f = fopen((base + ".dict").c_str(), "rb");
        if (f == nullptr) return false;
        out->resize(size);
        const bool ok = fseek(f, off, SEEK_SET) == 0 && fread(out->data(), 1, size, f) == size;
        fclose(f);
        return ok;
    }
    FILE* f = fopen((base + ".dict.dz").c_str(), "rb");
    if (f == nullptr) return false;
    std::vector<uint8_t> packed, chunk(chunk_len);
    bool ok = true;
    for (uint32_t pos = off; ok && pos < off + size;) {
        const uint32_t c = pos / chunk_len;
        if (c + 1 >= chunk_at.size()) {
            ok = false;
            break;
        }
        packed.resize(chunk_at[c + 1] - chunk_at[c]);
        ok = fseek(f, chunk_at[c], SEEK_SET) == 0 && fread(packed.data(), 1, packed.size(), f) == packed.size();
        if (!ok) break;
        // Inflate the chunk as far as needed (a chunk starts a fresh deflate block).
        const uint32_t from = pos - c * chunk_len;
        const uint32_t want = std::min<uint32_t>(chunk_len, from + (off + size - pos));
        uzlib_uncomp d;
        memset(&d, 0, sizeof(d));
        uzlib_uncompress_init(&d, nullptr, 0);
        d.source = packed.data();
        d.source_limit = packed.data() + packed.size();
        d.dest_start = d.dest = chunk.data();
        d.dest_limit = chunk.data() + want;
        const int res = uzlib_uncompress(&d);
        if (res < 0 || static_cast<uint32_t>(d.dest - chunk.data()) < want) {
            ok = false;
            break;
        }
        out->append(reinterpret_cast<const char*>(chunk.data() + from), want - from);
        pos += want - from;
    }
    fclose(f);
    return ok;
}

void Dictionary::Scan() {
    books_.clear();
    // .ifo files in the folder and one level below.
    std::vector<std::string> ifos;
    auto collect = [&](const std::string& dir, int depth, auto& self) -> void {
        DIR* d = opendir(dir.c_str());
        if (d == nullptr) return;
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            const std::string path = dir + "/" + e->d_name;
            if (EndsWith(path, ".ifo")) ifos.push_back(path);
            else if (depth == 0 && e->d_type == DT_DIR) self(path, 1, self);
        }
        closedir(d);
    };
    collect(INKDESK_DICT_DIR, 0, collect);
    std::sort(ifos.begin(), ifos.end());
    for (const std::string& ifo : ifos) {
        FILE* f = fopen(ifo.c_str(), "rb");
        if (f == nullptr) continue;
        auto book = std::make_unique<Book>();
        book->base = ifo.substr(0, ifo.size() - 4);
        char line[512];
        while (fgets(line, sizeof(line), f)) {
            std::string s(line);
            while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
            const size_t eq = s.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = s.substr(0, eq), v = s.substr(eq + 1);
            if (k == "bookname") book->name = v;
            else if (k == "sametypesequence") book->types = v;
            else if (k == "idxoffsetbits") book->offset_bits = atoi(v.c_str()) == 64 ? 64 : 32;
        }
        fclose(f);
        if (book->name.empty()) book->name = book->base.substr(book->base.rfind('/') + 1);
        book->dz = !FileExists(book->base + ".dict") && FileExists(book->base + ".dict.dz");
        if (!FileExists(book->base + ".idx") || (!book->dz && !FileExists(book->base + ".dict"))) {
            ESP_LOGW(TAG, "%s: .idx or .dict missing", ifo.c_str());
            continue;
        }
        ESP_LOGI(TAG, "dictionary \"%s\"%s", book->name.c_str(), book->dz ? " (dictzip)" : "");
        books_.push_back(std::move(book));
    }
}

bool Dictionary::Lookup(const std::string& word, Result* out) {
    const std::string clean = Clean(word);
    if (clean.empty()) return false;
    const std::vector<std::string> tries = Variants(clean);
    for (const auto& book : books_) {
        for (const std::string& key : tries) {
            std::string head, data;
            uint32_t off = 0, size = 0;
            if (!book->Find(key, &head, &off, &size) || !book->ReadData(off, size, &data)) continue;
            // Fields: with sametypesequence their types are known (the last one
            // runs to the end); otherwise each starts with its type character.
            std::string text;
            size_t p = 0;
            for (size_t field = 0; p < data.size(); ++field) {
                char type;
                if (!book->types.empty()) {
                    if (field >= book->types.size()) break;
                    type = book->types[field];
                } else {
                    type = data[p++];
                }
                const bool last = !book->types.empty() && field + 1 == book->types.size();
                size_t end = data.size();
                if (islower(static_cast<unsigned char>(type))) { // text: '\0' ends it unless it is the last field
                    if (!last) {
                        const size_t z = data.find('\0', p);
                        end = z == std::string::npos ? data.size() : z;
                    }
                    const std::string part = PlainEntry(type, data.substr(p, end - p));
                    if (!part.empty()) text += (text.empty() ? "" : "\n") + part;
                    p = end + 1;
                } else { // binary (sound, picture): 32-bit size first, skipped
                    if (last) break;
                    if (p + 4 > data.size()) break;
                    // A size past the entry (a broken file) would wrap p around on 32 bits.
                    const uint32_t bytes = BigEndian32(reinterpret_cast<const uint8_t*>(data.data() + p));
                    if (bytes > data.size() - p - 4) break;
                    p += 4 + bytes;
                }
            }
            out->headword = head;
            out->text = text;
            out->dictionary = book->name;
            ESP_LOGI(TAG, "\"%s\" found as \"%s\" in %s", clean.c_str(), head.c_str(), book->name.c_str());
            return true;
        }
    }
    ESP_LOGI(TAG, "\"%s\" not found", clean.c_str());
    return false;
}

std::string Dictionary::Clean(const std::string& selection) {
    // Keep letters (any script), digits, inner hyphens and apostrophes.
    auto keep = [](unsigned char c) { return c >= 0x80 || isalnum(c); };
    size_t b = 0, e = selection.size();
    while (b < e && !keep(static_cast<unsigned char>(selection[b]))) ++b;
    while (e > b && !keep(static_cast<unsigned char>(selection[e - 1]))) --e;
    std::string out;
    for (size_t i = b; i < e; ++i) {
        const unsigned char c = static_cast<unsigned char>(selection[i]);
        if (c == '\n' || c == '\t') out += ' ';
        else out += static_cast<char>(c);
    }
    // Curly quotes inside a word (don’t): a plain apostrophe, as dictionaries spell it.
    for (size_t at; (at = out.find("\xE2\x80\x99")) != std::string::npos;) out.replace(at, 3, "'");
    // Typographic marks before or after the word that are not ASCII (“ ” … –),
    // and ASCII punctuation they had hidden ("“books,”"): until none is left.
    for (bool changed = true; changed;) {
        changed = false;
        for (const char* mark : {"\xE2\x80\x9C", "\xE2\x80\x9D", "\xE2\x80\xA6", "\xE2\x80\x93", "\xE2\x80\x94"}) {
            while (out.compare(0, 3, mark) == 0) out.erase(0, 3), changed = true;
            while (out.size() >= 3 && out.compare(out.size() - 3, 3, mark) == 0) out.erase(out.size() - 3), changed = true;
        }
        while (!out.empty() && !keep(static_cast<unsigned char>(out.front()))) out.erase(0, 1), changed = true;
        while (!out.empty() && !keep(static_cast<unsigned char>(out.back()))) out.pop_back(), changed = true;
    }
    return out;
}

std::vector<std::string> Dictionary::Variants(const std::string& word) {
    std::vector<std::string> v;
    auto add = [&](const std::string& s) {
        if (!s.empty() && std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s);
    };
    add(word);
    const std::string lower = LowerLatin(word); // "Đi", "Ăn" at a sentence start: đi, ăn
    add(lower);
    const std::string& w = lower;
    auto cut = [&](size_t n) { return w.substr(0, w.size() - n); };
    if (EndsWith(w, "'s")) add(cut(2));
    if (EndsWith(w, "ies")) add(cut(3) + "y");
    if (EndsWith(w, "es")) add(cut(2));
    if (EndsWith(w, "s") && !EndsWith(w, "ss")) add(cut(1));
    if (EndsWith(w, "ied")) add(cut(3) + "y");
    if (EndsWith(w, "ed")) {
        add(cut(2));
        add(cut(1)); // loved -> love
        const std::string stem = cut(2);
        if (stem.size() > 2 && stem[stem.size() - 1] == stem[stem.size() - 2]) add(stem.substr(0, stem.size() - 1)); // stopped
    }
    if (EndsWith(w, "ing")) {
        const std::string stem = cut(3);
        add(stem);
        add(stem + "e"); // making -> make
        if (stem.size() > 2 && stem[stem.size() - 1] == stem[stem.size() - 2]) add(stem.substr(0, stem.size() - 1)); // running
    }
    if (EndsWith(w, "er")) add(cut(2));
    if (EndsWith(w, "est")) add(cut(3));
    if (EndsWith(w, "ly")) add(cut(2));
    return v;
}

std::string Dictionary::PlainEntry(char type, const std::string& data) {
    if (type != 'h' && type != 'x' && type != 'g' && type != 'k' && type != 'w') {
        // Plain text (m, t phonetics, y ...): as it is.
        std::string out = data;
        while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
        return out;
    }
    // Markup: tags dropped, line-making tags as '\n', entities decoded.
    std::string out;
    for (size_t i = 0; i < data.size();) {
        const char c = data[i];
        if (c == '<') {
            const size_t gt = data.find('>', i);
            if (gt == std::string::npos) break;
            std::string tag = data.substr(i + 1, gt - i - 1);
            for (char& t : tag) t = static_cast<char>(tolower(static_cast<unsigned char>(t)));
            const bool closing = !tag.empty() && tag[0] == '/';
            const std::string name = tag.substr(closing ? 1 : 0, tag.find_first_of(" /\t", closing ? 1 : 0) - (closing ? 1 : 0));
            if (name == "br" || ((name == "p" || name == "div" || name == "li" || name == "tr" || name == "def" ||
                                  name == "blockquote" || name == "h1" || name == "h2" || name == "h3") && closing)) {
                if (!out.empty() && out.back() != '\n') out += '\n';
            } else if (name == "li" && !closing) {
                out += "• ";
            }
            i = gt + 1;
        } else if (c == '&') {
            const size_t semi = data.find(';', i);
            if (semi == std::string::npos || semi - i > 10) {
                out += c;
                ++i;
                continue;
            }
            const std::string ent = data.substr(i + 1, semi - i - 1);
            if (ent == "amp") out += '&';
            else if (ent == "lt") out += '<';
            else if (ent == "gt") out += '>';
            else if (ent == "quot") out += '"';
            else if (ent == "apos") out += '\'';
            else if (ent == "nbsp") out += ' ';
            else if (!ent.empty() && ent[0] == '#') {
                const uint32_t cp = ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X') ? strtoul(ent.c_str() + 2, nullptr, 16)
                                                                                         : strtoul(ent.c_str() + 1, nullptr, 10);
                if (cp > 0 && cp < 0x110000) AppendCodepoint(cp, out);
            } else {
                out += data.substr(i, semi - i + 1);
            }
            i = semi + 1;
        } else if (c == '\n' || c == '\r') {
            if (type == 'g' || type == 'x') {
                if (!out.empty() && out.back() != '\n') out += '\n';
            } else if (!out.empty() && out.back() != ' ' && out.back() != '\n') {
                out += ' ';
            }
            ++i;
        } else {
            out += c;
            ++i;
        }
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}
