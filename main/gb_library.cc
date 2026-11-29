#include "gb_library.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>

#include "safe_file.h"

using namespace ui;

namespace {

bool EndsWithNoCase(const std::string& s, const char* ext) {
    const size_t n = strlen(ext);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i) {
        if (tolower(static_cast<unsigned char>(s[s.size() - n + i])) != ext[i]) return false;
    }
    return true;
}

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string Title(const std::string& file) {
    const size_t dot = file.find_last_of('.');
    return dot == std::string::npos ? file : file.substr(0, dot);
}

std::string SizeText(long bytes) {
    char buf[32];
    if (bytes >= 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
    else snprintf(buf, sizeof(buf), "%ld KB", (bytes + 1023) / 1024);
    std::string s = buf;
    std::replace(s.begin(), s.end(), '.', ','); // Vietnamese decimal comma
    return s;
}

void Star(const Rect& r, bool filled) {
    const int size = std::min(r.w, r.h) - 12;
    Shape s(r.CenterX() - size / 2.0f, r.CenterY() - size / 2.0f, size, 24, 2.2f);
    if (filled) {
        s.FillPoly({12, 2, 14.47f, 8.6f, 21.51f, 8.91f, 15.99f, 13.3f, 17.88f, 20.09f, 12, 16.2f, 6.12f, 20.09f,
                    8.01f, 13.3f, 2.49f, 8.91f, 9.53f, 8.6f});
    } else {
        s.Poly({12, 2, 14.47f, 8.6f, 21.51f, 8.91f, 15.99f, 13.3f, 17.88f, 20.09f, 12, 16.2f, 6.12f, 20.09f, 8.01f,
                13.3f, 2.49f, 8.91f, 9.53f, 8.6f},
               true);
    }
    s.Draw(filled ? kBlack : kInk3);
}

constexpr int kRowH = 104;
constexpr int kSectionH = 64;

} // namespace

// ---- Store -------------------------------------------------------------------

void GbLibraryStore::Load() {
    recent_.clear();
    favourites_.clear();
    FILE* f = OpenSafely(path_, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        std::string s = line;
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        if (s.size() < 3 || s[1] != ' ') continue;
        const std::string name = s.substr(2);
        if (s[0] == 'R' && recent_.size() < kMaxRecent) recent_.push_back(name);
        else if (s[0] == 'F') favourites_.push_back(name);
    }
    fclose(f);
}

bool GbLibraryStore::Save() const {
    FILE* f = CreateSafely(path_, "w");
    if (!f) return false;
    bool ok = true;
    for (const auto& n : recent_) ok = ok && fprintf(f, "R %s\n", n.c_str()) > 0;
    for (const auto& n : favourites_) ok = ok && fprintf(f, "F %s\n", n.c_str()) > 0;
    return CommitFile(f, path_, ok);
}

void GbLibraryStore::Played(const std::string& name) {
    recent_.erase(std::remove(recent_.begin(), recent_.end(), name), recent_.end());
    recent_.insert(recent_.begin(), name);
    if (recent_.size() > kMaxRecent) recent_.resize(kMaxRecent);
}

void GbLibraryStore::SetFavourite(const std::string& name, bool on) {
    favourites_.erase(std::remove(favourites_.begin(), favourites_.end(), name), favourites_.end());
    if (on) favourites_.push_back(name);
}

bool GbLibraryStore::Favourite(const std::string& name) const {
    return std::find(favourites_.begin(), favourites_.end(), name) != favourites_.end();
}

// ---- Files -------------------------------------------------------------------

std::string GbBasePath(const std::string& rom_path) {
    const size_t slash = rom_path.find_last_of('/');
    const size_t dot = rom_path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return rom_path;
    return rom_path.substr(0, dot);
}

std::vector<GbGameFile> ScanGames(const std::string& dir, const GbLibraryStore& store) {
    std::vector<GbGameFile> games;
    DIR* d = opendir(dir.c_str());
    if (!d) return games;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        const bool gbc = EndsWithNoCase(name, ".gbc");
        if (!gbc && !EndsWithNoCase(name, ".gb")) continue;
        GbGameFile g;
        g.name = name;
        g.color = gbc;
        g.favourite = store.Favourite(name);
        struct stat st = {};
        const std::string path = dir + "/" + name;
        if (stat(path.c_str(), &st) == 0) g.size = static_cast<long>(st.st_size);
        if (S_ISDIR(st.st_mode)) continue;
        const std::string sav = GbBasePath(path) + ".sav";
        g.has_save = stat(sav.c_str(), &st) == 0;
        games.push_back(std::move(g));
    }
    closedir(d);
    std::sort(games.begin(), games.end(), [](const GbGameFile& a, const GbGameFile& b) {
        if (a.favourite != b.favourite) return a.favourite;
        return Lower(a.name) < Lower(b.name);
    });
    return games;
}

// ---- Screen ------------------------------------------------------------------

