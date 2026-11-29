#include "files_view.h"

#include <algorithm>
#include <cstdio>

#include "settings.h"
#include "sleep_image.h"

using namespace ui;

namespace {

constexpr int kRowH = 88;
constexpr int kTop = kStatusH + kHeaderH + 56; // under the path line
constexpr int kBottom = kH - 70;

bool IsBook(const std::string& name) {
    const std::string e = fileops::Extension(name);
    return e == ".epub" || e == ".txt";
}

bool IsFirmware(const std::string& name) { return fileops::Extension(name) == ".bin"; }

// Sheet actions (sheet_actions_).
enum SheetAction { kOpen = 0, kRenameIt = 1, kDeleteIt = 2, kSleepFolder = 3, kSleepPicture = 4 };

} // namespace

std::string FilesView::ChildPath(const std::string& name) const {
    return (dir_ == "/" ? "" : dir_) + "/" + name;
}

bool FilesView::IsSleepDir(const std::string& card_path) const {
    return Settings::Get().SleepDir() == card_path;
}

bool FilesView::IsSleepPicture(const std::string& name) const {
    const Settings& cfg = Settings::Get();
    return cfg.OffScreenMode() == OffScreen::kImage && cfg.SleepDir() == dir_ && cfg.SleepImage() == name;
}

std::string FilesView::Dir() const {
    std::string abs;
    fileops::ToAbsolute(dir_, &abs);
    return abs;
}

void FilesView::Open(const std::string& card_dir) {
    dir_ = card_dir;
    page_ = 0;
    message_.clear();
    sheet_open_ = false;
    Show();
}

bool FilesView::IsProtected(const std::string& abs) const {
    return !protected_.empty() && (abs == protected_ || protected_.compare(0, abs.size() + 1, abs + "/") == 0);
}

