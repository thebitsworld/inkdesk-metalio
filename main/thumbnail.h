#pragma once

// Cover thumbnails for the library's grid: read from the EPUB when the grid
// first shows it (Thumbnail::FromEpub), or written when a book is opened
// (from the cover ReaderView finds), kept next to the book's caches as
// <cache>/<book key>.thm: "INKTHUMB1 <w> <h>\n" then 4-bit gray pixels,
// two per byte (high nibble first), rows of (w + 1) / 2 bytes.

#include <cstdint>
#include <string>
#include <vector>

struct Thumbnail {
    int w = 0, h = 0;
    std::vector<uint8_t> pixels; // packed as in the file

    static std::string PathFor(const std::string& book_path);
    bool Load(const std::string& book_path);
    bool Save(const std::string& book_path) const;
    /**
     * Shrink a packed 4-bit picture `src` (sw x sh) to fit max_w x max_h,
     * averaging the pixels each thumbnail pixel covers.
     */
    static Thumbnail FromPicture(const uint8_t* src, int sw, int sh, int max_w, int max_h);
    /** The cover of an .epub (EpubCoverData), decoded and shrunk to fit max_w x max_h; w == 0 if none. */
    static Thumbnail FromEpub(const std::string& path, int max_w, int max_h);
    /** Draw at x, y (white pixels left as they are). */
    void Draw(int x, int y) const;
};
