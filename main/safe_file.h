#pragma once

// Files on the card that a power cut must not leave broken (Tenor Reader
// 1.0.0 tested this at every write point): written whole to "<path>.tmp",
// flushed to the card, then put in place of the old one. FAT cannot rename
// over a file, so the old one is removed first; a reader that finds only
// the .tmp (the cut fell between the two) takes that.

#include <cstdio>
#include <string>

/** "<path>.tmp": where a new version is written. */
std::string TmpPathOf(const std::string& path);

/** Open `path` for reading, first recovering a finished "<path>.tmp" left alone. */
FILE* OpenSafely(const std::string& path, const char* mode = "rb");

/**
 * Finish a file written to TmpPathOf(path): flush it to the card, close it
 * and put it in place of `path`. `ok` false (a write failed) drops the
 * .tmp and keeps the old file. Returns whether `path` now holds the new one.
 */
bool CommitFile(FILE* f, const std::string& path, bool ok = true);