void FilesView::Show() {
    sheet_open_ = false;
    entries_ = fileops::List(Dir());
    metalio_panel_clear();
    StatusBar();
    Header("Quản lý tệp", true);
    const std::string where = dir_ == "/" ? "Thẻ nhớ" : "Thẻ nhớ" + dir_;
    Text(UiSize::kSmall, message_.empty() ? where : message_, kPad, kStatusH + kHeaderH + 36, message_.empty() ? kInk2 : kBlack,
         kWhite, kW - 2 * kPad);
    const int per_page = (kBottom - kTop) / kRowH;
    pages_ = std::max(1, (static_cast<int>(entries_.size()) + per_page - 1) / per_page);
    page_ = std::min(page_, pages_ - 1);
    rows_.clear();
    int y = kTop;
    for (int i = page_ * per_page; i < static_cast<int>(entries_.size()) && i < (page_ + 1) * per_page; ++i) {
        const fileops::Entry& e = entries_[i];
        const Rect r{kPad, y, kW - 2 * kPad, kRowH};
        DrawIcon(e.dir ? Icon::kFolder : (IsBook(e.name) ? Icon::kRead : (IsFirmware(e.name) ? Icon::kChip : Icon::kFile)), r.x,
                 r.CenterY() - 18, 36);
        const int x = r.x + 56;
        Text(e.dir ? UiSize::kBodyBold : UiSize::kBody, e.name, x, r.CenterY() - 2, kBlack, kWhite, r.Right() - x - 40);
        std::string caption = e.dir ? "thư mục" : fileops::HumanSize(e.size);
        if (e.dir && IsSleepDir(ChildPath(e.name))) caption += " · ảnh khi tắt máy";
        if (!e.dir && IsSleepPicture(e.name)) caption += " · đang là ảnh khi tắt máy";
        Text(UiSize::kCaption, caption, x, r.CenterY() + 30, kInk2);
        if (e.dir) DrawIcon(Icon::kNext, r.Right() - 28, r.CenterY() - 14, 28, kInk2);
        HLine(r.x, r.Bottom() - 1, r.w, 1, kRule);
        rows_.push_back({r, i});
        y += kRowH;
    }
    if (entries_.empty()) Text(UiSize::kBody, "Thư mục trống.", kPad, kTop + 60, kInk2);
    // Footer: a new folder; the page.
    HLine(kPad, kBottom, kW - 2 * kPad, 1, kRule);
    new_folder_ = {kPad, kBottom, 300, 70};
    Text(UiSize::kSmall, "+ Thư mục mới", kPad, kBottom + 44);
    if (pages_ > 1) {
        PageDots(kW / 2 + 60, kBottom + 36, std::min(pages_, 7), std::min(page_, 6));
        char p[24];
        snprintf(p, sizeof(p), "%d/%d", page_ + 1, pages_);
        TextRight(UiSize::kCaption, p, kW - kPad, kBottom + 44, kInk2);
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

bool FilesView::Up() {
    if (sheet_open_) {
        Show();
        return true;
    }
    if (dir_ == "/") return false;
    const size_t slash = dir_.find_last_of('/');
    dir_ = slash == 0 ? "/" : dir_.substr(0, slash);
    page_ = 0;
    message_.clear();
    Show();
    return true;
}

void FilesView::ShowSheet(int index) {
    const fileops::Entry& e = entries_[index];
    sheet_index_ = index;
    sheet_open_ = true;
    delete_armed_ = false;
    sheet_actions_.clear();
    std::vector<Sheet::Row> rows;
    if (e.dir) {
        rows.push_back({"Mở thư mục", "", true, Icon::kFolder});
        sheet_actions_.push_back(kOpen);
        // No note: it shares the row's line and would cut the label (the message after says what it did).
        rows.push_back({"Đặt làm thư mục ảnh khi tắt máy", "", true, Icon::kMoon});
        sheet_actions_.push_back(kSleepFolder);
    } else if (IsBook(e.name) || IsFirmware(e.name)) {
        rows.push_back({IsBook(e.name) ? "Đọc" : "Cài bản cập nhật này", "", true, IsBook(e.name) ? Icon::kRead : Icon::kChip});
        sheet_actions_.push_back(kOpen);
    } else if (sleep_image::IsPictureName(e.name)) {
        rows.push_back({"Đặt làm ảnh khi tắt máy", "", true, Icon::kMoon});
        sheet_actions_.push_back(kSleepPicture);
    }
    rows.push_back({"Đổi tên", "", true, Icon::kRefresh});
    sheet_actions_.push_back(kRenameIt);
    rows.push_back({e.dir ? "Xoá thư mục và mọi thứ trong đó…" : "Xoá tệp…", "", true, Icon::kTrash, true});
    sheet_actions_.push_back(kDeleteIt);
    sheet_.Draw(e.name, e.dir ? "Thư mục" : fileops::HumanSize(e.size), rows, -1, false);
    metalio_panel_refresh_area(METALIO_REFRESH_FULL, 0, sheet_.Top(), kW, kH - sheet_.Top());
}

FilesView::Event FilesView::Touch(int x, int y, Gesture g) {
    if (sheet_open_) {
        if (g == Gesture::kSwipeDown || (g == Gesture::kTap && sheet_.Outside(x, y))) {
            Show();
            return Event::kNone;
        }
        if (g != Gesture::kTap) return Event::kNone;
        const int i = sheet_.Hit(x, y);
        if (i < 0 || i >= static_cast<int>(sheet_actions_.size())) return Event::kNone;
        const fileops::Entry e = entries_[sheet_index_];
        const std::string abs = Dir() + "/" + e.name;
        switch (sheet_actions_[i]) {
        case kSleepFolder: {
            Settings& cfg = Settings::Get();
            cfg.SetSleepDir(ChildPath(e.name));
            cfg.SetSleepImage("");
            cfg.Set(Setting::kOffScreen, static_cast<int>(OffScreen::kRandom));
            const int n = static_cast<int>(sleep_image::List().size());
            message_ = n > 0 ? "Khi tắt máy: ảnh ngẫu nhiên trong " + e.name + " (" + std::to_string(n) + " ảnh)."
                             : "Đã chọn " + e.name + ", nhưng thư mục chưa có ảnh .jpg/.png/.bmp.";
            Show();
            return Event::kNone;
        }
        case kSleepPicture: {
            Settings& cfg = Settings::Get();
            cfg.SetSleepDir(dir_);
            cfg.SetSleepImage(e.name);
            cfg.Set(Setting::kOffScreen, static_cast<int>(OffScreen::kImage));
            message_ = "Khi tắt máy sẽ hiện " + e.name + ".";
            Show();
            return Event::kNone;
        }
        case kOpen:
            sheet_open_ = false;
            if (e.dir) {
                dir_ = (dir_ == "/" ? "" : dir_) + "/" + e.name;
                page_ = 0;
                message_.clear();
                Show();
                return Event::kNone;
            }
            target_ = abs;
            return IsBook(e.name) ? Event::kOpenBook : Event::kInstall;
        case kRenameIt:
            if (IsProtected(abs)) {
                message_ = "Sách đang mở: đóng sách rồi đổi tên.";
                Show();
                return Event::kNone;
            }
            sheet_open_ = false;
            target_ = abs;
            return Event::kRename;
        case kDeleteIt: {
            if (IsProtected(abs)) {
                message_ = "Sách đang mở: đóng sách rồi xoá.";
                Show();
                return Event::kNone;
            }
            if (!delete_armed_) { // asked twice
                delete_armed_ = true;
                const Rect r = sheet_.RowRect(i);
                Fill(r, kBlack);
                DrawIcon(Icon::kTrash, r.x + 8, r.CenterY() - 18, 36, kWhite, kBlack);
                TextMiddle(UiSize::kBodyBold, "Chạm lần nữa để xoá hẳn", {r.x + 68, r.y, r.w - 76, r.h}, false, kWhite, kBlack);
                metalio_panel_refresh_area(METALIO_REFRESH_FULL, r.x, r.y, r.w, r.h);
                return Event::kNone;
            }
            message_ = fileops::Remove(abs) ? "Đã xoá " + e.name + "." : "Không xoá được " + e.name + ".";
            Show();
            return Event::kNone;
        }
        }
        return Event::kNone;
    }
    if (g == Gesture::kEdgeBack || (g == Gesture::kTap && BackButton().Hit(x, y, 16))) {
        return Up() ? Event::kNone : Event::kExit;
    }
    if (g == Gesture::kSwipeLeft || g == Gesture::kSwipeRight) {
        const int next = std::clamp(page_ + (g == Gesture::kSwipeLeft ? 1 : -1), 0, pages_ - 1);
        if (next != page_) {
            page_ = next;
            Show();
        }
        return Event::kNone;
    }
    if (g == Gesture::kTap && new_folder_.Hit(x, y, 6)) return Event::kNewFolder;
    for (const auto& [r, i] : rows_) {
        if (!r.Hit(x, y)) continue;
        const fileops::Entry& e = entries_[i];
        if (g == Gesture::kLongPress) {
            ShowSheet(i);
            return Event::kNone;
        }
        if (g != Gesture::kTap) return Event::kNone;
        if (e.dir) {
            dir_ = (dir_ == "/" ? "" : dir_) + "/" + e.name;
            page_ = 0;
            message_.clear();
            Show();
            return Event::kNone;
        }
        target_ = Dir() + "/" + e.name;
        if (IsBook(e.name)) return Event::kOpenBook;
        if (IsFirmware(e.name)) return Event::kInstall;
        ShowSheet(i); // other files: what can be done with them
        return Event::kNone;
    }
    return Event::kNone;
}

void FilesView::Rename(const std::string& new_name) {
    const std::string name = target_.substr(target_.find_last_of('/') + 1);
    message_ = fileops::Rename(target_, new_name) ? "Đã đổi tên thành " + fileops::SafeName(new_name) + "."
                                                   : "Không đổi tên được " + name + " (tên đã có?).";
    Show();
}

void FilesView::MakeFolder(const std::string& name) {
    message_ = fileops::MakeDir(Dir(), name) ? "Đã tạo thư mục " + fileops::SafeName(name) + "."
                                             : "Không tạo được thư mục (tên đã có?).";
    Show();
}