void GbLibraryView::Page(int delta, int count) {
    (void)count;
    page_ = std::clamp(page_ + delta, 0, std::max(0, pages_ - 1));
}

void GbLibraryView::Show(const std::vector<GbGameFile>& games, const GbLibraryStore& store,
                         const std::string& gamepad_note, const std::string& message) {
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    char count[32];
    snprintf(count, sizeof(count), "%d trò chơi", static_cast<int>(games.size()));
    int y = Header("Game Boy", true, count);
    gamepad_row_ = ValueRow(y, 96, "Tay cầm Bluetooth", gamepad_note, "", true);
    y += 96;
    if (!message.empty()) {
        const auto lines = Wrap(UiSize::kSmall, message, kW - 2 * kPad - 32, 3);
        const Rect box{kPad, y + 12, kW - 2 * kPad, 24 + 36 * static_cast<int>(lines.size())};
        RoundFrame(box, 12, 2, kBlack);
        int by = box.y + 40;
        for (const auto& l : lines) {
            Text(UiSize::kSmall, l, box.x + 16, by);
            by += 36;
        }
        y = box.Bottom() + 4;
    }
    rows_.clear();
    if (games.empty()) {
        const int top = y + 80;
        TextCenter(UiSize::kLargeBold, "Chưa có trò chơi", kW / 2, top);
        const auto lines = Wrap(UiSize::kBody,
                                "Chép tệp .gb hoặc .gbc của bạn vào thư mục \"games\" trên thẻ nhớ "
                                "(qua USB hoặc Wi-Fi ở tab Thêm). Bản lưu .sav cùng tên được dùng luôn.",
                                kW - 2 * kPad, 6);
        int ly = top + 60;
        for (const auto& l : lines) {
            TextCenter(UiSize::kBody, l, kW / 2, ly, kInk2);
            ly += LineHeight(UiSize::kBody);
        }
        metalio_panel_refresh(METALIO_REFRESH_FULL);
        pages_ = 1;
        page_ = 0;
        return;
    }
    // A flat list (section labels and rows) cut into pages.
    struct Entry {
        int index; // -1: a section label
        const char* label;
    };
    std::vector<Entry> entries;
    std::vector<int> recent;
    for (const auto& name : store.Recent()) {
        for (size_t i = 0; i < games.size(); ++i) {
            if (games[i].name == name) recent.push_back(static_cast<int>(i));
        }
    }
    if (!recent.empty()) {
        entries.push_back({-1, "CHƠI GẦN ĐÂY"});
        for (int i : recent) entries.push_back({i, nullptr});
    }
    entries.push_back({-1, "TẤT CẢ (YÊU THÍCH LÊN ĐẦU)"});
    for (size_t i = 0; i < games.size(); ++i) entries.push_back({static_cast<int>(i), nullptr});

    const int list_top = y + 4;
    const int list_bottom = kH - 110; // the page footer
    std::vector<size_t> page_start{0};
    for (size_t e = 0, used = 0; e < entries.size(); ++e) {
        const int h = entries[e].index < 0 ? kSectionH : kRowH;
        if (list_top + static_cast<int>(used) + h > list_bottom && used > 0) {
            page_start.push_back(e);
            used = 0;
        }
        used += h;
    }
    pages_ = static_cast<int>(page_start.size());
    page_ = std::clamp(page_, 0, pages_ - 1);
    const size_t from = page_start[page_];
    const size_t to = page_ + 1 < pages_ ? page_start[page_ + 1] : entries.size();
    y = list_top;
    for (size_t e = from; e < to; ++e) {
        if (entries[e].index < 0) {
            Section(entries[e].label, y + 12);
            y += kSectionH;
            continue;
        }
        const GbGameFile& g = games[entries[e].index];
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        const Rect star{box.Right() - 84, box.y + 10, 84, kRowH - 20};
        std::string note = g.color ? "Game Boy Color" : "Game Boy";
        note += " · " + SizeText(g.size);
        if (g.has_save) note += " · có bản lưu";
        Text(UiSize::kLargeBold, Title(g.name), box.x, box.y + 50, kBlack, kWhite, star.x - box.x - 8);
        Text(UiSize::kSmall, note, box.x, box.y + 86, kInk2, kWhite, star.x - box.x - 8);
        Star(star, g.favourite);
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, star, entries[e].index});
        y += kRowH;
    }
    if (pages_ > 1) PageFooter(page_, pages_, false, "Vuốt ngang hoặc phím âm lượng: trang khác");
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

GbLibraryView::Hit GbLibraryView::At(int x, int y, int* index) const {
    if (BackButton().Hit(x, y, 16)) return Hit::kBack;
    if (gamepad_row_.Hit(x, y)) return Hit::kGamepad;
    for (const Row& r : rows_) {
        if (r.star.Hit(x, y, 8)) {
            *index = r.index;
            return Hit::kStar;
        }
        if (r.box.Hit(x, y)) {
            *index = r.index;
            return Hit::kGame;
        }
    }
    return Hit::kNone;
}
