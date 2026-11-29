#include "file_ops.h"

#include "metalio_bsp.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <esp_log.h>

#define TAG "FileOps"

namespace fileops {

namespace {

std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

std::vector<Entry> List(const std::string& abs_dir) {
    std::vector<Entry> out;
    DIR* d = opendir(abs_dir.c_str());
    if (d == nullptr) return out;
    while (dirent* e = readdir(d)) {
        const std::string name = e->d_name;
        if (name.empty() || name[0] == '.') continue;
        struct stat st = {};
        if (stat((abs_dir + "/" + name).c_str(), &st) != 0) continue;
        out.push_back({name, S_ISDIR(st.st_mode), S_ISDIR(st.st_mode) ? 0 : static_cast<uint64_t>(st.st_size)});
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
        if (a.dir != b.dir) return a.dir;
        return Lower(a.name) < Lower(b.name);
    });
    return out;
}

bool ToAbsolute(const std::string& card_path, std::string* abs) {
    if (card_path.empty() || card_path[0] != '/') return false;
    // No NUL (the C path would end there: "/\0x" is the root to the card) and
    // no backslash (FAT takes it for a folder separator).
    if (card_path.find('\0') != std::string::npos || card_path.find('\\') != std::string::npos) return false;
    std::string p = card_path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    // No ".." anywhere, and no empty or "." parts that could hide one.
    size_t i = 0;
    while (p != "/" && i < p.size()) {
        size_t j = p.find('/', i + 1);
        if (j == std::string::npos) j = p.size();
        const std::string part = p.substr(i + 1, j - i - 1);
        if (part.empty() || part == ".." || part == ".") return false;
        i = j;
    }
    *abs = std::string(METALIO_SD_MOUNT) + (p == "/" ? "" : p);
    return true;
}

std::string ToCardPath(const std::string& abs) {
    const std::string root = METALIO_SD_MOUNT;
    if (abs.compare(0, root.size(), root) != 0) return "/";
    const std::string rest = abs.substr(root.size());
    return rest.empty() ? "/" : rest;
}

std::string SafeName(const std::string& raw) {
    const size_t slash = raw.find_last_of("/\\");
    const std::string name = slash == std::string::npos ? raw : raw.substr(slash + 1);
    std::string out;
    for (char c : name) {
        if (strchr("<>:\"|?*", c) || static_cast<unsigned char>(c) < 0x20) continue;
        out += c;
    }
    while (!out.empty() && (out[0] == '.' || out[0] == ' ')) out.erase(0, 1);
    if (out.size() > 200) {
        // Cut between characters: FAT refuses a name with half a UTF-8 character.
        size_t n = 200;
        while (n > 0 && (static_cast<unsigned char>(out[n]) & 0xC0) == 0x80) --n;
        out.resize(n);
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
    return out;
}

bool Remove(const std::string& abs) {
    // Never the whole card, however a caller came to it.
    if (abs.find('\0') != std::string::npos || abs.find_first_not_of('/', strlen(METALIO_SD_MOUNT)) == std::string::npos) {
        return false;
    }
    struct stat st = {};
    if (stat(abs.c_str(), &st) != 0) return false;
    if (S_ISDIR(st.st_mode)) {
        // Emptied depth first with the folders to visit kept on the heap, not
        // by recursion: the web server's task has 8 KB of stack, and a deep
        // tree (one frame a level) could overflow it.
        struct Folder {
            std::string path;
            bool emptied; // its files removed and its folders queued: rmdir when back on top
        };
        std::vector<Folder> todo;
        todo.push_back({abs, false});
        unsigned failed = 0;
        while (!todo.empty()) {
            if (todo.back().emptied) {
                if (rmdir(todo.back().path.c_str()) != 0) ++failed;
                todo.pop_back();
                continue;
            }
            todo.back().emptied = true;
            const std::string dir = todo.back().path; // a copy: push_back below may move the entry
            std::vector<std::string> names; // read first, removed after: no change to a folder being read
            if (DIR* d = opendir(dir.c_str())) {
                while (dirent* e = readdir(d)) {
                    if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0) names.push_back(e->d_name);
                }
                closedir(d);
            }
            for (const std::string& n : names) {
                std::string child = dir + "/" + n;
                struct stat cs = {};
                if (stat(child.c_str(), &cs) == 0 && S_ISDIR(cs.st_mode)) todo.push_back({std::move(child), false});
                else if (remove(child.c_str()) != 0) ++failed;
            }
        }
        struct stat gone = {};
        const bool ok = stat(abs.c_str(), &gone) != 0;
        ESP_LOGI(TAG, "removed folder %s: %s (%u failed)", abs.c_str(), ok ? "ok" : "failed", failed);
        return ok;
    }
    const bool ok = remove(abs.c_str()) == 0;
    ESP_LOGI(TAG, "removed %s: %s", abs.c_str(), ok ? "ok" : "failed");
    return ok;
}

bool Rename(const std::string& abs, const std::string& new_name) {
    const std::string name = SafeName(new_name);
    if (name.empty()) return false;
    const size_t slash = abs.find_last_of('/');
    const std::string to = abs.substr(0, slash + 1) + name;
    struct stat st = {};
    // FAT ignores case: a new name that only changes it finds the entry itself.
    const bool case_only = strcasecmp(to.c_str(), abs.c_str()) == 0;
    if (to == abs || (!case_only && stat(to.c_str(), &st) == 0)) return false; // the same, or taken
    return rename(abs.c_str(), to.c_str()) == 0;
}

bool MakeDir(const std::string& abs_parent, const std::string& name) {
    const std::string n = SafeName(name);
    return !n.empty() && mkdir((abs_parent + "/" + n).c_str(), 0775) == 0;
}

std::string HumanSize(uint64_t bytes) {
    char buf[24];
    if (bytes >= 1024 * 1024) snprintf(buf, sizeof(buf), "%.1f MB", bytes / (1024.0 * 1024.0));
    else snprintf(buf, sizeof(buf), "%u KB", static_cast<unsigned>((bytes + 1023) / 1024));
    return buf;
}

std::string Extension(const std::string& name) {
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? std::string() : Lower(name.substr(dot));
}

} // namespace fileops
