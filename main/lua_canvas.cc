#include "lua_canvas.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fonts.h"
#include "metalio_bsp.h"
#include "text_page.h"
#include "ui.h"

namespace {

// Fonts of inkdesk an app's text can be drawn in, by line height.
struct Candidate {
    int family; // 0 Bitter, 1 Lexend
    int size;
};

const EpdFontData* StyleOf(const ReaderFontSet& set, int style) {
    switch (style) {
    case 1: return set.bold;
    case 2: return set.italic;
    case 3: return set.bold_italic;
    default: return set.regular;
    }
}

// The smudge fonts and their line height on the 480 x 800 readers (CrossPoint's
// built-in fonts: small = Inter 8, ui10/ui12 = Inter 10/12, Lexend Deca 10-16).
int AppLineHeight(const std::string& name, bool* serif) {
    *serif = name.rfind("bitter", 0) == 0 || name == "reader";
    if (name == "small" || name == "small_font" || name == "8") return 20;
    if (name == "ui10" || name == "ui_10" || name == "10") return 25;
    if (name == "ui12" || name == "ui_12" || name == "12") return 30;
    if (name == "lexend10" || name == "lexend_10" || name == "bitter10" || name == "bitter_10") return 26;
    if (name == "lexend12" || name == "lexend_12" || name == "bitter12" || name == "bitter_12") return 31;
    if (name == "lexend14" || name == "lexend_14" || name == "bitter14" || name == "bitter_14" || name == "14" ||
        name == "reader") {
        return 36;
    }
    if (name == "lexend16" || name == "lexend_16" || name == "bitter16" || name == "bitter_16" || name == "16") return 42;
    return 25; // unknown: ui10, as CrossPoint's default
}

int AppLineHeightOfSize(int size) {
    if (size == 0 || size >= 18) return 42;
    if (size <= 8) return 20;
    if (size <= 10) return 25;
    if (size <= 12) return 30;
    if (size <= 14) return 36;
    return 42;
}

} // namespace

LuaCanvas::Fit LuaCanvas::FitFromName(const std::string& name) {
    if (name == "center" || name == "centre") return Fit::kCenter;
    if (name == "native" || name == "full") return Fit::kNative;
    return Fit::kScale;
}

const char* LuaCanvas::FitName(Fit f) {
    switch (f) {
    case Fit::kCenter: return "center";
    case Fit::kNative: return "native";
    default: return "scale";
    }
}

LuaCanvas::LuaCanvas() = default;
LuaCanvas::~LuaCanvas() = default;

void LuaCanvas::Begin(Fit fit, int quarter) {
    fit_ = fit;
    quarter_ = quarter & 3;
    metalio_panel_set_rotation(quarter_);
    pw_ = metalio_panel_width();
    ph_ = metalio_panel_height();
    const bool landscape = pw_ > ph_;
    if (fit_ == Fit::kNative) {
        vw_ = pw_;
        vh_ = ph_;
        s_ = 1;
    } else {
        vw_ = landscape ? 800 : 480;
        vh_ = landscape ? 480 : 800;
        s_ = fit_ == Fit::kCenter ? 1.0f : std::min(static_cast<float>(pw_) / vw_, static_cast<float>(ph_) / vh_);
    }
    ox_ = (pw_ - static_cast<int>(std::floor(vw_ * s_ + 0.5f))) / 2;
    oy_ = (ph_ - static_cast<int>(std::floor(vh_ * s_ + 0.5f))) / 2;
    dirty_ = true;
}

void LuaCanvas::End() {
    metalio_panel_set_rotation(0);
}

int LuaCanvas::PX(float x) const { return ox_ + static_cast<int>(std::floor(x * s_ + 0.5f)); }
int LuaCanvas::PY(float y) const { return oy_ + static_cast<int>(std::floor(y * s_ + 0.5f)); }

