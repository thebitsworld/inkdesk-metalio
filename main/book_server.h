#pragma once

// Sending books over Wi-Fi (dpReader, DuoReader): a small web page on the
// reader's address. A phone or PC on the same network opens
// http://<address>/, picks .epub/.txt files and they are written to
// /sd/books (PUT /upload/<name>, streamed to the card). The page also lists
// the books there and can delete one.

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
    uint64_t Bytes() const { return bytes_; }

private:
    void* handle_ = nullptr;
    uint64_t bytes_ = 0;
};
