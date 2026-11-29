#include "bookmarks.h"

#include "safe_file.h"

#include "highlights.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include <esp_log.h>

#define TAG "Bookmarks"

namespace {

constexpr const char* kFileHeader = "inkdesk-bookmarks 1";
constexpr size_t kSnippetBytes = 300; // text read for a bookmark's first words
constexpr int kSnippetChars = 60;
constexpr size_t kSearchSpan = 32 * 1024; // how far from its old place a moved bookmark is looked for

// The first words of the page at `offset`: plain text, one line.
std::string SnippetAt(const TxtBook* book, size_t offset) {
    size_t base = 0;
    const std::string& w = book->Window(offset, offset + kSnippetBytes, &base);
    if (offset < base || offset >= base + w.size()) return {};
    const size_t end = std::min(w.size(), offset - base + kSnippetBytes);
    std::string plain = BookPlainText(w.data() + (offset - base), w.data() + end);
    std::string out;
    int chars = 0;
    bool space = false;
    for (char c : plain) {
        const bool blank = c == '\n' || c == '\t' || c == ' ';
        if (blank) {
            space = !out.empty();
            continue;
        }
        if ((static_cast<uint8_t>(c) & 0xC0) != 0x80) { // a new character
            if (chars == kSnippetChars) break;
            if (space) {
                out += ' ';
                ++chars;
            }
            space = false;
            ++chars;
        }
        out += c;
    }
    return out;
}

// [p, end) as SnippetAt writes it (no marks or picture lines, blank runs as
// one space, none leading), with the offset (from `p`) of every byte kept.
std::string Collapsed(const char* p, const char* end, std::vector<uint32_t>* pos) {
    std::vector<uint32_t> raw;
    const std::string plain = BookPlainText(p, end, &raw);
    std::string out;
    bool space = false;
    for (size_t i = 0; i < plain.size(); ++i) {
        const char c = plain[i];
        if (c == '\n' || c == '\t' || c == ' ') {
            space = !out.empty();
            continue;
        }
        if (space) {
            out += ' ';
            pos->push_back(raw[i]);
            space = false;
        }
        out += c;
        pos->push_back(raw[i]);
    }
    return out;
}

// The text moved (a newer cache version, or the TXT was edited): find the
// bookmark's first words near its old place, as Highlights does with its
// quotes. Returns false when they are not found.
bool Relocate(const TxtBook* book, Bookmark* b) {
    const size_t lo = b->offset > kSearchSpan ? b->offset - kSearchSpan : 0;
    size_t base = 0;
    const std::string& w = book->Window(lo, b->offset + kSearchSpan, &base);
    std::vector<uint32_t> pos;
    const std::string text = Collapsed(w.data(), w.data() + w.size(), &pos);
    size_t best = std::string::npos, best_dist = SIZE_MAX;
    for (size_t at = text.find(b->snippet); at != std::string::npos; at = text.find(b->snippet, at + 1)) {
        const size_t abs = base + pos[at];
        const size_t dist = abs > b->offset ? abs - b->offset : b->offset - abs;
        if (dist < best_dist) {
            best = abs;
            best_dist = dist;
        }
    }
    if (best == std::string::npos) return false;
    // Keep the heading or style marks right before the words with them.
    while (best >= base + 3) {
        const uint8_t* m = reinterpret_cast<const uint8_t*>(w.data() + (best - base) - 3);
        if (m[0] != 0xEE || m[1] != 0x80 || m[2] < 0x80 || m[2] > 0x86) break;
        best -= 3;
    }
    b->offset = best;
    b->snippet = SnippetAt(book, best); // the words as the text now has them
    return true;
}

} // namespace

