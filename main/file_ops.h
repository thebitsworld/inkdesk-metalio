#pragma once

// Files on the card for the file manager (on the device and on the web
// page): folder listings, delete (folders with what is in them), rename,
// new folders. Paths given by a user are card paths ("/books/a.epub") and
// are checked: no "..", nothing outside the card.

#include <cstdint>
#include <string>
#include <vector>

namespace fileops {

struct Entry {
    std::string name;
    bool dir = false;
    uint64_t size = 0;
};

/** A folder's entries: folders first, then files, by name (case ignored); hidden ones (".x") left out. */
std::vector<Entry> List(const std::string& abs_dir);

/** Card path ("/books") to a full path ("/sd/books"); false for "..", or a path not starting with "/". */
bool ToAbsolute(const std::string& card_path, std::string* abs);
/** "/sd/books/a.epub" -> "/books/a.epub" ("/" for the card's root). */
std::string ToCardPath(const std::string& abs);

/** A file or folder name as given: no folders in it, no characters FAT refuses. */
std::string SafeName(const std::string& raw);

/** Delete a file, or a folder with everything in it. */
bool Remove(const std::string& abs);
bool Rename(const std::string& abs, const std::string& new_name);
bool MakeDir(const std::string& abs_parent, const std::string& name);

/** "1.2 MB", "340 KB". */
std::string HumanSize(uint64_t bytes);
/** Lower-case extension with the dot (".epub"), "" if none. */
std::string Extension(const std::string& name);

} // namespace fileops
