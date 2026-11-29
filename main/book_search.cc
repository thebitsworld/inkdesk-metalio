#include "book_search.h"

#include "Utf8.h"
#include "highlights.h"
#include "text_page.h"

#include <algorithm>
#include <cstdio>

#include <esp_log.h>
#include <esp_timer.h>

#define TAG "Search"

namespace {

// Folded letter of U+00C0..U+024F and U+1EA0..U+1EFF (0: keep the letter).
char g_latin[0x190];
char g_viet[0x60];
bool g_ready = false;

char BaseOf(uint32_t cp) {
    // Decompose until a plain letter is left (ấ -> â -> a).
    for (int i = 0; i < 3 && cp >= 0xC0; ++i) {
        const uint32_t b = utf8DecomposedBase(cp);
        if (b == 0) break;
        cp = b;
    }
    if (cp == 0x0110 || cp == 0x0111) return 'd'; // Đ đ have no decomposition
    if (cp < 0x80) return static_cast<char>(cp >= 'A' && cp <= 'Z' ? cp + 0x20 : cp);
    return 0;
}

void BuildTables() {
    if (g_ready) return;
    for (uint32_t cp = 0xC0; cp < 0x250; ++cp) g_latin[cp - 0xC0] = BaseOf(cp);
    for (uint32_t cp = 0x1EA0; cp < 0x1F00; ++cp) g_viet[cp - 0x1EA0] = BaseOf(cp);
    g_ready = true;
}

// Where the window after one covering `part` (book offset `was`) may start
// instead of `cand`: not inside a picture line, whose "WxH@offset" numbers
// would be read as text there (FoldForSearch skips a picture line only from
// its mark). Back to the line's start, or past it when that is no progress.
size_t AvoidPictureLine(const std::string& part, size_t was, size_t cand) {
    const size_t rel = cand - was;
    if (rel == 0 || rel > part.size()) return cand;
    const size_t nl = part.rfind('\n', rel - 1);
    const size_t line = nl == std::string::npos ? 0 : nl + 1;
    if (line == rel || part.compare(line, sizeof(kImageMark) - 1, kImageMark) != 0) return cand;
    if (line > 0) return was + line;
    const size_t end = part.find('\n', rel);
    return end == std::string::npos ? was + part.size() : was + end + 1;
}

} // namespace

std::string FoldForSearch(const std::string& text, std::vector<uint32_t>* raw_pos) {
    BuildTables();
    std::string out;
    out.reserve(text.size());
    if (raw_pos) {
        raw_pos->clear();
        raw_pos->reserve(text.size());
    }
    const auto* s = reinterpret_cast<const unsigned char*>(text.data());
    const auto* end = s + text.size();
    const auto* start = s;
    while (s < end) {
        const auto* at = s;
        const unsigned char c = *s;
        if (c < 0x80) { // ASCII: lower case, newlines and tabs as spaces
            ++s;
            char f = static_cast<char>(c);
            if (c >= 'A' && c <= 'Z') f = static_cast<char>(c + 0x20);
            else if (c == '\n' || c == '\t' || c == '\r') f = ' ';
            out += f;
            if (raw_pos) raw_pos->push_back(static_cast<uint32_t>(at - start));
            continue;
        }
        const int len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (s + len > end) break;
        uint32_t cp = len == 1 ? c : len == 2 ? (c & 0x1F) : len == 3 ? (c & 0x0F) : (c & 0x07);
        for (int i = 1; i < len; ++i) cp = cp << 6 | (s[i] & 0x3F);
        s += len;
        char f = 0;
        if (cp == 0xE005) { // a picture paragraph "U+E005 <w>x<h>@<offset>": its numbers are not text
            while (s < end && *s != '\n') ++s;
            continue;
        }
        if (cp >= 0xC0 && cp < 0x250) f = g_latin[cp - 0xC0];
        else if (cp >= 0x1EA0 && cp < 0x1F00) f = g_viet[cp - 0x1EA0];
        else if ((cp >= 0x300 && cp < 0x370) || (cp >= 0xE000 && cp < 0xE010)) continue; // marks: dropped
        if (f != 0) {
            out += f;
            if (raw_pos) raw_pos->push_back(static_cast<uint32_t>(at - start));
        } else {
            for (int i = 0; i < len; ++i) {
                out += static_cast<char>(at[i]);
                if (raw_pos) raw_pos->push_back(static_cast<uint32_t>(at - start + i));
            }
        }
    }
    return out;
}

std::vector<TocEntry> SearchBook(const TxtBook& book, const std::string& query, int max) {
    std::vector<TocEntry> rows;
    std::string q = FoldForSearch(query);
    while (!q.empty() && q.back() == ' ') q.pop_back();
    while (!q.empty() && q.front() == ' ') q.erase(0, 1);
    if (q.empty()) return rows;
    const int64_t t0 = esp_timer_get_time();
    const size_t total = book.Size();
    const size_t overlap = q.size() * 4 + 16; // raw bytes a match can span
    std::vector<uint32_t> raw;
    size_t pos = 0, last_hit = SIZE_MAX;
    while (pos < total && static_cast<int>(rows.size()) < max) {
        size_t base = 0;
        const std::string& w = book.Window(pos, std::min(total, pos + TxtBook::kWindowBytes / 2), &base);
        if (pos < base || pos >= base + w.size()) break; // card unreadable
        const std::string part = w.substr(pos - base);
        const std::string folded = FoldForSearch(part, &raw);
        for (size_t at = folded.find(q); at != std::string::npos && static_cast<int>(rows.size()) < max;
             at = folded.find(q, at + 1)) {
            const size_t hit = pos + raw[at];
            if (last_hit != SIZE_MAX && hit <= last_hit) continue; // seen in the overlap
            last_hit = hit;
            // "…words before match words after…" from the plain text around it.
            const size_t from = raw[at] > 40 ? raw[at] - 40 : 0;
            const size_t to = std::min(part.size(), static_cast<size_t>(raw[at]) + 90);
            std::string snippet = BookPlainText(part.data() + from, part.data() + to);
            for (char& c : snippet) {
                if (c == '\n') c = ' ';
            }
            // Whole characters only at both ends.
            size_t b = 0;
            while (b < snippet.size() && (static_cast<uint8_t>(snippet[b]) & 0xC0) == 0x80) ++b;
            size_t e = snippet.size();
            if (e > b) { // drop a character cut at the end
                size_t k = e - 1;
                while (k > b && (static_cast<uint8_t>(snippet[k]) & 0xC0) == 0x80) --k;
                const uint8_t lead = static_cast<uint8_t>(snippet[k]);
                const size_t len = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
                if (k + len > e) e = k;
            }
            snippet = snippet.substr(b, e - b);
            char pct[16];
            snprintf(pct, sizeof(pct), "%u%% · ", static_cast<unsigned>(static_cast<uint64_t>(hit) * 100 / std::max<size_t>(total, 1)));
            TocEntry row;
            row.offset = hit;
            row.label = std::string(pct) + (from > 0 ? "…" : "") + snippet + "…";
            rows.push_back(std::move(row));
        }
        const size_t next = pos + part.size();
        if (next >= total) break;
        const size_t was = pos;
        pos = next > overlap ? next - overlap : next;
        pos = AvoidPictureLine(part, was, pos);
        if (pos <= was) pos = next; // a short window: no overlap, but always forward
    }
    ESP_LOGI(TAG, "\"%s\": %u place(s) in %lld ms", query.c_str(), static_cast<unsigned>(rows.size()),
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return rows;
}