void Bookmarks::Load(const std::string& path, const TxtBook* book) {
    book_ = nullptr;
    file_.clear();
    items_.clear();
    rows_.clear();
    if (path.empty() || book == nullptr || book->Path().empty()) return; // built-in sample: nothing kept
    book_ = book;
    file_ = std::string(BookCacheDir()) + "/" + BookKey(path) + ".bm";
    FILE* f = OpenSafely(file_);
    if (f == nullptr) return;
    char line[512];
    bool header = true;
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (header) {
            header = false;
            if (s != kFileHeader) break;
            continue;
        }
        const size_t t1 = s.find('\t'), t2 = t1 == std::string::npos ? t1 : s.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        Bookmark b;
        b.offset = strtoul(s.c_str(), nullptr, 10);
        b.created = strtoll(s.c_str() + t1 + 1, nullptr, 10);
        b.snippet = s.substr(t2 + 1);
        items_.push_back(b);
    }
    fclose(f);
    // A bookmark whose first words are no longer at its offset belongs to an
    // older text: move it to where they are now. In book order, so that
    // bookmarks near each other are checked in one text window.
    auto by_offset = [](const Bookmark& a, const Bookmark& b) { return a.offset < b.offset; };
    std::sort(items_.begin(), items_.end(), by_offset);
    int moved = 0, lost = 0;
    for (Bookmark& b : items_) {
        if (b.snippet.empty() || (b.offset < book->Size() && SnippetAt(book, b.offset) == b.snippet)) continue;
        const size_t was = b.offset;
        const std::string words = b.snippet;
        if (Relocate(book, &b)) {
            moved += b.offset != was || b.snippet != words;
        } else {
            ++lost; // kept (at the end if the text got shorter); the reader can remove it
        }
    }
    for (Bookmark& b : items_) {
        if (b.offset >= book->Size()) b.offset = book->Size() > 0 ? book->Size() - 1 : 0;
    }
    std::sort(items_.begin(), items_.end(), by_offset);
    ESP_LOGI(TAG, "%u bookmark(s) from %s (%d moved, %d not found)", static_cast<unsigned>(items_.size()),
             file_.c_str(), moved, lost);
    if (moved > 0 && !Save()) ESP_LOGW(TAG, "%s: not saved", file_.c_str());
}

bool Bookmarks::Has(size_t begin, size_t end) const {
    return std::any_of(items_.begin(), items_.end(), [&](const Bookmark& b) { return b.offset >= begin && b.offset < end; });
}

void Bookmarks::Toggle(size_t begin, size_t end) {
    if (!Enabled()) return;
    const size_t before = items_.size();
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [&](const Bookmark& b) { return b.offset >= begin && b.offset < end; }),
                 items_.end());
    if (items_.size() == before) {
        Bookmark b;
        b.offset = begin;
        b.created = static_cast<int64_t>(time(nullptr));
        b.snippet = SnippetAt(book_, begin);
        items_.insert(std::upper_bound(items_.begin(), items_.end(), b,
                                       [](const Bookmark& x, const Bookmark& y) { return x.offset < y.offset; }),
                      b);
    }
    if (!Save()) ESP_LOGW(TAG, "%s: not saved", file_.c_str());
}

bool Bookmarks::Save() const {
    FILE* f = CreateSafely(file_, "wb");
    if (f == nullptr) return false;
    bool ok = fprintf(f, "%s\n", kFileHeader) > 0;
    for (const Bookmark& b : items_) {
        ok = ok && fprintf(f, "%u\t%lld\t%s\n", static_cast<unsigned>(b.offset), static_cast<long long>(b.created),
                           b.snippet.c_str()) > 0;
    }
    return CommitFile(f, file_, ok);
}

const std::vector<TocEntry>& Bookmarks::Rows() {
    rows_.clear();
    const size_t total = book_ ? book_->Size() : 0;
    for (const Bookmark& b : items_) {
        TocEntry e;
        e.offset = b.offset;
        char pct[16];
        snprintf(pct, sizeof(pct), "%u%% · ", total ? static_cast<unsigned>(static_cast<uint64_t>(b.offset) * 100 / total) : 0);
        e.label = pct + (b.snippet.empty() ? std::string("…") : b.snippet);
        rows_.push_back(e);
    }
    return rows_;
}
