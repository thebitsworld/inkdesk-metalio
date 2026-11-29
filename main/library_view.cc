#include "library_view.h"

#include "book_search.h"
#include "settings.h"
#include "thumbnail.h"
#include "txt_book.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>

#include <esp_log.h>

#define TAG "Library"

using namespace ui;

namespace {

constexpr int kCoverW = 150, kCoverH = 212; // thumbnails are made this size
constexpr int kCellH = kCoverH + 66;         // cover, progress bar, its label
constexpr int kListRowH = 92;
constexpr int kListBottom = kTabBarY - 60;   // the page footer above the tab bar
constexpr int kFinished = 980;               // per mille counted as read through

// ".txt" or ".epub" (any case); also skips hidden and macOS "._" files.
bool IsBook(const std::string& name) {
    if (name.empty() || name[0] == '.') return false;
    const size_t dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return false;
    std::string ext = name.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    return ext == ".txt" || ext == ".epub";
}

std::string Stem(const std::string& name) { return name.substr(0, name.find_last_of('.')); }

std::string HumanSize(size_t bytes) {
    char buf[24];
    if (bytes >= 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
    else snprintf(buf, sizeof(buf), "%u KB", static_cast<unsigned>((bytes + 1023) / 1024));
    return buf;
}

std::string ProgressText(int p) {
    if (p < 0) return "Mới";
    if (p >= kFinished) return "Đã đọc xong";
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", std::max(1, p / 10));
    return buf;
}

} // namespace

void LibraryView::Scan(bool sd_mounted) {
    sd_mounted_ = sd_mounted;
    entries_.clear();
    if (sd_mounted) {
        for (const std::string& dir : {std::string(METALIO_SD_MOUNT) + "/books", std::string(METALIO_SD_MOUNT)}) {
            DIR* d = opendir(dir.c_str());
            if (d == nullptr) continue;
            while (dirent* e = readdir(d)) {
                const std::string name = e->d_name;
                if (!IsBook(name)) continue;
                const std::string path = dir + "/" + name;
                struct stat st = {};
                if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
                entries_.push_back({path, Stem(name), static_cast<size_t>(st.st_size), -1, FoldForSearch(Stem(name))});
            }
            closedir(d);
        }
        std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.title < b.title; });
    }
    RefreshProgress();
    page_ = 0;
    ESP_LOGI(TAG, "%u books (sd %s)", static_cast<unsigned>(entries_.size()), sd_mounted ? "mounted" : "missing");
}

void LibraryView::RefreshProgress() {
    for (Entry& e : entries_) e.progress = e.path.empty() ? -1 : BookProgress(e.path);
}

void LibraryView::SetLastBook(const std::string& path, const std::string& chapter) {
    last_path_ = path;
    last_chapter_ = chapter;
}

void LibraryView::SetQuery(const std::string& query) {
    query_ = query;
    folded_query_ = FoldForSearch(query);
    page_ = 0;
}

bool LibraryView::Grid() const { return Settings::Get().Index(Setting::kLibraryView) == 0; }

bool LibraryView::Passes(const Entry& e, Filter f) const {
    if (!folded_query_.empty() && e.folded.find(folded_query_) == std::string::npos) return false;
    switch (f) {
    case Filter::kAll: return true;
    // 0 is a book opened and still on its first page ("1%"): being read, not new.
    case Filter::kReading: return e.progress >= 0 && e.progress < kFinished;
    case Filter::kUnread: return e.progress < 0;
    case Filter::kFinished: return e.progress >= kFinished;
    }
    return true;
}

std::vector<const LibraryView::Entry*> LibraryView::Visible() const {
    std::vector<const Entry*> out;
    for (const Entry& e : entries_) {
        if (Passes(e, filter_)) out.push_back(&e);
    }
    return out;
}

int LibraryView::CountOf(Filter f) const {
    int n = 0;
    for (const Entry& e : entries_) n += Passes(e, f);
    return n;
}

const LibraryView::Entry* LibraryView::Find(const std::string& path) const {
    for (const Entry& e : entries_) {
        if (e.path == path) return &e;
    }
    return nullptr;
}

std::string LibraryView::TitleOf(const std::string& path) const {
    const Entry* e = Find(path);
    return e ? e->title : std::string();
}

int LibraryView::ProgressOf(const std::string& path) const {
    const Entry* e = Find(path);
    return e ? e->progress : -1;
}

