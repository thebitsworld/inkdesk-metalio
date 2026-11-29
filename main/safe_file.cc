#include "safe_file.h"

#include <sys/stat.h>
#include <unistd.h>

#include <esp_log.h>

#define TAG "SafeFile"

std::string TmpPathOf(const std::string& path) { return path + ".tmp"; }

// The old file was removed and the new one not yet renamed (a power cut, or
// a rename that failed): the .tmp is complete and the only copy. Put it in
// place. Returns false when it is still only at the .tmp.
static bool Recover(const std::string& path, const std::string& tmp) {
    struct stat st = {};
    if (stat(path.c_str(), &st) == 0 || stat(tmp.c_str(), &st) != 0) return true;
    if (rename(tmp.c_str(), path.c_str()) == 0) {
        ESP_LOGW(TAG, "%s: recovered from its .tmp", path.c_str());
        return true;
    }
    ESP_LOGW(TAG, "%s: only its .tmp is left and it cannot be renamed", path.c_str());
    return false;
}

FILE* OpenSafely(const std::string& path, const char* mode) {
    const std::string tmp = TmpPathOf(path);
    if (!Recover(path, tmp)) return fopen(tmp.c_str(), mode);
    return fopen(path.c_str(), mode);
}

FILE* CreateSafely(const std::string& path, const char* mode) {
    const std::string tmp = TmpPathOf(path);
    // Opening the .tmp truncates it: when it is the only copy, put it in
    // place first, and when that fails write nothing rather than lose it.
    if (!Recover(path, tmp)) return nullptr;
    return fopen(tmp.c_str(), mode);
}

bool CommitFile(FILE* f, const std::string& path, bool ok) {
    const std::string tmp = TmpPathOf(path);
    if (f == nullptr) return false;
    ok = fflush(f) == 0 && ok;
    ok = fsync(fileno(f)) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(tmp.c_str());
        ESP_LOGW(TAG, "%s: not written, the old one kept", path.c_str());
        return false;
    }
    remove(path.c_str()); // FAT: rename does not replace
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        ESP_LOGW(TAG, "%s: rename failed", path.c_str());
        return false;
    }
    return true;
}
