#include "lua_apps.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "ArduinoJson.h" // json_lite::Parse (components/desk)

namespace lua_apps {

namespace {

const std::string kSd = METALIO_SD_MOUNT;

const json_lite::Node* Field(const json_lite::Node& obj, const char* key) {
    if (obj.type != json_lite::Node::Type::kObject) return nullptr;
    for (size_t i = 0; i < obj.keys.size(); ++i) {
        if (obj.keys[i] == key) return &obj.items[i];
    }
    return nullptr;
}

std::string Str(const json_lite::Node& obj, const char* key, const std::string& def = {}) {
    const json_lite::Node* n = Field(obj, key);
    return n && n->type == json_lite::Node::Type::kString ? n->text : def;
}

bool Bool(const json_lite::Node& obj, const char* key) {
    const json_lite::Node* n = Field(obj, key);
    return n && n->type == json_lite::Node::Type::kBool && n->boolean;
}

// apps.cfg: one "id display" a line.
std::vector<std::pair<std::string, std::string>> LoadConfig() {
    std::vector<std::pair<std::string, std::string>> out;
    std::string text;
    if (!ReadFile(ConfigFile(), &text, 64 * 1024)) return out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        const std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        const size_t sp = line.find(' ');
        if (sp == std::string::npos || line.empty() || line[0] == '#') continue;
        std::string v = line.substr(sp + 1);
        while (!v.empty() && (v.back() == '\r' || v.back() == ' ')) v.pop_back();
        out.emplace_back(line.substr(0, sp), v);
    }
    return out;
}

bool SafeId(const std::string& id) {
    if (id.empty() || id.size() > 64 || id[0] == '.') return false;
    for (char c : id) {
        if (c == '/' || c == '\\' || c == ' ') return false;
    }
    return true;
}

void ScanDir(const std::string& base, bool shared, const std::vector<std::pair<std::string, std::string>>& cfg,
             std::vector<App>* apps) {
    DIR* d = opendir(base.c_str());
    if (!d) return;
    std::vector<std::string> names;
    while (dirent* e = readdir(d)) names.emplace_back(e->d_name);
    closedir(d);
    for (const std::string& name : names) {
        if (!SafeId(name)) continue;
        const std::string dir = base + "/" + name;
        if (!IsDir(dir)) continue;
        if (std::any_of(apps->begin(), apps->end(), [&](const App& a) { return a.id == name; })) continue;
        App a;
        a.id = name;
        a.name = name;
        a.dir = dir;
        a.shared = shared;
        a.data_dir = DataRoot() + "/" + name;
        a.cache_dir = CacheRoot() + "/" + name;
        std::string json;
        if (ReadFile(dir + "/manifest.json", &json, 32 * 1024)) {
            json_lite::Node root;
            if (json_lite::Parse(json.data(), json.size(), &root)) {
                a.name = Str(root, "name", name);
                a.version = Str(root, "version");
                a.author = Str(root, "author");
                a.description = Str(root, "description");
                const std::string entry = Str(root, "entry", "main.lua");
                std::string inside;
                if (Inside(dir, entry, &inside)) a.entry = entry;
                a.link = Bool(root, "link");
                a.prevent_sleep = Bool(root, "prevent_sleep");
                a.manifest_fit = LuaCanvas::FitFromName(Str(root, "display", "scale"));
                // The Vietnamese name and description, when the manifest has them.
                if (!Str(root, "name_vi").empty()) a.name = Str(root, "name_vi");
                if (!Str(root, "description_vi").empty()) a.description = Str(root, "description_vi");
            }
        }
        if (!Exists(dir + "/" + a.entry)) continue; // not an app
        a.fit = a.manifest_fit;
        for (const auto& [id, v] : cfg) {
            if (id == a.id) a.fit = LuaCanvas::FitFromName(v);
        }
        std::string icon;
        if (ReadFile(dir + "/icon.raw", &icon, 256) && icon.size() == sizeof(a.icon)) {
            std::memcpy(a.icon, icon.data(), sizeof(a.icon));
            a.has_icon = true;
        }
        if (Exists(dir + "/guide.vi.md")) a.guide = dir + "/guide.vi.md";
        else if (Exists(dir + "/guide.md")) a.guide = dir + "/guide.md";
        apps->push_back(std::move(a));
    }
}

// Lower case for sorting names (ASCII; Vietnamese letters keep their bytes).
std::string Key(const std::string& s) {
    std::string k = s;
    for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return k;
}

} // namespace

std::string InstallDir() { return kSd + "/.inkdesk/apps"; }
std::string DataRoot() { return kSd + "/.inkdesk/apps-data"; }
std::string CacheRoot() { return kSd + "/.inkdesk/cache/apps"; }
std::string ConfigFile() { return kSd + "/.inkdesk/apps.cfg"; }
std::string MemoryLog() { return kSd + "/.inkdesk/apps-memory.txt"; }

