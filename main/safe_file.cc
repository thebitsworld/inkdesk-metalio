#include "safe_file.h"

#include <sys/stat.h>
#include <unistd.h>

#include <esp_log.h>

#define TAG "SafeFile"

std::string TmpPathOf(const std::string& path) { return path + ".tmp"; }

FILE* OpenSafely(const std::string& path, const char* mode) {
    struct stat st = {};
    const std::string tmp = TmpPathOf(path);
    if (stat(path.c_str(), &st) != 0 && stat(tmp.c_str(), &st) == 0) {
        // The old file was removed and the new one not yet renamed: it is complete.
        ESP_LOGW(TAG, "%s: recovered from its .tmp", path.c_str());
        rename(tmp.c_str(), path.c_str());
    }
    return fopen(path.c_str(), mode);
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
