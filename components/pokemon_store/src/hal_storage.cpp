#include "HalStorage.h"

#include <sys/stat.h>

#include <cerrno>
#include <cstring>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#define PS_FSYNC(fd) _commit(fd)
#define PS_FILENO _fileno
#define PS_MKDIR(p) _mkdir(p)
#else
#include <unistd.h>
#define PS_FSYNC(fd) fsync(fd)
#define PS_FILENO fileno
#define PS_MKDIR(p) mkdir(p, 0775)
#endif

namespace pokemon::storage {
static std::string g_root;
void setRoot(const char* root) {
  g_root = root ? root : "";
  while (!g_root.empty() && g_root.back() == '/') g_root.pop_back();
}
const std::string& root() { return g_root; }
}  // namespace pokemon::storage

HalStorage Storage;

static std::string full(const char* path) { return pokemon::storage::root() + path; }

int FsFile::read(void* out, size_t n) {
  if (!f_) return -1;
  const size_t got = std::fread(out, 1, n, f_);
  if (got < n && std::ferror(f_)) return -1;
  return static_cast<int>(got);
}

size_t FsFile::write(const void* in, size_t n) { return f_ ? std::fwrite(in, 1, n, f_) : 0; }

bool FsFile::seek(size_t offset) { return f_ && std::fseek(f_, static_cast<long>(offset), SEEK_SET) == 0; }

uint64_t FsFile::fileSize64() {
  if (!f_) return 0;
  const long here = std::ftell(f_);
  std::fseek(f_, 0, SEEK_END);
  const long end = std::ftell(f_);
  std::fseek(f_, here < 0 ? 0 : here, SEEK_SET);
  return end < 0 ? 0 : static_cast<uint64_t>(end);
}

bool FsFile::sync() { return f_ && std::fflush(f_) == 0 && PS_FSYNC(PS_FILENO(f_)) == 0; }

bool FsFile::close() {
  if (!f_) return true;
  const bool ok = std::fclose(f_) == 0;
  f_ = nullptr;
  return ok;
}

FsFile HalStorage::open(const char* path, int flags) {
  const bool write = (flags & (O_WRONLY | O_CREAT | O_TRUNC)) != 0;
  const char* mode;
  if (!write) {
    mode = "rb";
  } else if (flags & O_TRUNC) {
    mode = "wb";
  } else {
    // Write without truncating: keep what is there ("r+b"), create when asked.
    struct stat st;
    mode = (stat(full(path).c_str(), &st) == 0) ? "r+b" : ((flags & O_CREAT) ? "w+b" : nullptr);
  }
  if (!mode) return FsFile();
  return FsFile(std::fopen(full(path).c_str(), mode));
}

bool HalStorage::exists(const char* path) {
  struct stat st;
  return stat(full(path).c_str(), &st) == 0;
}

bool HalStorage::remove(const char* path) { return std::remove(full(path).c_str()) == 0; }

bool HalStorage::rename(const char* from, const char* to) {
  if (!exists(from) || exists(to)) return false;
  return std::rename(full(from).c_str(), full(to).c_str()) == 0;
}

bool HalStorage::ensureDirectoryExists(const char* path) {
  const std::string p = path;
  for (size_t at = 1; at <= p.size(); ++at) {
    if (at != p.size() && p[at] != '/') continue;
    const std::string dir = full(p.substr(0, at).c_str());
    struct stat st;
    if (stat(dir.c_str(), &st) == 0) {
      if (!(st.st_mode & S_IFDIR)) return false;
      continue;
    }
    if (PS_MKDIR(dir.c_str()) != 0 && errno != EEXIST) return false;
  }
  return true;
}
