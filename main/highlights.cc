#include "highlights.h"

#include "safe_file.h"

#include "text_page.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

#include <esp_log.h>

#define TAG "Highlights"

namespace {

constexpr const char* kFileHeader = "inkdesk-highlights 1";
constexpr size_t kSearchSpan = 32 * 1024; // how far from its old place a moved quote is looked for

// The private-use marks of the normalised text (heading U+E000, styles,
// pictures, notes): U+E000..U+E006, three bytes each.
bool PrivateMarkAt(const char* p, const char* end) {
    return end - p >= 3 && static_cast<uint8_t>(p[0]) == 0xEE && static_cast<uint8_t>(p[1]) == 0x80 &&
           static_cast<uint8_t>(p[2]) >= 0x80 && static_cast<uint8_t>(p[2]) <= 0x86;
}

// Text as a reader sees it: no marks, no picture lines. With `raw_pos`,
// also the offset (from `p`) of every byte kept.
std::string PlainText(const char* p, const char* end, std::vector<uint32_t>* raw_pos = nullptr) {
    const char* const start = p;
    std::string out;
    bool line_start = true;
    while (p < end) {
        if (line_start && end - p >= 3 && memcmp(p, kImageMark, 3) == 0) { // a picture line
            while (p < end && *p != '\n') ++p;
            if (p < end) ++p;
            continue;
        }
        if (PrivateMarkAt(p, end)) {
            p += 3;
            line_start = false;
            continue;
        }
        line_start = *p == '\n';
        if (raw_pos) raw_pos->push_back(static_cast<uint32_t>(p - start));
        out += *p++;
    }
    return out;
}

std::string Escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    return out;
}

std::string Unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[++i];
            out += c == 'n' ? '\n' : c == 't' ? '\t' : c;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::vector<std::string> SplitTabs(const std::string& line) {
    std::vector<std::string> parts;
    size_t from = 0;
    while (true) {
        const size_t tab = line.find('\t', from);
        parts.push_back(line.substr(from, tab == std::string::npos ? std::string::npos : tab - from));
        if (tab == std::string::npos) break;
        from = tab + 1;
    }
    return parts;
}

} // namespace

std::string BookPlainText(const char* p, const char* end, std::vector<uint32_t>* raw_pos) {
    return PlainText(p, end, raw_pos);
}