void LibraryView::DrawCoverOf(const std::string& path, int x, int y, int w, int h) {
    if (const Entry* e = Find(path)) DrawCover(*e, x, y, w, h);
}

int LibraryView::Rows() const {
    const int room = kListBottom - list_top_;
    return std::max(1, Grid() ? room / kCellH : room / kListRowH);
}

int LibraryView::PerPage() const { return Grid() ? 3 * Rows() : Rows(); }

int LibraryView::PageCount() const {
    const int n = static_cast<int>(Visible().size());
    return std::max(1, (n + PerPage() - 1) / PerPage());
}

void LibraryView::Page(int delta) {
    const int next = std::clamp(page_ + delta, 0, PageCount() - 1);
    if (next == page_) return;
    page_ = next;
    Show();
}

void LibraryView::DrawCover(const Entry& e, int x, int y, int w, int h) {
    Thumbnail thumb;
    bool have = !e.path.empty() && thumb.Load(e.path);
    if (!have && !e.path.empty() && IsEpubPath(e.path) && no_cover_.count(e.path) == 0) {
        // Not opened yet: the cover straight from the file, kept for next time.
        thumb = Thumbnail::FromEpub(e.path, kCoverW, kCoverH);
        have = thumb.w > 0;
        if (have) thumb.Save(e.path);
        else no_cover_.insert(e.path);
    }
    if (have && thumb.w <= w && thumb.h <= h) {
        const int tx = x + (w - thumb.w) / 2, ty = y + h - thumb.h; // standing on the shelf line
        thumb.Draw(tx, ty);
        Frame({tx - 2, ty - 2, thumb.w + 4, thumb.h + 4}, 2, kBlack);
        return;
    }
    // No cover: the title in a gray frame.
    Fill({x, y, w, h}, 14);
    Frame({x, y, w, h}, 2, kInk3);
    const std::vector<std::string> lines = Wrap(UiSize::kSmall, e.title, w - 20, 5);
    const int step = LineHeight(UiSize::kSmall);
    int base = y + h - 18 - (static_cast<int>(lines.size()) - 1) * step;
    for (const std::string& l : lines) {
        Text(UiSize::kSmall, l, x + 10, base, kBlack, 14);
        base += step;
    }
}

void LibraryView::DrawCard() {
    const Entry* e = last_path_.empty() ? nullptr : Find(last_path_);
    has_card_ = e != nullptr;
    if (!has_card_) return;
    card_ = {kPad, kStatusH + kHeaderH + 4, kW - 2 * kPad, 244};
    Frame(card_, 3, kBlack);
    DrawCover(*e, card_.x + 14, card_.y + 16, kCoverW, kCoverH);
    const int x = card_.x + 14 + kCoverW + 22, w = card_.Right() - 18 - x;
    int y = card_.y + 16 + Ascender(UiSize::kCaption);
    Text(UiSize::kCaption, "ĐỌC TIẾP", x, y, kInk2);
    const std::vector<std::string> title = Wrap(UiSize::kLargeBold, e->title, w, 2);
    for (const std::string& l : title) {
        y += LineHeight(UiSize::kLargeBold) - 2;
        Text(UiSize::kLargeBold, l, x, y);
    }
    if (!last_chapter_.empty() && title.size() < 2) { // two title lines leave no room above the bar
        y += LineHeight(UiSize::kSmall);
        Text(UiSize::kSmall, last_chapter_, x, y, kInk2, kWhite, w);
    }
    const int bar_y = card_.Bottom() - 74;
    const std::string pct = ProgressText(std::max(e->progress, 0));
    const int pw = Width(UiSize::kSmall, pct);
    ProgressBar({x, bar_y, w - pw - 16, 12}, std::max(e->progress, 0));
    Text(UiSize::kSmall, pct, x + w - pw, bar_y + 14);
    if (!today_line_.empty()) Text(UiSize::kCaption, today_line_, x, card_.Bottom() - 22, kInk2, kWhite, w);
}

