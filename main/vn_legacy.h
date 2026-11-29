#pragma once

// Old Vietnamese 8-bit encodings for TXT books: Windows-1258, TCVN3 (ABC,
// the ".Vn" fonts) and VNI Windows. Files without a BOM that are not UTF-8
// are guessed from their first bytes (DetectTextEncoding) and decoded to
// UTF-8 with Vietnamese letters precomposed (NFC), as the reader expects.

#include <cstddef>
#include <cstdint>
#include <string>

enum class TextEncoding { Utf8, Cp1258, Tcvn3, Vni };

const char* TextEncodingName(TextEncoding enc);

/**
 * A Vietnamese letter plus a combining mark as one precomposed letter, or 0.
 * Unlike a plain composition pair this also puts a dot below under â ê ô ă
 * (ậ = ạ + circumflex).
 */
uint32_t ComposeVietnamese(uint32_t base, uint32_t mark);

/**
 * Encoding of a file without a BOM, from its first `len` bytes. UTF-8 (pure
 * ASCII included) unless the bytes are clearly not UTF-8; then the legacy
 * encoding whose decoding has the most common Vietnamese words, or
 * Windows-1258 when none has any. `at_eof`: the sample is the whole file
 * (a UTF-8 sequence cut at its end counts as invalid).
 */
TextEncoding DetectTextEncoding(const char* data, size_t len, bool at_eof);

/** Streams bytes of one legacy encoding to UTF-8; state is kept across calls. */
class LegacyDecoder {
public:
    /** `control_capitals`: decode the TCVN3 capitals kept in the C0 range
     *  (0x01..0x17, e.g. 0x01 = Ú); only for a file known to be TCVN3. */
    explicit LegacyDecoder(TextEncoding enc, bool control_capitals = true)
        : enc_(enc), control_capitals_(control_capitals) {}

    /** Appends the UTF-8 of `data[0, len)`. The last letter is held back (it may still get marks). */
    void Decode(const char* data, size_t len, std::string& out);
    /** Appends what is held back; call once at the end of the file. */
    void Finish(std::string& out);

private:
    void Emit(uint32_t cp, std::string& out);
    void AddMark(uint32_t mark, std::string& out);
    void Flush(std::string& out);

    TextEncoding enc_;
    bool control_capitals_ = true;
    uint32_t pending_ = 0;      // letter not written yet: marks may follow
    bool vni_vowel_ = false;    // VNI: pending_ is a vowel that a modifier byte may change
};
