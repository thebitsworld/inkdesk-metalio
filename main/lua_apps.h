#pragma once

// Lua apps on the SD card (Thêm › Ứng dụng): where they are, what their
// manifest says, and the choices kept for each.
//
//   /sd/.inkdesk/apps/<id>/        manifest.json, main.lua, icon.raw, guide(.vi).md, ...
//   /sd/.crosspoint/apps/<id>/     the same, from a card shared with an Xteink reader (read only)
//   /sd/.inkdesk/apps-data/<id>/   what the app saves (smudge.save, its own files)
//   /sd/.inkdesk/cache/apps/<id>/  compiled scripts (bytecode)
//   /sd/.inkdesk/apps.cfg          per app: the display (scale / center / native)

#include <cstdint>
#include <string>
#include <vector>

#include "lua_canvas.h"

#ifndef METALIO_SD_MOUNT
#define METALIO_SD_MOUNT "/sd"
#endif

namespace lua_apps {

/** inkdesk's own app folders (created when missing). */
std::string InstallDir();  // /sd/.inkdesk/apps
std::string DataRoot();    // /sd/.inkdesk/apps-data
std::string CacheRoot();   // /sd/.inkdesk/cache/apps
std::string ConfigFile();  // /sd/.inkdesk/apps.cfg
std::string MemoryLog();   // /sd/.inkdesk/apps-memory.txt

struct App {
    std::string id;          // the folder's name
    std::string name;        // manifest "name" (else the id)
    std::string version, author, description;
    std::string entry = "main.lua";
    std::string dir;         // its folder on the card
    std::string data_dir;    // DataRoot()/id
    std::string cache_dir;   // CacheRoot()/id
    bool shared = false;     // from /.crosspoint/apps (a card shared with an Xteink)
    bool link = false;       // manifest "link": true, it can be played on two readers
    bool prevent_sleep = false; // manifest "prevent_sleep"
    LuaCanvas::Fit fit = LuaCanvas::Fit::kScale; // manifest "display", or the user's choice
    LuaCanvas::Fit manifest_fit = LuaCanvas::Fit::kScale;
    bool has_icon = false;
    uint8_t icon[128] = {}; // 32 x 32, 1 bit, 0 = drawn (CrossSmudge's icon.raw)
    std::string guide;      // path of guide.vi.md or guide.md, "" if none
};

/** All apps found, inkdesk's folder first (an id found twice: the first), by name. */
std::vector<App> Scan();
/** Remember the display chosen for an app. */
bool SaveFit(const std::string& id, LuaCanvas::Fit fit);

/** The guide's pages: its title (the first "# ") and its text as blocks (headings marked). */
struct Guide {
    std::string title;
    struct Block {
        int kind; // 0 paragraph, 1 heading, 2 bullet, 3 numbered
        std::string text;
        std::string mark; // "1." for a numbered item
    };
    std::vector<Block> blocks;
};
Guide ReadGuide(const std::string& path, size_t max_bytes = 32 * 1024);

/** A path inside `root` (true, `out` set), or not (".." anywhere, another folder). Relative paths are taken from `root`. */
bool Inside(const std::string& root, const std::string& path, std::string* out);

// Small file helpers (stdio; the card is FAT on the device).
bool ReadFile(const std::string& path, std::string* out, size_t max_bytes = 1 << 20);
bool WriteFile(const std::string& path, const std::string& data, bool append = false);
bool MakeDirs(const std::string& path);
bool IsDir(const std::string& path);
bool Exists(const std::string& path);

} // namespace lua_apps