void LibraryView::DrawChips() {
    chips_.clear();
    const int y = has_card_ ? card_.Bottom() + 18 : kStatusH + kHeaderH + 8;
    int x = kPad;
    clear_query_ = {};
    if (!query_.empty()) {
        // A search is on: its chip clears it.
        // A long query is cut so the chip and its "×" stay on screen.
        const int room = kW - 2 * kPad - 28 - Width(UiSize::kSmall, "Tìm:   ×");
        clear_query_ = Chip(x, y, "Tìm: " + EllipsizeLine(Face(UiSize::kSmall), query_, room) + "  ×", true);
        x = clear_query_.Right() + 12;
    }
    struct C {
        Filter f;
        const char* label;
    };
    static const C kChips[] = {{Filter::kAll, "Tất cả"}, {Filter::kReading, "Đang đọc"}, {Filter::kUnread, "Chưa đọc"},
                               {Filter::kFinished, "Đã đọc"}};
    // With the counts when they all fit, else the count of "Tất cả" only.
    std::string labels[4];
    for (bool counts : {true, false}) {
        int w = x;
        for (int i = 0; i < 4; ++i) {
            labels[i] = kChips[i].label;
            if (counts || i == 0) labels[i] += " " + std::to_string(CountOf(kChips[i].f));
            w += Width(UiSize::kSmall, labels[i]) + 28 + 8;
        }
        if (w - 8 <= kW - kPad) break;
    }
    for (int i = 0; i < 4; ++i) {
        if (x + Width(UiSize::kSmall, labels[i]) + 28 > kW - kPad) break; // a search chip took the room
        const Rect r = Chip(x, y, labels[i], filter_ == kChips[i].f);
        chips_.push_back({r, kChips[i].f});
        x = r.Right() + 8;
    }
    list_top_ = y + 54 + 22;
}

void LibraryView::DrawGrid(const std::vector<const Entry*>& page) {
    const int cell_w = (kW - 2 * kPad) / 3;
    for (size_t i = 0; i < page.size(); ++i) {
        const Entry& e = *page[i];
        const int cx = kPad + static_cast<int>(i % 3) * cell_w, top = list_top_ + static_cast<int>(i / 3) * kCellH;
        const int x = cx + (cell_w - kCoverW) / 2;
        DrawCover(e, x, top, kCoverW, kCoverH);
        const int bar_y = top + kCoverH + 12;
        if (e.progress > 0) ProgressBar({x, bar_y, kCoverW, 6}, e.progress);
        Text(UiSize::kCaption, ProgressText(e.progress), x, bar_y + 34, kInk2);
        cells_.push_back({{cx, top, cell_w, kCellH}, &e});
    }
}

void LibraryView::DrawList(const std::vector<const Entry*>& page) {
    for (size_t i = 0; i < page.size(); ++i) {
        const Entry& e = *page[i];
        const int top = list_top_ + static_cast<int>(i) * kListRowH;
        const Rect r{kPad, top, kW - 2 * kPad, kListRowH};
        const std::string meta =
            e.path.empty() ? "có sẵn trong máy" : (IsEpubPath(e.path) ? "EPUB · " : "TXT · ") + HumanSize(e.bytes);
        const std::string pct = ProgressText(e.progress);
        const int pw = Width(UiSize::kSmall, pct);
        Text(UiSize::kBody, e.title, r.x, top + 40, kBlack, kWhite, r.w - pw - 24);
        Text(UiSize::kCaption, meta, r.x, top + 74, kInk2);
        TextRight(UiSize::kSmall, pct, r.Right(), top + 54, kInk2);
        HLine(r.x, r.Bottom() - 1, r.w, 1, kRule);
        cells_.push_back({r, &e});
    }
}

