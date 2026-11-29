#pragma once

// The Game Boy library (Thêm › Game Boy): the owner's ROMs in /sd/games
// (*.gb, *.gbc; never bundled), the recently played and the favourites.
// Recent and favourites are kept in /sd/.inkdesk/games.txt (safe_file.h),
// one "R <file>" or "F <file>" a line.

#include <string>
#include <vector>

#include "ui.h"

constexpr const char* kGamesDir = METALIO_SD_MOUNT "/games";

struct GbGameFile {
    std::string name; // file name in kGamesDir
    bool color = false; // .gbc
    bool favourite = false;
    bool has_save = false; // a .sav next to it
    long size = 0;
};

/** Recent / favourite file names, persisted. */
class GbLibraryStore {
public:
    explicit GbLibraryStore(std::string path) : path_(std::move(path)) {}
    void Load();
    bool Save() const;
    void Played(const std::string& name); // to the front of the recent list
    void SetFavourite(const std::string& name, bool on);
    bool Favourite(const std::string& name) const;
    const std::vector<std::string>& Recent() const { return recent_; }

    static constexpr size_t kMaxRecent = 3;

private:
    std::string path_;
    std::vector<std::string> recent_, favourites_;
};

/** "<dir>/<name>" without the extension: where the .sav and .state go. */
std::string GbBasePath(const std::string& rom_path);

/** The games in `dir`, favourites first, then by name. */
std::vector<GbGameFile> ScanGames(const std::string& dir, const GbLibraryStore& store);

/** The library screen: draws and hit-tests; the loop is GbApp's. */
class GbLibraryView {
public:
    enum class Hit { kNone, kBack, kGamepad, kGame, kStar, kPrev, kNext };
    void Show(const std::vector<GbGameFile>& games, const GbLibraryStore& store, const std::string& gamepad_note,
              const std::string& message);
    /** What is under a touch; *index the game (into the list given to Show). */
    Hit At(int x, int y, int* index) const;
    void Page(int delta, int count);

private:
    struct Row {
        ui::Rect box, star;
        int index;
    };
    std::vector<Row> rows_;
    ui::Rect gamepad_row_;
    int page_ = 0, pages_ = 1;
};