std::vector<App> Scan() {
    MakeDirs(InstallDir());
    const auto cfg = LoadConfig();
    std::vector<App> apps;
    ScanDir(InstallDir(), false, cfg, &apps);
    ScanDir(kSd + "/.crosspoint/apps", true, cfg, &apps);
    std::sort(apps.begin(), apps.end(), [](const App& a, const App& b) { return Key(a.name) < Key(b.name); });
    return apps;
}

bool SaveFit(const std::string& id, LuaCanvas::Fit fit) {
    auto cfg = LoadConfig();
    bool found = false;
    for (auto& [k, v] : cfg) {
        if (k == id) {
            v = LuaCanvas::FitName(fit);
            found = true;
        }
    }
    if (!found) cfg.emplace_back(id, LuaCanvas::FitName(fit));
    std::string text = "# inkdesk: how each Lua app is shown (scale, center, native)\n";
    for (const auto& [k, v] : cfg) text += k + " " + v + "\n";
    return WriteFile(ConfigFile(), text);
}

Guide ReadGuide(const std::string& path, size_t max_bytes) {
    Guide g;
    std::string text;
    if (path.empty() || !ReadFile(path, &text, max_bytes)) return g;
    std::string para;
    auto flush = [&]() {
        if (!para.empty()) g.blocks.push_back({0, para, ""});
        para.clear();
    };
    // Inline marks are dropped (**, *, `), as the readers' guide viewer does.
    auto plain = [](std::string s) {
        std::string out;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '*' || s[i] == '`') continue;
            out += s[i];
        }
        while (!out.empty() && (out.back() == ' ' || out.back() == '\r')) out.pop_back();
        size_t lead = 0;
        while (lead < out.size() && out[lead] == ' ') ++lead;
        return out.substr(lead);
    };
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t indent = line.find_first_not_of(' ');
        if (indent == std::string::npos) {
            flush();
            if (nl >= text.size()) break;
            continue;
        }
        const std::string body = line.substr(indent);
        if (body.rfind("# ", 0) == 0 && g.title.empty() && g.blocks.empty() && para.empty()) {
            g.title = plain(body.substr(2));
        } else if (body[0] == '#') {
            flush();
            g.blocks.push_back({1, plain(body.substr(body.find_first_not_of('#'))), ""});
        } else if (body.rfind("- ", 0) == 0 || body.rfind("* ", 0) == 0) {
            flush();
            g.blocks.push_back({2, plain(body.substr(2)), "•"});
        } else if (std::isdigit(static_cast<unsigned char>(body[0])) && body.find(". ") != std::string::npos &&
                   body.find(". ") <= 3) {
            flush();
            const size_t dot = body.find(". ");
            g.blocks.push_back({3, plain(body.substr(dot + 2)), body.substr(0, dot + 1)});
        } else if (indent >= 2 && para.empty() && !g.blocks.empty() && g.blocks.back().kind >= 2) {
            g.blocks.back().text += " " + plain(body); // an indented line continues an item
        } else {
            para += (para.empty() ? "" : " ") + plain(body);
        }
        if (nl >= text.size()) break;
    }
    flush();
    return g;
}

bool Inside(const std::string& root, const std::string& path, std::string* out) {
    if (path.empty() || path.find("..") != std::string::npos || path.find('\\') != std::string::npos) return false;
    if (path[0] != '/') {
        *out = root + "/" + path;
        while (!out->empty() && out->back() == '/') out->pop_back();
        return true;
    }
    if (path.size() > root.size() && path.compare(0, root.size(), root) == 0 && path[root.size()] == '/') {
        *out = path;
        return true;
    }
    if (path == root) {
        *out = root;
        return true;
    }
    return false;
}

bool ReadFile(const std::string& path, std::string* out, size_t max_bytes) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char buf[1024];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        const size_t room = max_bytes - out->size();
        out->append(buf, std::min(n, room));
        if (out->size() >= max_bytes) break;
    }
    std::fclose(f);
    return true;
}

bool WriteFile(const std::string& path, const std::string& data, bool append) {
    const size_t slash = path.rfind('/');
    if (slash != std::string::npos && slash > 0) MakeDirs(path.substr(0, slash));
    FILE* f = std::fopen(path.c_str(), append ? "ab" : "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    return std::fclose(f) == 0 && ok;
}

bool MakeDirs(const std::string& path) {
    if (path.empty()) return false;
    if (IsDir(path)) return true;
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i == path.size() || path[i] == '/') {
            const std::string part = path.substr(0, i);
            if (!IsDir(part) && mkdir(part.c_str(), 0775) != 0 && errno != EEXIST) {
                // The mount point itself ("/sd") may refuse mkdir: go on.
            }
        }
    }
    return IsDir(path);
}

bool IsDir(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool Exists(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

} // namespace lua_apps