void LibraryView::Show() {
    metalio_panel_clear();
    StatusBar();
    Header("Thư viện", false, "", false);
    search_ = {kW - kPad - 64, kStatusH + 14, 64, 64};
    Ring(search_.CenterX(), search_.CenterY(), 32, 3, kBlack);
    DrawIcon(Icon::kSearch, search_.CenterX() - 16, search_.CenterY() - 16, 32);
    DrawCard();
    DrawChips();
    cells_.clear();
    const std::vector<const Entry*> visible = Visible();
    page_ = std::min(page_, PageCount() - 1);
    const int first = page_ * PerPage();
    const int last = std::min(static_cast<int>(visible.size()), first + PerPage());
    const std::vector<const Entry*> page(visible.begin() + first, visible.begin() + std::max(first, last));
    if (!sd_mounted_) {
        Text(UiSize::kBody, "Không đọc được thẻ nhớ.", kPad, list_top_ + 60);
    } else if (page.empty()) {
        Text(UiSize::kBody, query_.empty() ? "Không có sách nào ở đây." : "Không thấy sách có tên này.", kPad, list_top_ + 60);
    }
    if (sd_mounted_ && entries_.empty()) {
        Text(UiSize::kSmall, "Chép tệp .txt/.epub vào thư mục books trên thẻ nhớ.", kPad, kListBottom - 20, kInk2);
    }
    if (Grid()) DrawGrid(page);
    else DrawList(page);
    const int footer = PageFooter(page_, PageCount(), true, "");
    // The view switch at the left of the footer, the chosen one bold.
    const int baseline = footer + 38;
    int x = kPad;
    x += Text(Grid() ? UiSize::kSmallBold : UiSize::kSmall, "Lưới", x, baseline, Grid() ? kBlack : kInk2);
    x += Text(UiSize::kSmall, "  |  ", x, baseline, kInk3);
    x += Text(Grid() ? UiSize::kSmall : UiSize::kSmallBold, "Danh sách", x, baseline, Grid() ? kInk2 : kBlack);
    view_switch_ = {kPad - 8, footer, x - kPad + 16, 60};
    TabBar(Tab::kLibrary);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

bool LibraryView::TouchControls(int x, int y) {
    if (clear_query_.Hit(x, y, 6)) {
        SetQuery("");
        Show();
        return true;
    }
    for (const auto& [r, f] : chips_) {
        if (r.Hit(x, y, 6)) {
            if (filter_ != f) {
                filter_ = f;
                page_ = 0;
                Show();
            }
            return true;
        }
    }
    if (view_switch_.Hit(x, y, 6)) {
        // The first book shown stays on screen.
        const int first = page_ * PerPage();
        Settings::Get().Cycle(Setting::kLibraryView);
        page_ = first / PerPage();
        Show();
        return true;
    }
    return false;
}

const std::string* LibraryView::Hit(int x, int y) const {
    for (const auto& [r, e] : cells_) {
        if (r.Hit(x, y)) return &e->path;
    }
    return nullptr;
}

void LibraryView::ShowHold(const std::string& path, bool sync) {
    const Entry* e = Find(path);
    if (e == nullptr) return;
    held_ = path;
    delete_armed_ = false;
    std::vector<Sheet::Row> rows;
    hold_actions_.clear();
    auto add = [&](HoldAction a, Icon icon, const std::string& label, bool bold = false) {
        rows.push_back({label, "", true, icon, bold});
        hold_actions_.push_back(a);
    };
    add(HoldAction::kRead, Icon::kRead, e->progress > 0 && e->progress < kFinished ? "Đọc tiếp" : "Đọc");
    if (!e->path.empty()) {
        add(HoldAction::kToggleRead, Icon::kCheck, e->progress >= kFinished ? "Đánh dấu chưa đọc" : "Đánh dấu đã đọc");
        if (sync && IsEpubPath(e->path)) add(HoldAction::kSync, Icon::kSync, "Đồng bộ vị trí (KOReader)");
        add(HoldAction::kConvertAgain, Icon::kRefresh, "Chuyển lại sách (xoá bộ nhớ đệm)");
        add(HoldAction::kDelete, Icon::kTrash, "Xoá sách khỏi thẻ nhớ…", true);
    }
    std::string meta =
        e->path.empty() ? "Có sẵn trong máy" : (IsEpubPath(e->path) ? "EPUB · " : "TXT · ") + HumanSize(e->bytes);
    meta += " · " + ProgressText(e->progress);
    sheet_.Draw(e->title, meta, rows, -1, false);
    metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, sheet_.Top(), kW, kH - sheet_.Top());
}

LibraryView::HoldAction LibraryView::HitHold(int x, int y) {
    if (sheet_.Outside(x, y)) return HoldAction::kClose;
    const int i = sheet_.Hit(x, y);
    if (i < 0 || i >= static_cast<int>(hold_actions_.size())) return HoldAction::kNone;
    const HoldAction a = hold_actions_[i];
    if (a == HoldAction::kDelete && !delete_armed_) {
        // Deleting asks twice: the row says so first.
        delete_armed_ = true;
        const Rect r = sheet_.RowRect(i);
        Fill(r, kBlack);
        DrawIcon(Icon::kTrash, r.x + 8, r.CenterY() - 18, 36, kWhite, kBlack);
        TextMiddle(UiSize::kBodyBold, "Chạm lần nữa để xoá hẳn", {r.x + 68, r.y, r.w - 76, r.h}, false, kWhite, kBlack);
        metalio_panel_refresh_area(METALIO_REFRESH_FULL, r.x, r.y, r.w, r.h);
        return HoldAction::kNone;
    }
    return a;
}

void LibraryView::Remove(const std::string& path) {
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.path == path; }),
                   entries_.end());
    if (last_path_ == path) last_path_.clear();
}
