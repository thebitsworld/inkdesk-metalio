#pragma once

// MD5 (RFC 1321), for KOReader sync: the document id is an MD5 of parts of
// the book file and the password is sent as its MD5. Plain C++ so the host
// tests run it too.

#include <cstddef>
#include <cstdint>
#include <string>

class Md5 {
public:
    Md5();
    void Update(const void* data, size_t len);
    /** The digest as 32 lowercase hex digits; the object is spent after it. */
    std::string HexDigest();

    static std::string Hex(const std::string& s);

private:
    void Block(const uint8_t* p);

    uint32_t h_[4];
    uint64_t bytes_ = 0;
    uint8_t buf_[64];
    size_t used_ = 0;
};