std::string SafeFileName(const std::string& title) {
    std::string out;
    for (unsigned char c : title) {
        if (c < 0x20 || strchr("\\/:*?\"<>|", c)) out += '_';
        else out += static_cast<char>(c);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    if (out.size() > 120) { // FAT long names are at most 255 UTF-16 units; keep it short
        out.resize(120);
        while (!out.empty() && (static_cast<uint8_t>(out.back()) & 0xC0) == 0x80) out.pop_back();
        if (!out.empty() && static_cast<uint8_t>(out.back()) >= 0xC0) out.pop_back();
    }
    return out.empty() ? "book" : out;
}

void Highlights::Clear() {
    book_ = nullptr;
    file_.clear();
    export_path_.clear();
    items_.clear();
}

std::string Highlights::QuoteOf(size_t begin, size_t end) const {
    if (book_ == nullptr || end <= begin) return {};
    size_t base = 0;
    const std::string& w = book_->Window(begin, end, &base);
    if (begin < base || end > base + w.size()) return {};
    return PlainText(w.data() + (begin - base), w.data() + (end - base));
}

void Highlights::Load(const std::string& path, const TxtBook* book) {
    Clear();
    if (path.empty() || book == nullptr || book->Path().empty()) return; // built-in sample: nothing kept
    book_ = book;
    file_ = std::string(BookCacheDir()) + "/" + BookKey(path) + ".hl";
    export_path_ = std::string(INKDESK_NOTES_DIR) + "/" + SafeFileName(book->Title()) + ".md";
    FILE* f = OpenSafely(file_);
    if (f == nullptr) return;
    std::string all;
    char buf[1024];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) all.append(buf, n);
    fclose(f);
    size_t pos = all.find('\n');
    if (pos == std::string::npos || all.compare(0, pos, kFileHeader) != 0) {
        ESP_LOGW(TAG, "%s: not a highlights file", file_.c_str());
        return;
    }
    int moved = 0, lost = 0;
    for (++pos; pos < all.size();) {
        size_t nl = all.find('\n', pos);
        if (nl == std::string::npos) nl = all.size();
        const std::vector<std::string> f5 = SplitTabs(all.substr(pos, nl - pos));
        pos = nl + 1;
        if (f5.size() < 5) continue;
        Highlight h;
        h.begin = strtoul(f5[0].c_str(), nullptr, 10);
        h.end = strtoul(f5[1].c_str(), nullptr, 10);
        h.created = strtoll(f5[2].c_str(), nullptr, 10);
        h.quote = Unescape(f5[3]);
        h.note = Unescape(f5[4]);
        if (h.quote.empty() || h.end <= h.begin) continue;
        if (h.end > book->Size() || QuoteOf(h.begin, h.end) != h.quote) {
            // The text moved (a newer cache version): look for the quote nearby.
            const size_t lo = h.begin > kSearchSpan ? h.begin - kSearchSpan : 0;
            size_t base = 0;
            const std::string& w = book->Window(lo, h.begin + kSearchSpan, &base);
            // Search the plain text (the quote has no marks), then map back.
            std::vector<uint32_t> raw_pos;
            const std::string plain = PlainText(w.data(), w.data() + w.size(), &raw_pos);
            size_t best = std::string::npos, best_end = 0, best_dist = SIZE_MAX;
            for (size_t at = plain.find(h.quote); at != std::string::npos; at = plain.find(h.quote, at + 1)) {
                const size_t abs = base + raw_pos[at];
                const size_t dist = abs > h.begin ? abs - h.begin : h.begin - abs;
                if (dist < best_dist) {
                    best = abs;
                    best_end = base + raw_pos[at + h.quote.size() - 1] + 1;
                    best_dist = dist;
                }
            }
            if (best != std::string::npos) {
                h.begin = best;
                h.end = best_end;
                ++moved;
            } else {
                h.found = false;
                ++lost;
            }
        }
        items_.push_back(std::move(h));
    }
    std::sort(items_.begin(), items_.end(), [](const Highlight& a, const Highlight& b) { return a.begin < b.begin; });
    ESP_LOGI(TAG, "%s: %u highlights (%d moved, %d not found)", book->Title().c_str(),
             static_cast<unsigned>(items_.size()), moved, lost);
    if (moved > 0) Save();
}

bool Highlights::Overlaps(size_t begin, size_t end) const { return Find(begin, end) != nullptr; }

const Highlight* Highlights::Find(size_t begin, size_t end) const {
    for (const Highlight& h : items_) {
        if (h.found && begin < h.end && end > h.begin) return &h;
    }
    return nullptr;
}

bool Highlights::SetNote(size_t begin, const std::string& note) {
    for (Highlight& h : items_) {
        if (h.begin != begin) continue;
        // No trailing blank lines or spaces.
        std::string n = note;
        while (!n.empty() && (n.back() == ' ' || n.back() == '\n')) n.pop_back();
        if (n == h.note) return true;
        h.note = std::move(n);
        ESP_LOGI(TAG, "note at %u: %u bytes", static_cast<unsigned>(begin), static_cast<unsigned>(h.note.size()));
        const bool saved = Save();
        Export();
        return saved;
    }
    return false;
}

bool Highlights::Add(size_t begin, size_t end) {
    if (!Enabled() || end <= begin) return false;
    Highlight h;
    h.begin = begin;
    h.end = end;
    // Merge with the highlights it touches; they are removed only once the
    // merged text could be read (else a card error would lose them and their notes).
    auto touches = [&](const Highlight& o) { return o.found && begin <= o.end && end >= o.begin; };
    for (const Highlight& o : items_) {
        if (!touches(o)) continue;
        h.begin = std::min(h.begin, o.begin);
        h.end = std::max(h.end, o.end);
    }
    h.quote = QuoteOf(h.begin, h.end);
    if (h.quote.empty()) return false;
    for (auto it = items_.begin(); it != items_.end();) {
        if (touches(*it)) {
            if (!it->note.empty()) h.note += (h.note.empty() ? "" : "\n") + it->note;
            it = items_.erase(it);
        } else {
            ++it;
        }
    }
    h.created = static_cast<int64_t>(time(nullptr));
    items_.insert(std::upper_bound(items_.begin(), items_.end(), h,
                                   [](const Highlight& a, const Highlight& b) { return a.begin < b.begin; }),
                  std::move(h));
    ESP_LOGI(TAG, "added %u..%u (%u highlights)", static_cast<unsigned>(begin), static_cast<unsigned>(end),
             static_cast<unsigned>(items_.size()));
    const bool saved = Save();
    Export();
    return saved;
}

