#pragma once
// Minimal stand-in for CrossInk's HalStorage, on stdio. Just what the Pokemon
// stores use. Paths the game gives ("/.inkdesk/pokemon/...") are relative to a
// root set with pokemon::storage::setRoot() ("/sd" on the device).
//
// Semantics follow the SD card, like the game's own test fake: rename() does
// not replace an existing file (FAT), so callers remove first.

#include <fcntl.h>  // O_RDONLY, O_WRONLY, O_CREAT, O_TRUNC

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace pokemon::storage {
/** Prefix put before every path ("/sd" on the device, a temp dir in tests). */
void setRoot(const char* root);
const std::string& root();
}  // namespace pokemon::storage

class FsFile {
 public:
  FsFile() = default;
  explicit FsFile(FILE* f) : f_(f) {}
  FsFile(const FsFile&) = delete;
  FsFile& operator=(const FsFile&) = delete;
  FsFile(FsFile&& o) noexcept : f_(o.f_) { o.f_ = nullptr; }
  FsFile& operator=(FsFile&& o) noexcept {
    if (this != &o) {
      close();
      f_ = o.f_;
      o.f_ = nullptr;
    }
    return *this;
  }
  ~FsFile() { close(); }

  explicit operator bool() const { return f_ != nullptr; }
  /** Bytes read, or -1 on error. */
  int read(void* out, size_t n);
  /** Bytes written (n on success). */
  size_t write(const void* in, size_t n);
  bool seek(size_t offset);
  uint64_t fileSize64();
  /** Flush to the card. */
  bool sync();
  bool close();

 private:
  FILE* f_ = nullptr;
};

class HalStorage {
 public:
  FsFile open(const char* path, int flags = O_RDONLY);
  bool exists(const char* path);
  bool remove(const char* path);
  /** Fails when `to` exists. */
  bool rename(const char* from, const char* to);
  /** Creates the directory and its parents. */
  bool ensureDirectoryExists(const char* path);
};

extern HalStorage Storage;
using HalFile = FsFile;
