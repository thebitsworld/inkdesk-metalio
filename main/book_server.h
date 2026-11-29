#pragma once

// Transferring files over Wi-Fi: a file manager web page on the reader's
// address (as CrossPoint's), on the local network or on the reader's own
// Wi-Fi (Wifi::StartHotspot). A phone or PC opens http://<address>/ and
// browses the card: folders, upload into the open one (streamed to the
// card), download, delete, rename, new folder. The book open on the device
// cannot be deleted or renamed. JSON API under /api (list, upload,
// download, delete, rename, mkdir), card paths as "/books/a.epub".

#include <cstdint>
#include <string>
#include <vector>

class BookServer {
public:
    bool Start();
    void Stop();
    bool Running() const { return handle_ != nullptr; }

    /** Names received since Start (newest last), and bytes written. */
    std::vector<std::string> Received() const;
    uint64_t Bytes() const; // under the server's lock (written by its task)
    /** The file that must not be deleted or renamed (the open book, full path); "" none. */
    void SetProtected(const std::string& abs_path);

private:
    void* handle_ = nullptr;
    uint64_t bytes_ = 0;
};