bool LuaCanvas::ToApp(int px, int py, int* x, int* y) const {
    // Portrait touch coordinates on the turned canvas (the inverse of metalio_panel_pixel's turn).
    int cx = px, cy = py;
    if (quarter_ == 1) {
        cx = py;
        cy = METALIO_LOGICAL_W - 1 - px;
    } else if (quarter_ == 3) {
        cx = METALIO_LOGICAL_H - 1 - py;
        cy = px;
    } else if (quarter_ == 2) {
        cx = METALIO_LOGICAL_W - 1 - px;
        cy = METALIO_LOGICAL_H - 1 - py;
    }
    const int ax = static_cast<int>(std::floor((cx - ox_) / s_));
    const int ay = static_cast<int>(std::floor((cy - oy_) / s_));
    *x = std::clamp(ax, 0, vw_ - 1);
    *y = std::clamp(ay, 0, vh_ - 1);
    return ax >= 0 && ay >= 0 && ax < vw_ && ay < vh_;
}

void LuaCanvas::Viewport(int* x, int* y, int* w, int* h) const {
    *x = ox_;
    *y = oy_;
    *w = PX(static_cast<float>(vw_)) - ox_;
    *h = PY(static_cast<float>(vh_)) - oy_;
}

// ---- Shapes ----

void LuaCanvas::Clear(uint8_t gray) {
    dirty_ = true;
    int x, y, w, h;
    Viewport(&x, &y, &w, &h);
    // The margins white, then the app's screen: every pixel once (on_draw clears each frame).
    const int fx = fit_ == Fit::kCenter ? 3 : 0; // kCenter: a frame around the app's screen
    const int bx = x - fx, by = y - fx, bw = w + 2 * fx, bh = h + 2 * fx;
    metalio_panel_fill_rect(0, 0, pw_, by, 15);
    metalio_panel_fill_rect(0, by + bh, pw_, ph_ - by - bh, 15);
    metalio_panel_fill_rect(0, by, bx, bh, 15);
    metalio_panel_fill_rect(bx + bw, by, pw_ - bx - bw, bh, 15);
    if (fx > 0) metalio_panel_fill_rect(bx, by, bw, bh, ui::kRule);
    metalio_panel_fill_rect(x, y, w, h, gray);
}

void LuaCanvas::Fill(int x, int y, int w, int h, uint8_t gray) {
    if (w <= 0 || h <= 0) return;
    // Clipped to the app's screen, so nothing reaches the margins.
    const int x0 = std::max(x, 0), y0 = std::max(y, 0);
    const int x1 = std::min(x + w, vw_), y1 = std::min(y + h, vh_);
    if (x1 <= x0 || y1 <= y0) return;
    dirty_ = true;
    const int px0 = PX(static_cast<float>(x0)), py0 = PY(static_cast<float>(y0));
    metalio_panel_fill_rect(px0, py0, PX(static_cast<float>(x1)) - px0, PY(static_cast<float>(y1)) - py0, gray);
}

void LuaCanvas::Frame(int x, int y, int w, int h, int t, uint8_t gray) {
    if (w <= 0 || h <= 0) return;
    t = std::max(1, std::min({t, w / 2 + 1, h / 2 + 1}));
    Fill(x, y, w, t, gray);
    Fill(x, y + h - t, w, t, gray);
    Fill(x, y + t, t, h - 2 * t, gray);
    Fill(x + w - t, y + t, t, h - 2 * t, gray);
}

void LuaCanvas::Pixel(int x, int y, uint8_t gray) { Fill(x, y, 1, 1, gray); }

void LuaCanvas::Line(int x0, int y0, int x1, int y1, int t, uint8_t gray) {
    t = std::max(1, t);
    if (y0 == y1 || x0 == x1) { // straight: exact rectangles, centred on the line like CrossPoint's
        const int lo = t / 2;
        if (y0 == y1) Fill(std::min(x0, x1), y0 - lo, std::abs(x1 - x0) + 1, t, gray);
        else Fill(x0 - lo, std::min(y0, y1), t, std::abs(y1 - y0) + 1, gray);
        return;
    }
    dirty_ = true;
    uint8_t paper;
    Paper(gray, &paper);
    const float k = s_;
    ui::Shape(0, 0, 1, 1, std::max(1.0f, t * k))
        .Line(PX(x0 + 0.5f), PY(y0 + 0.5f), PX(x1 + 0.5f), PY(y1 + 0.5f))
        .Draw(gray, paper);
}

