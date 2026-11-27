#pragma once

// JPEG (baseline) and PNG images to gray for the e-paper panel.
//
// DecodeGray scales the image down to fit max_w x max_h (aspect kept, never
// enlarged) by area averaging while it decodes, so large pictures need only
// the target's memory. Transparent PNG pixels are composed over white.
// PackGray4 dithers to the panel's 16 levels (Floyd-Steinberg) and packs two
// pixels per byte, left pixel in the high nibble, 0 black .. 15 white.

#include <cstddef>
#include <cstdint>

class GrayImage {
public:
    GrayImage() = default;
    ~GrayImage();
    GrayImage(const GrayImage&) = delete;
    GrayImage& operator=(const GrayImage&) = delete;

    int width() const { return w_; }
    int height() const { return h_; }
    const uint8_t* pixels() const { return px_; } // w*h bytes, 0 black .. 255 white

    /** Allocate w*h bytes (PSRAM on the device); false when out of memory. */
    bool Reset(int w, int h);
    uint8_t* mutable_pixels() { return px_; }

private:
    int w_ = 0, h_ = 0;
    uint8_t* px_ = nullptr;
};

enum class ImageKind { Unknown, Jpeg, Png };

/** Format and size from the file header, without decoding. */
ImageKind ProbeImage(const uint8_t* data, size_t size, int* w, int* h);

/** Decode and scale; false with a short reason in *error. */
bool DecodeGray(const uint8_t* data, size_t size, int max_w, int max_h, GrayImage* out, const char** error);

/** Bytes PackGray4 writes for an image of this size. */
inline size_t PackedGray4Size(int w, int h) {
    return static_cast<size_t>((w + 1) / 2) * static_cast<size_t>(h);
}

/** Dither to 16 levels and pack into `out` (PackedGray4Size bytes); false when out of memory. */
bool PackGray4(const GrayImage& img, uint8_t* out);
