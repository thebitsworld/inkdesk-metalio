#pragma once

// The screen of a Lua app (smudge.*): apps were written for 1-bit 480 x 800
// readers (the Xteink X3/X4/X4 Pro). Here they draw on a virtual screen of
// that size which is placed on the 684 x 1216 panel in one of three ways,
// chosen per app (manifest "display", or the app's sheet in Ứng dụng):
//   kScale   480 x 800 scaled by 1.425 to 684 x 1140, centred (the default):
//            the same physical size as on an X4, text in inkdesk's fonts at
//            panel resolution, shapes anti-aliased;
//   kCenter  480 x 800 pixel for pixel in the middle, a frame around it;
//   kNative  the whole panel, 684 x 1216 (apps that lay out from get_bounds).
// Turned to landscape (smudge.set_orientation) the virtual screen is 800 x
// 480 on the panel turned a quarter. Gray: 0 black .. 15 white; the 1-bit
// "dither" calls give real grays here.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "EpdFontData.h"

class TextPage;

class LuaCanvas {
public:
    enum class Fit { kScale, kCenter, kNative };
    static Fit FitFromName(const std::string& name); // "scale", "center", "native"; else kScale
    static const char* FitName(Fit f);

    LuaCanvas();
    ~LuaCanvas();

    /** Set up the panel for drawing: `quarter` 0 portrait, 1 landscape cw, 2 upside down, 3 landscape ccw. */
    void Begin(Fit fit, int quarter);
    /** Panel back to portrait (leaving the app). */
    void End();
    Fit fit() const { return fit_; }
    int quarter() const { return quarter_; }

    /** The app's screen size (get_bounds). */
    int W() const { return vw_; }
    int H() const { return vh_; }
    float Scale() const { return s_; }
    /** A touch at portrait panel coordinates in the app's coordinates; false outside its screen. */
    bool ToApp(int px, int py, int* x, int* y) const;
    /** The app's screen on the (turned) panel. */
    void Viewport(int* x, int* y, int* w, int* h) const;

    // ---- Drawing, in the app's coordinates ----
    void Clear(uint8_t gray);
    void Fill(int x, int y, int w, int h, uint8_t gray);
    void Frame(int x, int y, int w, int h, int t, uint8_t gray);
    void Pixel(int x, int y, uint8_t gray);
    void Line(int x0, int y0, int x1, int y1, int t, uint8_t gray);
    void RoundRect(int x, int y, int w, int h, int r, bool fill, int t, uint8_t gray);
    void Circle(int cx, int cy, int r, bool fill, int t, uint8_t gray);
    void Triangle(int x0, int y0, int x1, int y1, int x2, int y2, bool fill, int t, uint8_t gray);
    void Polygon(const std::vector<float>& xy, uint8_t gray); // filled, in app coordinates
    void Invert(int x, int y, int w, int h);
    /** A 1-bit bitmap (MSB first, 0 = drawn): drawn pixels get `gray`, the others are left. */
    void Bitmap(int x, int y, int w, int h, const uint8_t* bits, uint8_t gray);

    // ---- Text: `font` is a smudge font name or size, `style` 0 regular 1 bold 2 italic 3 bold italic ----
    struct Font {
        TextPage* face = nullptr;
        int line_h = 0;    // app pixels
        int ascender = 0;  // app pixels
    };
    Font FontFor(const std::string& name, int style);
    Font FontForSize(int size, int style);
    /** Text with its top at y (as CrossPoint's drawText). Returns its width in app pixels. */
    int Text(const Font& f, int x, int y, const std::string& s, uint8_t gray);
    int TextWidth(const Font& f, const std::string& s);
    /** Words broken into lines of at most `max_w` app pixels (at most `max_lines`; 0: no limit). */
    std::vector<std::string> Wrap(const Font& f, const std::string& s, int max_w, int max_lines);

    // ---- The parts of the reader's interface (smudge.header, smudge.popup) ----
    void Header(const std::string& title, const std::string& right, int battery);
    void Popup(const std::string& message);

    /** Something was drawn since the last MarkPresented() (a refresh is due). */
    bool Dirty() const { return dirty_; }
    void MarkPresented() { dirty_ = false; }

private:
    int PX(float x) const; // app x to panel x
    int PY(float y) const;
    TextPage* FaceOf(const EpdFontData* data);
    void Paper(uint8_t ink, uint8_t* paper) const { *paper = ink < 8 ? 15 : 0; }

    Fit fit_ = Fit::kScale;
    int quarter_ = 0;
    int vw_ = 480, vh_ = 800;
    float s_ = 1;
    int ox_ = 0, oy_ = 0;   // the app's (0,0) on the turned panel
    int pw_ = 684, ph_ = 1216; // the turned panel
    bool dirty_ = false;
    std::vector<std::pair<const EpdFontData*, std::unique_ptr<TextPage>>> faces_;
};