void LuaCanvas::RoundRect(int x, int y, int w, int h, int r, bool fill, int t, uint8_t gray) {
    if (w <= 0 || h <= 0) return;
    dirty_ = true;
    uint8_t paper;
    Paper(gray, &paper);
    const int px = PX(static_cast<float>(x)), py = PY(static_cast<float>(y));
    const ui::Rect box{px, py, PX(static_cast<float>(x + w)) - px, PY(static_cast<float>(y + h)) - py};
    const int pr = static_cast<int>(r * s_ + 0.5f);
    if (fill) {
        ui::RoundFill(box, pr, gray, paper);
        return;
    }
    // An outline: the ring only, what is inside stays as it is.
    const int pt = std::max(1, static_cast<int>(t * s_ + 0.5f));
    const int rr = std::min({pr, box.w / 2, box.h / 2});
    if (rr <= 0) {
        Frame(x, y, w, h, t, gray);
        return;
    }
    // The corners first: the straight sides then cover the arcs' soft ends.
    const float half = pt / 2.0f;
    ui::Shape sh(0, 0, 1, 1, static_cast<float>(pt));
    sh.Arc(box.x + rr, box.y + rr, rr - half, 180, 270)
        .Arc(box.Right() - rr, box.y + rr, rr - half, 270, 360)
        .Arc(box.Right() - rr, box.Bottom() - rr, rr - half, 0, 90)
        .Arc(box.x + rr, box.Bottom() - rr, rr - half, 90, 180)
        .Draw(gray, paper);
    metalio_panel_fill_rect(box.x + rr, box.y, box.w - 2 * rr, pt, gray);
    metalio_panel_fill_rect(box.x + rr, box.Bottom() - pt, box.w - 2 * rr, pt, gray);
    metalio_panel_fill_rect(box.x, box.y + rr, pt, box.h - 2 * rr, gray);
    metalio_panel_fill_rect(box.Right() - pt, box.y + rr, pt, box.h - 2 * rr, gray);
}

void LuaCanvas::Circle(int cx, int cy, int r, bool fill, int t, uint8_t gray) {
    if (r <= 0) return;
    dirty_ = true;
    uint8_t paper;
    Paper(gray, &paper);
    // CrossPoint draws a circle as the rounded square (cx - r, cy - r, 2r, 2r).
    const float pcx = PX(static_cast<float>(cx)), pcy = PY(static_cast<float>(cy));
    const float pr = r * s_;
    if (fill) {
        ui::Shape(0, 0, 1, 1, 1).Dot(pcx, pcy, pr).Draw(gray, paper);
    } else {
        const float pt = std::max(1.0f, t * s_);
        ui::Shape(0, 0, 1, 1, pt).Circle(pcx, pcy, pr - pt / 2).Draw(gray, paper);
    }
}

void LuaCanvas::Polygon(const std::vector<float>& xy, uint8_t gray) {
    if (xy.size() < 6) return;
    dirty_ = true;
    uint8_t paper;
    Paper(gray, &paper);
    // Scanline fill in panel pixels (any polygon; ui::Shape takes initializer lists only).
    std::vector<float> p(xy.size());
    float y0 = 1e9f, y1 = -1e9f;
    for (size_t i = 0; i + 1 < xy.size(); i += 2) {
        p[i] = ox_ + xy[i] * s_;
        p[i + 1] = oy_ + xy[i + 1] * s_;
        y0 = std::min(y0, p[i + 1]);
        y1 = std::max(y1, p[i + 1]);
    }
    const size_t n = p.size() / 2;
    std::vector<float> xs;
    for (int y = static_cast<int>(std::floor(y0)); y <= static_cast<int>(std::ceil(y1)); ++y) {
        const float sy = y + 0.5f;
        xs.clear();
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const float ay = p[2 * i + 1], by = p[2 * j + 1];
            if ((ay <= sy && by > sy) || (by <= sy && ay > sy)) {
                const float ax = p[2 * i], bx = p[2 * j];
                xs.push_back(ax + (sy - ay) * (bx - ax) / (by - ay));
            }
        }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int a = static_cast<int>(std::floor(xs[k] + 0.5f)), b = static_cast<int>(std::floor(xs[k + 1] + 0.5f));
            if (b > a) metalio_panel_fill_rect(a, y, b - a, 1, gray);
        }
    }
}

