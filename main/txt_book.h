#pragma once

// A plain-text book loaded from the SD card into PSRAM, normalised for the
// page layout: UTF-8 (UTF-16 with BOM is converted), NFC-composed, LF line
// ends. Reading position is kept in NVS per file path.

#include <cstddef>
#include <string>

class TxtBook {
public:
    static constexpr size_t kMaxBytes = 8 * 1024 * 1024;

    /** Load a file; false (with a log line) if it is missing, empty or too large. */
    bool Open(const std::string& path);

    /** Use embedded text instead of a file (no position saving). */
    void OpenText(std::string text, std::string title);

    const std::string& Text() const { return text_; }
    const std::string& Title() const { return title_; }
    const std::string& Path() const { return path_; }

    size_t LoadPosition() const;
    void SavePosition(size_t offset) const;

private:
    std::string path_;
    std::string title_;
    std::string text_;
};

/** Remember / recall the last opened book (empty when none). */
void SaveLastBookPath(const std::string& path);
std::string LoadLastBookPath();