int Highlights::RemoveOverlapping(size_t begin, size_t end) {
    const size_t before = items_.size();
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [&](const Highlight& h) { return h.found && begin < h.end && end > h.begin; }),
                 items_.end());
    const int removed = static_cast<int>(before - items_.size());
    if (removed > 0) {
        ESP_LOGI(TAG, "removed %d (%u left)", removed, static_cast<unsigned>(items_.size()));
        Save();
        Export();
    }
    return removed;
}

bool Highlights::Save() const {
    if (!Enabled()) return false;
    mkdir(BookCacheDir(), 0775);
    FILE* f = CreateSafely(file_, "wb");
    if (f == nullptr) {
        ESP_LOGW(TAG, "cannot write %s", file_.c_str());
        return false;
    }
    bool ok = fprintf(f, "%s\n", kFileHeader) > 0;
    for (const Highlight& h : items_) {
        ok = ok && fprintf(f, "%u\t%u\t%lld\t%s\t%s\n", static_cast<unsigned>(h.begin), static_cast<unsigned>(h.end),
                           static_cast<long long>(h.created), Escape(h.quote).c_str(), Escape(h.note).c_str()) > 0;
    }
    return CommitFile(f, file_, ok);
}

bool Highlights::Export() const {
    if (!Enabled() || book_ == nullptr) return false;
    if (items_.empty()) {
        remove(export_path_.c_str());
        remove(TmpPathOf(export_path_).c_str()); // else a left-over copy would come back
        return true;
    }
    mkdir(INKDESK_NOTES_DIR, 0775);
    FILE* f = CreateSafely(export_path_, "wb");
    if (f == nullptr) {
        ESP_LOGW(TAG, "cannot write %s", export_path_.c_str());
        return false;
    }
    fprintf(f, "# %s\n", book_->Title().c_str());
    const TocEntry* chapter = nullptr;
    for (const Highlight& h : items_) {
        const TocEntry* c = nullptr;
        for (const TocEntry& e : book_->Toc()) {
            if (e.offset <= h.begin && (c == nullptr || e.offset >= c->offset)) c = &e;
        }
        if (c != nullptr && c != chapter) fprintf(f, "\n## %s\n", StripStyleMarks(c->label).c_str());
        chapter = c;
        fputc('\n', f);
        // Quote, one "> " line per paragraph.
        size_t from = 0;
        while (from <= h.quote.size()) {
            size_t nl = h.quote.find('\n', from);
            if (nl == std::string::npos) nl = h.quote.size();
            if (nl > from) fprintf(f, "> %s\n", h.quote.substr(from, nl - from).c_str());
            from = nl + 1;
        }
        if (!h.note.empty()) fprintf(f, "\n%s\n", h.note.c_str());
        const unsigned pct =
            book_->Size() ? static_cast<unsigned>(static_cast<uint64_t>(h.begin) * 100 / book_->Size()) : 0;
        char when[32] = "";
        if (h.created > 1577836800) { // after 2020: the clock was set
            const time_t t = static_cast<time_t>(h.created);
            struct tm tm = {};
            localtime_r(&t, &tm);
            strftime(when, sizeof(when), " · %Y-%m-%d", &tm);
        }
        fprintf(f, "\n*%u%%%s%s*\n", pct, when, h.found ? "" : " · (không còn tìm thấy trong sách)");
    }
    const bool ok = CommitFile(f, export_path_);
    ESP_LOGI(TAG, "exported %u highlights to %s", static_cast<unsigned>(items_.size()), export_path_.c_str());
    return ok;
}