void LuaCanvas::Triangle(int x0, int y0, int x1, int y1, int x2, int y2, bool fill, int t, uint8_t gray) {
    if (fill) {
        Polygon({x0 + 0.5f, y0 + 0.5f, x1 + 0.5f, y1 + 0.5f, x2 + 0.5f, y2 + 0.5f}, gray);
        return;
    }
    Line(x0, y0, x1, y1, t, gray);
    Line(x1, y1, x2, y2, t, gray);
    Line(x2, y2, x0, y0, t, gray);
}

void LuaCanvas::Invert(int x, int y, int w, int h) {
    const int x0 = std::max(x, 0), y0 = std::max(y, 0);
    const int x1 = std::min(x + w, vw_), y1 = std::min(y + h, vh_);
    if (x1 <= x0 || y1 <= y0) return;
    dirty_ = true;
    const int px0 = PX(static_cast<float>(x0)), py0 = PY(static_cast<float>(y0));
    const int px1 = PX(static_cast<float>(x1)), py1 = PY(static_cast<float>(y1));
    for (int py = py0; py < py1; ++py) {
        for (int px = px0; px < px1; ++px) metalio_panel_pixel(px, py, 15 - metalio_panel_get_pixel(px, py));
    }
}

void LuaCanvas::Bitmap(int x, int y, int w, int h, const uint8_t* bits, uint8_t gray) {
    const int stride = (w + 7) / 8;
    for (int r = 0; r < h; ++r) {
        // Runs of drawn pixels as one rectangle each (fewer, larger fills when scaled).
        int c = 0;
        while (c < w) {
            const bool on = ((bits[r * stride + c / 8] >> (7 - c % 8)) & 1) == 0;
            if (!on) {
                ++c;
                continue;
            }
            int e = c + 1;
            while (e < w && ((bits[r * stride + e / 8] >> (7 - e % 8)) & 1) == 0) ++e;
            Fill(x + c, y + r, e - c, 1, gray);
            c = e;
        }
    }
}

// ---- Text ----

TextPage* LuaCanvas::FaceOf(const EpdFontData* data) {
    for (auto& [d, face] : faces_) {
        if (d == data) return face.get();
    }
    faces_.emplace_back(data, std::make_unique<TextPage>(data));
    return faces_.back().second.get();
}

namespace {

// The inkdesk font nearest to `panel_h` pixels a line, in `style` (0..3) of a family.
const EpdFontData* Nearest(int family, float panel_h, int style) {
    const EpdFontData* best = nullptr;
    float best_d = 1e9f;
    auto consider = [&](const EpdFontData* f) {
        if (f == nullptr) return;
        const float d = std::fabs(f->advanceY - panel_h);
        if (d < best_d) {
            best_d = d;
            best = f;
        }
    };
    for (int size = 12; size <= 20; size += 2) consider(StyleOf(ReaderFonts(family, size), style));
    if (family == 1 && style == 0) consider(UiFontOf(UiSize::kCaption)); // Lexend 10
    if (style == 1) consider(UiFontOf(UiSize::kHuge));                    // Lexend 22 bold
    return best;
}

} // namespace

LuaCanvas::Font LuaCanvas::FontFor(const std::string& name, int style) {
    bool serif = false;
    const int lh = AppLineHeight(name, &serif);
    Font f;
    const EpdFontData* data = Nearest(serif ? 0 : 1, lh * s_, style & 3);
    f.face = FaceOf(data);
    f.line_h = std::max(1, static_cast<int>(data->advanceY / s_ + 0.5f));
    f.ascender = std::max(1, static_cast<int>(data->ascender / s_ + 0.5f));
    return f;
}

LuaCanvas::Font LuaCanvas::FontForSize(int size, int style) {
    Font f;
    const EpdFontData* data = Nearest(1, AppLineHeightOfSize(size) * s_, style & 3);
    f.face = FaceOf(data);
    f.line_h = std::max(1, static_cast<int>(data->advanceY / s_ + 0.5f));
    f.ascender = std::max(1, static_cast<int>(data->ascender / s_ + 0.5f));
    return f;
}

