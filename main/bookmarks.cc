#include "bookmarks.h"

#include "highlights.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <esp_log.h>

#define TAG "Bookmarks"

namespace {

constexpr const char* kFileHeader = "inkdesk-bookmarks 1";
constexpr size_t kSnippetBytes = 300; // text read for a bookmark's first words
constexpr int kSnippetChars = 60;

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

} // namespace

void Bookmarks::Load(const std::string& path, const TxtBook* book) {
    book_ = nullptr;
    file_.clear();
    items_.clear();
    rows_.clear();
    if (path.empty() || book == nullptr || book->Path().empty()) return; // built-in sample: nothing kept
    book_ = book;
    file_ = std::string(BookCacheDir()) + "/" + BookKey(path) + ".bm";
    FILE* f = fopen(file_.c_str(), "rb");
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
        if (b.offset < book->Size()) items_.push_back(b);
    }
    fclose(f);
    std::sort(items_.begin(), items_.end(), [](const Bookmark& a, const Bookmark& b) { return a.offset < b.offset; });
    ESP_LOGI(TAG, "%u bookmark(s) from %s", static_cast<unsigned>(items_.size()), file_.c_str());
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
    const std::string tmp = file_ + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) return false;
    fprintf(f, "%s\n", kFileHeader);
    for (const Bookmark& b : items_) {
        fprintf(f, "%u\t%lld\t%s\n", static_cast<unsigned>(b.offset), static_cast<long long>(b.created), b.snippet.c_str());
    }
    const bool ok = fclose(f) == 0;
    remove(file_.c_str());
    return ok && rename(tmp.c_str(), file_.c_str()) == 0;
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
