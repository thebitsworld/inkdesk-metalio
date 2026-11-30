#pragma once

// inkdesk's interface kit (design A+, docs/UI.md): text in the UI sizes,
// anti-aliased shapes and icons, and the parts every screen shares (status
// line, header with a back button, tab bar, toggles, segmented buttons,
// −/+ steppers, chips, progress bars, page dots, bottom sheets). Draws into
// the panel framebuffer in logical portrait coordinates; gray 0 black .. 15
// white. Nothing here refreshes the panel.

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "fonts.h"
#include "metalio_bsp.h"
#include "text_page.h"

namespace ui {

constexpr int kW = METALIO_LOGICAL_W;
constexpr int kH = METALIO_LOGICAL_H;
constexpr int kPad = 32;          // left and right margin
constexpr int kStatusH = 46;      // status line at the top
constexpr int kHeaderH = 92;      // screen title under it
constexpr int kTabBarH = 104;     // tab bar at the bottom
constexpr int kTabBarY = kH - kTabBarH;
constexpr uint8_t kBlack = 0, kInk2 = 5, kInk3 = 8, kRule = 10, kTrack = 13, kWhite = 15;

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    bool Hit(int px, int py, int slop = 0) const {
        return w > 0 && px >= x - slop && px < x + w + slop && py >= y - slop && py < y + h + slop;
    }
    int Right() const { return x + w; }
    int Bottom() const { return y + h; }
    int CenterX() const { return x + w / 2; }
    int CenterY() const { return y + h / 2; }
    Rect Inset(int d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
};

// ---- Text -------------------------------------------------------------------

TextPage& Face(UiSize size);
int Width(UiSize size, const std::string& s);
int Ascender(UiSize size);
int LineHeight(UiSize size);
/** One line at a baseline, cut with "…" to `max_w` (0: no limit); returns its width. */
int Text(UiSize size, const std::string& s, int x, int baseline, uint8_t ink = kBlack, uint8_t paper = kWhite,
         int max_w = 0);
int TextRight(UiSize size, const std::string& s, int right, int baseline, uint8_t ink = kBlack, uint8_t paper = kWhite);
int TextCenter(UiSize size, const std::string& s, int cx, int baseline, uint8_t ink = kBlack, uint8_t paper = kWhite,
               int max_w = 0);
/** A line centred vertically in a box (the font's ascender centred). */
int TextMiddle(UiSize size, const std::string& s, const Rect& r, bool center, uint8_t ink = kBlack,
               uint8_t paper = kWhite);
/** Words broken into at most `max_lines` lines of `max_w` px (the last one cut with "…"). */
std::vector<std::string> Wrap(UiSize size, const std::string& s, int max_w, int max_lines);

// ---- Shapes -----------------------------------------------------------------

void Fill(const Rect& r, uint8_t gray);
void Frame(const Rect& r, int t, uint8_t gray);
/** Rounded rectangle, corners anti-aliased against `paper`. */
void RoundFill(const Rect& r, int radius, uint8_t gray, uint8_t paper = kWhite);
void RoundFrame(const Rect& r, int radius, int t, uint8_t gray, uint8_t inside = kWhite, uint8_t paper = kWhite);
void HLine(int x, int y, int w, int t = 1, uint8_t gray = kRule);

/**
 * Strokes and fills in a box of `units` (24 for the icons, like SVG) placed
 * at x, y and scaled so the box is `size` px; anti-aliased against `paper`.
 * Angles in degrees, 0 to the right, growing clockwise (screen y down).
 */
class Shape {
public:
    Shape(float x, float y, float size, float units = 24, float stroke_px = 2);
    Shape& Line(float x0, float y0, float x1, float y1);
    Shape& Poly(std::initializer_list<float> xy, bool closed = false);
    Shape& Circle(float cx, float cy, float r);
    Shape& Arc(float cx, float cy, float r, float from_deg, float to_deg);
    Shape& Dot(float cx, float cy, float r);
    Shape& FillPoly(std::initializer_list<float> xy);
    /** A filled disc with a second disc cut out of it (the moon). */
    Shape& Crescent(float cx, float cy, float r, float cut_x, float cut_y, float cut_r);
    void Draw(uint8_t ink = kBlack, uint8_t paper = kWhite) const;

private:
    struct Part {
        int kind; // 0 line, 1 circle, 2 arc, 3 dot, 4 polygon, 5 crescent
        float a, b, c, d, e;
        std::vector<float> pts;
    };
    float X(float u) const { return x_ + u * k_; }
    float Y(float u) const { return y_ + u * k_; }
    float Coverage(const Part& p, float px, float py) const;
    /** The pixels of row y (centre py) this part may touch, and those it surely covers (cov 1). */
    using Span = std::pair<int, int>; // [first, last]
    void RowSpans(const Part& p, float py, std::vector<Span>* may, std::vector<Span>* solid) const;
    void Grow(float x0, float y0, float x1, float y1);
    float x_, y_, k_, half_;
    float bx0_ = 1e9f, by0_ = 1e9f, bx1_ = -1e9f, by1_ = -1e9f;
    std::vector<Part> parts_;
};

void Disc(int cx, int cy, int r, uint8_t gray, uint8_t paper = kWhite);
void Ring(int cx, int cy, int r, int t, uint8_t gray, uint8_t paper = kWhite);

enum class Icon {
    kToday, kLibrary, kExplore, kSettings, kStats, kSearch, kBack, kNext, kWifi, kSync, kUsb, kSleep, kRead,
    kCheck, kTrash, kRefresh, kInfo, kLight, kVolume, kVolumeOff, kPlay, kPause, kSkip, kStop, kCalendar,
    kComputer, kTimer, kSun, kPartly, kCloud, kRain, kStorm, kSnow, kFog, kMoon, kGlobe, kSend, kBookmark,
    kFolder, kFile, kApps, kChip, kMic,
};
/** An icon `size` px square with its top-left at x, y. */
void DrawIcon(Icon icon, int x, int y, int size, uint8_t ink = kBlack, uint8_t paper = kWhite);

// ---- Screen parts -----------------------------------------------------------

/** Shown in the status line while Wi-Fi is on (the app sets it). */
void SetWifiState(const std::string& text);
/**
 * Clock and date at the left (once the time is set), Wi-Fi and battery at the
 * right, and a "Mic" mark in the middle while the microphone captures
 * (metalio_audio_capturing).
 */
void StatusBar();
/** Where the mic mark goes (to refresh it when capture starts or stops). */
Rect MicMark();
/**
 * Title under the status line, with a round back button when `back`, and a
 * gray note at the right. `rule` draws a line under it. Returns its bottom.
 */
int Header(const std::string& title, bool back, const std::string& note = {}, bool rule = true);
/** The back button's place (Header with back). */
Rect BackButton();

enum class Tab { kToday, kLibrary, kSettings, kExplore, kNone }; // kExplore: "Thêm" (more: the apps), last
void TabBar(Tab active);
/** The tab under a touch, kNone outside the tab bar. */
Tab HitTab(int x, int y);
const char* TabName(Tab t);

/** Switch 76 x 40 with its top-left at x, y. */
Rect Toggle(int x, int y, bool on);
/** Segmented buttons across `r`; `sel` is filled. */
void Segmented(const Rect& r, const std::vector<std::string>& labels, int sel);
/** Segment index under a touch, -1 if none. */
int HitSegment(const Rect& r, int count, int x, int y);
/** "−  value  +" in `r` (height = button size). */
void Stepper(const Rect& r, const std::string& value);
/** -1 for "−", +1 for "+", 0 elsewhere. */
int HitStepper(const Rect& r, int x, int y);
/** A chip (filter) with its top-left at x, y; returns its place. */
Rect Chip(int x, int y, const std::string& label, bool selected);
/** A progress bar; `framed` draws a 2 px frame around the fill, else a gray track. */
void ProgressBar(const Rect& r, int permille, bool framed = false);
/** Dots for the pages of a list, the active one long. Centred at cx, cy. */
void PageDots(int cx, int cy, int count, int active);
/** "Trang 2/5" and the dots across the bottom of a list (above the tab bar if `tabs`). Returns its top. */
int PageFooter(int page, int pages, bool tabs, const std::string& hint = "Vuốt ngang: trang khác");
/** Section label (small caps text in gray) with a black rule under it. Returns the y under the rule. */
int Section(const std::string& label, int y);
/** "label / note … value ›" row; returns its place. */
Rect ValueRow(int y, int h, const std::string& label, const std::string& note, const std::string& value,
              bool chevron = true);

/**
 * A sheet rising from the bottom over the screen: a handle, a title and a
 * note, then rows. Rows with `radio` show a round mark (the chosen one
 * filled); otherwise an icon may lead the row.
 */
class Sheet {
public:
    struct Row {
        std::string label, note;
        bool has_icon = false;
        Icon icon = Icon::kInfo;
        bool bold = false;
    };
    void Draw(const std::string& title, const std::string& note, const std::vector<Row>& rows, int chosen,
              bool radio, int head_h = 0);
    /** Row under a touch, -1 if none; Outside() is true for a touch above the sheet. */
    int Hit(int x, int y) const;
    bool Outside(int x, int y) const { return y < top_; }
    Rect RowRect(int i) const { return i >= 0 && i < static_cast<int>(rows_.size()) ? rows_[i] : Rect{}; }
    int Top() const { return top_; }
    /** Space reserved by `head_h` (drawn by the caller between the title and the rows). */
    Rect Head() const { return head_; }

private:
    int top_ = kH;
    Rect head_;
    std::vector<Rect> rows_;
};

} // namespace ui