int LuaCanvas::Text(const Font& f, int x, int y, const std::string& s, uint8_t gray) {
    if (!f.face || s.empty()) return 0;
    dirty_ = true;
    uint8_t paper;
    Paper(gray, &paper);
    f.face->SetInk(gray, paper);
    const int baseline = PY(static_cast<float>(y)) + f.face->Ascender();
    const int w = f.face->DrawLine(s.c_str(), PX(static_cast<float>(x)), baseline);
    f.face->SetInk(0, 15);
    return static_cast<int>(w / s_ + 0.5f);
}

int LuaCanvas::TextWidth(const Font& f, const std::string& s) {
    if (!f.face || s.empty()) return 0;
    return static_cast<int>(f.face->MeasureLine(s.c_str()) / s_ + 0.5f);
}

std::vector<std::string> LuaCanvas::Wrap(const Font& f, const std::string& s, int max_w, int max_lines) {
    std::vector<std::string> lines;
    if (!f.face) return lines;
    const int limit = max_lines > 0 ? max_lines : 1000;
    size_t pos = 0;
    while (pos <= s.size() && static_cast<int>(lines.size()) < limit) {
        size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) nl = s.size();
        const std::string para = s.substr(pos, nl - pos);
        pos = nl + 1;
        // Words of the paragraph onto lines.
        std::string line;
        size_t i = 0;
        bool any = false;
        while (i <= para.size()) {
            size_t sp = para.find(' ', i);
            if (sp == std::string::npos) sp = para.size();
            const std::string word = para.substr(i, sp - i);
            i = sp + 1;
            if (word.empty() && sp == para.size()) break;
            const std::string tryline = line.empty() ? word : line + " " + word;
            if (line.empty() || TextWidth(f, tryline) <= max_w) {
                line = tryline;
            } else {
                lines.push_back(line);
                any = true;
                if (static_cast<int>(lines.size()) >= limit) return lines;
                line = word;
            }
        }
        if (!line.empty() || !any) lines.push_back(line);
        if (nl >= s.size()) break;
    }
    return lines;
}

// ---- Header and popup, drawn like the readers' theme (in app coordinates) ----

void LuaCanvas::Header(const std::string& title, const std::string& right, int battery) {
    const int top = 5, h = 70; // CrossPoint's metrics: top padding 5, header 70
    Fill(0, 0, vw_, top + h, 15);
    const Font big = FontFor("ui12", 1), small = FontFor("small", 0);
    int right_w = 0;
    // The battery: a small outline with the level filled, at the right.
    const int bw = 30, bh = 14, bx = vw_ - 20 - bw, by = top + 12;
    Frame(bx, by, bw, bh, 2, 0);
    Fill(bx + bw, by + 4, 3, bh - 8, 0);
    const int level = std::clamp(battery, 0, 100);
    Fill(bx + 3, by + 3, (bw - 6) * level / 100, bh - 6, 0);
    right_w = bw + 24;
    if (!right.empty()) {
        const int w = TextWidth(small, right);
        Text(small, vw_ - 20 - w, top + 40, right, 5);
    }
    std::string t = title;
    while (!t.empty() && TextWidth(big, t) > vw_ - 40 - right_w) {
        // Cut whole UTF-8 characters.
        size_t cut = t.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(t[cut]) & 0xC0) == 0x80) --cut;
        t.resize(cut);
    }
    Text(big, 20, top + 16, t, 0);
    Fill(20, top + h - 3, vw_ - 40, 2, 0);
}

void LuaCanvas::Popup(const std::string& message) {
    const Font f = FontFor("ui12", 1);
    const int max_w = vw_ - 120;
    const auto lines = Wrap(f, message, max_w, 6);
    int w = 0;
    for (const auto& l : lines) w = std::max(w, TextWidth(f, l));
    const int bw = w + 60, bh = static_cast<int>(lines.size()) * f.line_h + 50;
    const int x = (vw_ - bw) / 2, y = (vh_ - bh) / 2;
    RoundRect(x, y, bw, bh, 10, true, 1, 15);
    RoundRect(x, y, bw, bh, 10, false, 3, 0);
    int ty = y + 25;
    for (const auto& l : lines) {
        Text(f, (vw_ - TextWidth(f, l)) / 2, ty, l, 0);
        ty += f.line_h;
    }
}
