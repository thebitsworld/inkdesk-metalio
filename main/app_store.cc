#include "app_store.h"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "ArduinoJson.h" // json_lite::Parse (components/desk)
#include "lua_apps.h"

namespace app_store {

namespace {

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

} // namespace

bool Entry::Update() const { return installed && !shared && CompareVersions(installed_version, version) < 0; }

std::vector<std::string> CatalogUrls() {
    return {
        "https://raw.githubusercontent.com/thebitsworld/inkdesk-metalio/main/apps/catalog.json",
        "https://raw.githubusercontent.com/thebitsworld/xteink-pokemon-game/main/apps/catalog.json",
    };
}

bool SafeId(const std::string& id) {
    if (id.empty() || id.size() > 48) return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool SafeFile(const std::string& path) {
    if (path.empty() || path.size() > 128 || path[0] == '/' || path.find('\\') != std::string::npos) return false;
    size_t start = 0;
    while (start <= path.size()) {
        size_t slash = path.find('/', start);
        if (slash == std::string::npos) slash = path.size();
        const std::string part = path.substr(start, slash - start);
        if (part.empty() || part[0] == '.') return false; // "..", ".hidden", "a//b"
        for (unsigned char c : part) {
            if (c < 32 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') return false;
        }
        start = slash + 1;
    }
    return true;
}

int CompareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        long x = 0, y = 0;
        while (i < a.size() && a[i] != '.') x = x * 10 + (std::isdigit(static_cast<unsigned char>(a[i])) ? a[i] - '0' : 0), ++i;
        while (j < b.size() && b[j] != '.') y = y * 10 + (std::isdigit(static_cast<unsigned char>(b[j])) ? b[j] - '0' : 0), ++j;
        if (x != y) return x < y ? -1 : 1;
        ++i;
        ++j;
    }
    return 0;
}

bool Parse(const std::string& json, Catalog* out, std::string* error) {
    json_lite::Node root;
    if (!json_lite::Parse(json.data(), json.size(), &root) || root.type != json_lite::Node::Type::kObject) {
        *error = "danh mục không đọc được";
        return false;
    }
    const std::string repo = Str(root, "repo", "thebitsworld/xteink-pokemon-game");
    const std::string branch = Str(root, "branch", "main");
    out->source = repo;
    out->base = "https://raw.githubusercontent.com/" + repo + "/" + branch + "/apps";
    out->apps.clear();
    const json_lite::Node* apps = Field(root, "apps");
    if (!apps || apps->type != json_lite::Node::Type::kArray) {
        *error = "danh mục không có ứng dụng";
        return false;
    }
    for (const json_lite::Node& a : apps->items) {
        Entry e;
        e.id = Str(a, "id");
        if (!SafeId(e.id)) continue;
        e.name = Str(a, "name", e.id);
        e.version = Str(a, "version", "1.0.0");
        e.author = Str(a, "author");
        e.description = Str(a, "description");
        bool ok = true, has_main = false;
        if (const json_lite::Node* files = Field(a, "files"); files && files->type == json_lite::Node::Type::kArray) {
            for (const json_lite::Node& f : files->items) {
                if (f.type != json_lite::Node::Type::kString || !SafeFile(f.text)) {
                    ok = false;
                    break;
                }
                e.files.push_back(f.text);
                has_main |= f.text == "main.lua";
            }
        }
        if (const json_lite::Node* l = Field(a, "link")) e.link = l->type == json_lite::Node::Type::kBool && l->boolean;
        if (!ok || !has_main || e.files.size() > 200) continue; // an entry we will not install
        out->apps.push_back(std::move(e));
    }
    std::sort(out->apps.begin(), out->apps.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    return true;
}

void Mark(Catalog* catalog) {
    const std::vector<lua_apps::App> here = lua_apps::Scan();
    for (Entry& e : catalog->apps) {
        e.installed = e.shared = false;
        e.installed_version.clear();
        for (const lua_apps::App& a : here) {
            if (a.id != e.id) continue;
            e.installed = true;
            e.shared = a.shared;
            e.installed_version = a.version.empty() ? "0" : a.version;
        }
    }
}

bool Load(const Fetch& fetch, Catalog* out, std::string* error) {
    std::string last;
    for (const std::string& url : CatalogUrls()) {
        std::string body, why;
        if (!fetch(url, &body, &why)) {
            last = why;
            continue;
        }
        if (Parse(body, out, &why) && !out->apps.empty()) {
            Mark(out);
            return true;
        }
        last = why;
    }
    *error = last.empty() ? "không tải được danh mục" : last;
    return false;
}

bool RemoveTree(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return true; // FAT has no links
    if (S_ISDIR(st.st_mode)) {
        std::vector<std::string> names;
        if (DIR* d = opendir(path.c_str())) {
            while (dirent* e = readdir(d)) {
                const std::string n = e->d_name;
                if (n != "." && n != "..") names.push_back(n);
            }
            closedir(d);
        }
        for (const std::string& n : names) RemoveTree(path + "/" + n);
        return rmdir(path.c_str()) == 0;
    }
    return std::remove(path.c_str()) == 0;
}

bool Install(const Entry& e, const std::string& base, const Fetch& fetch,
             const std::function<void(int, int, const std::string&)>& progress, std::string* error) {
    if (!SafeId(e.id)) {
        *error = "tên ứng dụng không hợp lệ";
        return false;
    }
    const std::string root = lua_apps::InstallDir();
    const std::string dir = root + "/" + e.id;
    const std::string tmp = root + "/." + e.id + ".new";
    const std::string old = root + "/." + e.id + ".old";
    RemoveTree(tmp);
    RemoveTree(old);
    lua_apps::MakeDirs(tmp);
    const int total = static_cast<int>(e.files.size());
    for (int i = 0; i < total; ++i) {
        const std::string& f = e.files[i];
        if (progress) progress(i, total, f);
        std::string body, why;
        if (!SafeFile(f) || !fetch(base + "/" + e.id + "/" + f, &body, &why)) {
            *error = f + ": " + (why.empty() ? "đường dẫn không hợp lệ" : why);
            RemoveTree(tmp);
            return false;
        }
        if (!lua_apps::WriteFile(tmp + "/" + f, body)) {
            *error = f + ": không ghi được vào thẻ";
            RemoveTree(tmp);
            return false;
        }
    }
    if (progress) progress(total, total, "");
    // The manifest must say it is this app.
    std::string manifest;
    if (lua_apps::ReadFile(tmp + "/manifest.json", &manifest, 32 * 1024)) {
        json_lite::Node m;
        if (json_lite::Parse(manifest.data(), manifest.size(), &m) && !Str(m, "id").empty() && Str(m, "id") != e.id) {
            *error = "manifest.json của ứng dụng mang tên khác";
            RemoveTree(tmp);
            return false;
        }
    }
    // Swap: the old folder aside, the new one in, then the old one away.
    if (lua_apps::IsDir(dir) && std::rename(dir.c_str(), old.c_str()) != 0) {
        *error = "không thay được bản cũ";
        RemoveTree(tmp);
        return false;
    }
    if (std::rename(tmp.c_str(), dir.c_str()) != 0) {
        std::rename(old.c_str(), dir.c_str()); // put the old one back
        *error = "không cài được vào thẻ";
        RemoveTree(tmp);
        return false;
    }
    RemoveTree(old);
    RemoveTree(lua_apps::CacheRoot() + "/" + e.id); // compiled again at the next start
    return true;
}

bool Remove(const std::string& id, bool data, std::string* error) {
    if (!SafeId(id)) {
        *error = "tên ứng dụng không hợp lệ";
        return false;
    }
    const std::string dir = lua_apps::InstallDir() + "/" + id;
    if (!lua_apps::IsDir(dir)) {
        *error = "ứng dụng không nằm trong .inkdesk/apps";
        return false;
    }
    if (!RemoveTree(dir)) {
        *error = "không xoá được thư mục";
        return false;
    }
    RemoveTree(lua_apps::CacheRoot() + "/" + id);
    if (data) RemoveTree(lua_apps::DataRoot() + "/" + id);
    return true;
}

} // namespace app_store
