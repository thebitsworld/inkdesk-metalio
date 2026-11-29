#pragma once

// Opus smoke test (78/esp-opus-encoder, as the xiaozhi assistant will use
// it: 16 kHz mono, 60 ms frames, complexity 0): encode a test tone, decode
// it again and compare. Runs in its own task with a 32 KB stack in PSRAM
// (the vendor's opus_codec task uses 26 KB) and blocks until done.

#include <string>

struct OpusCheck {
    bool ok = false;
    int frames = 0;        // 60 ms frames encoded
    int bytes = 0;         // Opus bytes in all
    int encode_us = 0;     // per frame, average
    int decode_us = 0;
    int energy_permille = 0; // decoded energy / input energy
    std::string Summary() const; // one line in Vietnamese for the screen
};

OpusCheck RunOpusCheck();
