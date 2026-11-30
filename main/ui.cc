#include "ui.h"

#include "battery_icon.h"
#include "metalio_rtc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <memory>

namespace ui {

namespace {

constexpr int kSizes = static_cast<int>(UiSize::kClock) + 1;

uint8_t Mix(uint8_t ink, uint8_t paper, float cov) {
    const float v = paper + (static_cast<float>(ink) - paper) * cov;
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(v)), 0, 15));
}

float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

float SegmentDistance(float px, float py, float x0, float y0, float x1, float y1) {
    const float dx = x1 - x0, dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;
    float t = len2 > 0 ? ((px - x0) * dx + (py - y0) * dy) / len2 : 0;
    t = Clamp01(t);
    const float cx = x0 + t * dx - px, cy = y0 + t * dy - py;
    return std::sqrt(cx * cx + cy * cy);
}

std::string g_wifi;

} // namespace

// ---- Text -------------------------------------------------------------------

TextPage& Face(UiSize size) {
    static std::unique_ptr<TextPage> faces[kSizes];
    auto& f = faces[static_cast<int>(size)];
    if (!f) f = std::make_unique<TextPage>(UiFontOf(size));
    return *f;
}

int Width(UiSize size, const std::string& s) { return Face(size).MeasureLine(s.c_str()); }
int Ascender(UiSize size) { return Face(size).Ascender(); }
int LineHeight(UiSize size) { return Face(size).LineHeight(); }

int Text(UiSize size, const std::string& s, int x, int baseline, uint8_t ink, uint8_t paper, int max_w) {
    TextPage& f = Face(size);
    const std::string fit = max_w > 0 ? EllipsizeLine(f, s, max_w) : s;
    f.SetInk(ink, paper);
    const int w = f.DrawLine(fit.c_str(), x, baseline);
    f.SetInk(kBlack, kWhite);
    return w;
}

int TextRight(UiSize size, const std::string& s, int right, int baseline, uint8_t ink, uint8_t paper) {
    return Text(size, s, right - Width(size, s), baseline, ink, paper);
}

int TextCenter(UiSize size, const std::string& s, int cx, int baseline, uint8_t ink, uint8_t paper, int max_w) {
    const std::string fit = max_w > 0 ? EllipsizeLine(Face(size), s, max_w) : s;
    return Text(size, fit, cx - Width(size, fit) / 2, baseline, ink, paper);
}

int TextMiddle(UiSize size, const std::string& s, const Rect& r, bool center, uint8_t ink, uint8_t paper) {
    const int baseline = r.y + (r.h + Ascender(size) * 3 / 4) / 2;
    if (center) return TextCenter(size, s, r.CenterX(), baseline, ink, paper, r.w - 8);
    return Text(size, s, r.x, baseline, ink, paper, r.w);
}

std::vector<std::string> Wrap(UiSize size, const std::string& s, int max_w, int max_lines) {
    std::vector<std::string> words;
    for (size_t i = 0; i < s.size();) {
        size_t sp = s.find(' ', i);
        if (sp == std::string::npos) sp = s.size();
        if (sp > i) words.push_back(s.substr(i, sp - i));
        i = sp + 1;
    }
    std::vector<std::string> lines;
    size_t w = 0;
    while (w < words.size() && static_cast<int>(lines.size()) < max_lines) {
        std::string line = words[w++];
        while (w < words.size() && Width(size, line + " " + words[w]) <= max_w) line += " " + words[w++];
        if (static_cast<int>(lines.size()) == max_lines - 1) {
            while (w < words.size()) line += " " + words[w++]; // the rest, cut with "…"
        }
        if (Width(size, line) > max_w) line = EllipsizeLine(Face(size), line, max_w);
        lines.push_back(line);
    }
    return lines;
}

// ---- Shapes -----------------------------------------------------------------

void Fill(const Rect& r, uint8_t gray) {
    if (r.w > 0 && r.h > 0) metalio_panel_fill_rect(r.x, r.y, r.w, r.h, gray);
}

void Frame(const Rect& r, int t, uint8_t gray) {
    Fill({r.x, r.y, r.w, t}, gray);
    Fill({r.x, r.Bottom() - t, r.w, t}, gray);
    Fill({r.x, r.y, t, r.h}, gray);
    Fill({r.Right() - t, r.y, t, r.h}, gray);
}

void HLine(int x, int y, int w, int t, uint8_t gray) { Fill({x, y, w, t}, gray); }

void RoundFill(const Rect& r, int radius, uint8_t gray, uint8_t paper) {
    radius = std::min({radius, r.w / 2, r.h / 2});
    if (radius <= 0) {
        Fill(r, gray);
        return;
    }
    Fill({r.x + radius, r.y, r.w - 2 * radius, r.h}, gray);
    Fill({r.x, r.y + radius, radius, r.h - 2 * radius}, gray);
    Fill({r.Right() - radius, r.y + radius, radius, r.h - 2 * radius}, gray);
    // Corners: coverage of each pixel by the quarter disc.
    const float rf = static_cast<float>(radius);
    for (int corner = 0; corner < 4; ++corner) {
        const int ox = corner & 1 ? r.Right() - radius : r.x;
        const int oy = corner & 2 ? r.Bottom() - radius : r.y;
        const float cx = corner & 1 ? static_cast<float>(ox) : static_cast<float>(ox + radius);
        const float cy = corner & 2 ? static_cast<float>(oy) : static_cast<float>(oy + radius);
        for (int y = oy; y < oy + radius; ++y) {
            for (int x = ox; x < ox + radius; ++x) {
                const float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
                const float cov = Clamp01(rf + 0.5f - std::sqrt(dx * dx + dy * dy));
                if (cov > 0.02f) metalio_panel_pixel(x, y, Mix(gray, paper, cov));
            }
        }
    }
}

void RoundFrame(const Rect& r, int radius, int t, uint8_t gray, uint8_t inside, uint8_t paper) {
    RoundFill(r, radius, gray, paper);
    RoundFill(r.Inset(t), std::max(0, radius - t), inside, gray);
}

void Disc(int cx, int cy, int r, uint8_t gray, uint8_t paper) {
    Shape(static_cast<float>(cx - r - 1), static_cast<float>(cy - r - 1), static_cast<float>(2 * r + 2),
          static_cast<float>(2 * r + 2))
        .Dot(r + 1.0f, r + 1.0f, static_cast<float>(r))
        .Draw(gray, paper);
}

void Ring(int cx, int cy, int r, int t, uint8_t gray, uint8_t paper) {
    const float size = 2.0f * r + 2.0f * t;
    Shape(cx - size / 2, cy - size / 2, size, size, static_cast<float>(t)).Circle(size / 2, size / 2, r - t / 2.0f).Draw(gray, paper);
}

Shape::Shape(float x, float y, float size, float units, float stroke_px)
    : x_(x), y_(y), k_(size / units), half_(stroke_px / 2) {}

void Shape::Grow(float x0, float y0, float x1, float y1) {
    bx0_ = std::min(bx0_, x0);
    by0_ = std::min(by0_, y0);
    bx1_ = std::max(bx1_, x1);
    by1_ = std::max(by1_, y1);
}

Shape& Shape::Line(float x0, float y0, float x1, float y1) {
    Part p{0, X(x0), Y(y0), X(x1), Y(y1), 0, {}};
    Grow(std::min(p.a, p.c) - half_ - 1, std::min(p.b, p.d) - half_ - 1, std::max(p.a, p.c) + half_ + 1,
         std::max(p.b, p.d) + half_ + 1);
    parts_.push_back(std::move(p));
    return *this;
}

Shape& Shape::Poly(std::initializer_list<float> xy, bool closed) {
    const std::vector<float> v(xy);
    for (size_t i = 0; i + 3 < v.size(); i += 2) Line(v[i], v[i + 1], v[i + 2], v[i + 3]);
    if (closed && v.size() >= 4) Line(v[v.size() - 2], v[v.size() - 1], v[0], v[1]);
    return *this;
}

Shape& Shape::Circle(float cx, float cy, float r) {
    Part p{1, X(cx), Y(cy), r * k_, 0, 0, {}};
    Grow(p.a - p.c - half_ - 1, p.b - p.c - half_ - 1, p.a + p.c + half_ + 1, p.b + p.c + half_ + 1);
    parts_.push_back(std::move(p));
    return *this;
}

Shape& Shape::Arc(float cx, float cy, float r, float from_deg, float to_deg) {
    Part p{2, X(cx), Y(cy), r * k_, from_deg, to_deg, {}};
    Grow(p.a - p.c - half_ - 1, p.b - p.c - half_ - 1, p.a + p.c + half_ + 1, p.b + p.c + half_ + 1);
    parts_.push_back(std::move(p));
    return *this;
}

Shape& Shape::Dot(float cx, float cy, float r) {
    Part p{3, X(cx), Y(cy), r * k_, 0, 0, {}};
    Grow(p.a - p.c - 1, p.b - p.c - 1, p.a + p.c + 1, p.b + p.c + 1);
    parts_.push_back(std::move(p));
    return *this;
}

Shape& Shape::FillPoly(std::initializer_list<float> xy) {
    Part p{4, 0, 0, 0, 0, 0, {}};
    const std::vector<float> v(xy);
    for (size_t i = 0; i + 1 < v.size(); i += 2) {
        p.pts.push_back(X(v[i]));
        p.pts.push_back(Y(v[i + 1]));
        Grow(p.pts[p.pts.size() - 2] - 1, p.pts.back() - 1, p.pts[p.pts.size() - 2] + 1, p.pts.back() + 1);
    }
    parts_.push_back(std::move(p));
    return *this;
}

Shape& Shape::Crescent(float cx, float cy, float r, float cut_x, float cut_y, float cut_r) {
    Part p{5, X(cx), Y(cy), r * k_, X(cut_x), Y(cut_y), {cut_r * k_}};
    Grow(p.a - p.c - 1, p.b - p.c - 1, p.a + p.c + 1, p.b + p.c + 1);
    parts_.push_back(std::move(p));
    return *this;
}

float Shape::Coverage(const Part& p, float px, float py) const {
    switch (p.kind) {
    case 5: { // inside the disc, outside the cut
        const float in = Clamp01(p.c + 0.5f - std::hypot(px - p.a, py - p.b));
        const float out = Clamp01(std::hypot(px - p.d, py - p.e) - p.pts[0] + 0.5f);
        return std::min(in, out);
    }
    case 0:
        return Clamp01(half_ + 0.5f - SegmentDistance(px, py, p.a, p.b, p.c, p.d));
    case 1: {
        const float d = std::fabs(std::hypot(px - p.a, py - p.b) - p.c);
        return Clamp01(half_ + 0.5f - d);
    }
    case 2: {
        float ang = std::atan2(py - p.b, px - p.a) * 180.0f / 3.14159265f;
        if (ang < 0) ang += 360;
        const float rel = std::fmod(ang - p.d + 720.0f, 360.0f);
        float d;
        if (rel <= p.e - p.d) {
            d = std::fabs(std::hypot(px - p.a, py - p.b) - p.c);
        } else {
            const float a0 = p.d * 3.14159265f / 180, a1 = p.e * 3.14159265f / 180;
            d = std::min(std::hypot(px - (p.a + p.c * std::cos(a0)), py - (p.b + p.c * std::sin(a0))),
                         std::hypot(px - (p.a + p.c * std::cos(a1)), py - (p.b + p.c * std::sin(a1))));
        }
        return Clamp01(half_ + 0.5f - d);
    }
    case 3:
        return Clamp01(p.c + 0.5f - std::hypot(px - p.a, py - p.b));
    case 4: {
        const std::vector<float>& v = p.pts;
        const size_t n = v.size() / 2;
        bool inside = false;
        float d = 1e9f;
        for (size_t i = 0, j = n - 1; i < n; j = i++) {
            const float xi = v[2 * i], yi = v[2 * i + 1], xj = v[2 * j], yj = v[2 * j + 1];
            if ((yi > py) != (yj > py) && px < (xj - xi) * (py - yi) / (yj - yi) + xi) inside = !inside;
            d = std::min(d, SegmentDistance(px, py, xi, yi, xj, yj));
        }
        return inside ? Clamp01(0.5f + d) : Clamp01(0.5f - d);
    }
    }
    return 0;
}

void Shape::Draw(uint8_t ink, uint8_t paper) const {
    const int x0 = std::max(0, static_cast<int>(std::floor(bx0_)));
    const int y0 = std::max(0, static_cast<int>(std::floor(by0_)));
    // The canvas may be turned (Desk's landscape face): the panel clips.
    const int x1 = std::min(metalio_panel_width(), static_cast<int>(std::ceil(bx1_)));
    const int y1 = std::min(metalio_panel_height(), static_cast<int>(std::ceil(by1_)));
    // Row by row, only the pixels near some part are weighed, and those deep inside a
    // filled one are inked without weighing: the same pixels as weighing the whole
    // box (a long diagonal or a big disc of an app used to cost a sqrt per pixel of
    // its box, a large part of a frame).
    std::vector<Span> may, solid;
    for (int y = y0; y < y1; ++y) {
        const float py = y + 0.5f;
        may.clear();
        solid.clear();
        for (const Part& p : parts_) RowSpans(p, py, &may, &solid);
        if (may.empty()) continue;
        std::sort(may.begin(), may.end());
        std::sort(solid.begin(), solid.end());
        size_t si = 0;
        int done = x0; // pixels left of this are drawn (merged spans overlap)
        for (const Span& s : may) {
            const int from = std::max({s.first, done, x0});
            const int to = std::min(s.second, x1 - 1);
            for (int x = from; x <= to; ++x) {
                while (si < solid.size() && solid[si].second < x) ++si;
                if (si < solid.size() && solid[si].first <= x) {
                    metalio_panel_pixel(x, y, ink); // Mix(ink, paper, 1)
                    continue;
                }
                float cov = 0;
                for (const Part& p : parts_) {
                    cov = std::max(cov, Coverage(p, x + 0.5f, py));
                    if (cov >= 1) break;
                }
                if (cov > 0.02f) metalio_panel_pixel(x, y, Mix(ink, paper, cov));
            }
            done = std::max(done, to + 1);
        }
    }
}

void Shape::RowSpans(const Part& p, float py, std::vector<Span>* may, std::vector<Span>* solid) const {
    // A pixel x is weighed at its centre x + 0.5; a span [cx - w, cx + w] of centres is
    // taken a pixel wider each side, so rounding never drops one.
    auto add = [](std::vector<Span>* v, float cx_lo, float cx_hi) {
        v->emplace_back(static_cast<int>(std::floor(cx_lo - 0.5f)) - 1, static_cast<int>(std::ceil(cx_hi - 0.5f)) + 1);
    };
    auto disc = [&](float cx, float cy, float r_out, float r_in) { // the ring r_in..r_out (r_in <= 0: the disc)
        const float dy = py - cy;
        if (std::fabs(dy) > r_out) return;
        const float wo = std::sqrt(r_out * r_out - dy * dy);
        if (r_in > 0 && std::fabs(dy) < r_in) {
            const float wi = std::sqrt(r_in * r_in - dy * dy);
            add(may, cx - wo, cx - wi);
            add(may, cx + wi, cx + wo);
        } else {
            add(may, cx - wo, cx + wo);
        }
    };
    const float reach = half_ + 0.5f; // a stroke's coverage is 0 farther than this from its path
    switch (p.kind) {
    case 0: { // within `reach` of the segment: its points with |y - py| <= reach, widened by reach
        const float dy = p.d - p.b;
        float t0 = 0, t1 = 1;
        if (dy == 0) {
            if (std::fabs(p.b - py) > reach) return;
        } else {
            t0 = (py - reach - p.b) / dy;
            t1 = (py + reach - p.b) / dy;
            if (t0 > t1) std::swap(t0, t1);
            t0 = std::max(t0, 0.0f);
            t1 = std::min(t1, 1.0f);
            if (t0 > t1) return;
        }
        const float xa = p.a + t0 * (p.c - p.a), xb = p.a + t1 * (p.c - p.a);
        add(may, std::min(xa, xb) - reach, std::max(xa, xb) + reach);
        return;
    }
    case 1: // ring, and an arc (its ends lie on the circle, so it is inside the ring)
    case 2:
        disc(p.a, p.b, p.c + reach, p.c - reach);
        return;
    case 3: { // disc: coverage r + 0.5 - distance
        disc(p.a, p.b, p.c + 0.5f, 0);
        const float r_in = p.c - 0.5f - 0.01f; // coverage >= 1 with a margin for rounding
        const float dy = py - p.b;
        if (r_in > 0 && std::fabs(dy) < r_in) {
            const float w = std::sqrt(r_in * r_in - dy * dy);
            // Pixels whose centres are inside, not one more.
            const int lo = static_cast<int>(std::ceil(p.a - w - 0.5f));
            const int hi = static_cast<int>(std::floor(p.a + w - 0.5f));
            if (hi >= lo) solid->emplace_back(lo, hi);
        }
        return;
    }
    case 4: { // polygon: its box, half a pixel round
        float lx = 1e9f, hx = -1e9f, ly = 1e9f, hy = -1e9f;
        for (size_t i = 0; i + 1 < p.pts.size(); i += 2) {
            lx = std::min(lx, p.pts[i]);
            hx = std::max(hx, p.pts[i]);
            ly = std::min(ly, p.pts[i + 1]);
            hy = std::max(hy, p.pts[i + 1]);
        }
        if (py < ly - 0.5f || py > hy + 0.5f) return;
        add(may, lx - 0.5f, hx + 0.5f);
        return;
    }
    case 5: // crescent: inside its disc
        disc(p.a, p.b, p.c + 0.5f, 0);
        return;
    default: // unknown: the whole row, as before
        may->emplace_back(static_cast<int>(std::floor(bx0_)), static_cast<int>(std::ceil(bx1_)));
        return;
    }
}

// ---- Icons ------------------------------------------------------------------

namespace {

// A cloud outline in the 24 box, shifted by dy (rain and snow sit under it).
void Cloud(Shape& s, float dy) {
    s.Line(6.5f, 18 + dy, 17.5f, 18 + dy)
        .Arc(17.5f, 14 + dy, 4, 270, 450)
        .Arc(12, 11.5f + dy, 5.5f, 185, 345)
        .Arc(6.5f, 14.5f + dy, 3.5f, 90, 270);
}

} // namespace

void DrawIcon(Icon icon, int x, int y, int size, uint8_t ink, uint8_t paper) {
    const float stroke = std::max(2.0f, size / 13.0f);
    Shape s(static_cast<float>(x), static_cast<float>(y), static_cast<float>(size), 24, stroke);
    switch (icon) {
    case Icon::kToday:
        s.Circle(12, 12, 9).Poly({12, 7, 12, 12, 15.5f, 15});
        break;
    case Icon::kLibrary:
        s.Poly({4, 4, 9, 4, 9, 20, 4, 20}, true).Poly({10, 4, 15, 4, 15, 20, 10, 20}, true).Poly({16, 5, 20, 6, 17, 20, 13, 19}, true);
        break;
    case Icon::kExplore:
        s.Circle(12, 12, 9).FillPoly({16, 8, 13.4f, 13.4f, 8, 16, 10.6f, 10.6f});
        break;
    case Icon::kSettings:
        // A cog: hub, wheel and eight teeth.
        s.Circle(12, 12, 2.8f).Circle(12, 12, 6.6f);
        for (int i = 0; i < 8; ++i) {
            const float a = (i + 0.5f) * 3.14159265f / 4;
            s.Line(12 + 6.6f * std::cos(a), 12 + 6.6f * std::sin(a), 12 + 9.8f * std::cos(a), 12 + 9.8f * std::sin(a));
        }
        break;
    case Icon::kStats:
        s.Line(5, 20, 5, 13).Line(10, 20, 10, 7).Line(15, 20, 15, 11).Line(20, 20, 20, 4);
        break;
    case Icon::kSearch:
        s.Circle(10.5f, 10.5f, 6.5f).Line(15.5f, 15.5f, 20.5f, 20.5f);
        break;
    case Icon::kBack:
        s.Poly({15, 5, 8, 12, 15, 19});
        break;
    case Icon::kNext:
        s.Poly({9, 5, 16, 12, 9, 19});
        break;
    case Icon::kWifi:
        s.Arc(12, 19, 4.5f, 225, 315).Arc(12, 19, 9, 225, 315).Arc(12, 19, 13.5f, 225, 315).Dot(12, 19, 1.8f);
        break;
    case Icon::kSync:
        s.Arc(12, 12, 7.5f, 200, 340).Poly({16, 6.8f, 19.1f, 9.4f, 21.6f, 6.2f});
        s.Arc(12, 12, 7.5f, 20, 160).Poly({8, 17.2f, 4.9f, 14.6f, 2.4f, 17.8f});
        break;
    case Icon::kRefresh:
        s.Arc(12, 12, 7.5f, 40, 340).Poly({16, 6.8f, 19.1f, 9.4f, 21.6f, 6.2f});
        break;
    case Icon::kUsb:
        s.Line(12, 4, 12, 18).Dot(12, 19.5f, 2.2f).Poly({12, 13, 7, 10, 7, 7.5f}).Poly({12, 11, 17, 8, 17, 6});
        s.Dot(7, 6.5f, 1.6f).FillPoly({16, 4.5f, 18, 4.5f, 18, 6.5f, 16, 6.5f}).FillPoly({10, 5, 12, 2, 14, 5});
        break;
    case Icon::kSleep:
    case Icon::kMoon:
        s.Crescent(11, 13, 8.5f, 16.5f, 8.5f, 7);
        break;
    case Icon::kRead:
        s.Poly({2, 5, 8.5f, 5, 12, 7.5f, 12, 20, 8.5f, 18, 2, 18}, true).Poly({12, 7.5f, 15.5f, 5, 22, 5, 22, 18, 15.5f, 18, 12, 20});
        break;
    case Icon::kCheck:
        s.Poly({5, 12.5f, 10, 17, 19, 7});
        break;
    case Icon::kTrash:
        s.Line(4, 6, 20, 6).Poly({9, 6, 9, 3.5f, 15, 3.5f, 15, 6}).Poly({6, 6, 7, 21, 17, 21, 18, 6}).Line(10, 10, 10, 17).Line(14, 10, 14, 17);
        break;
    case Icon::kInfo:
        s.Circle(12, 12, 9).Line(12, 11, 12, 17).Dot(12, 7.5f, 1.4f);
        break;
    case Icon::kLight:
        s.Arc(12, 9.5f, 6, 140, 400).Line(9.5f, 15, 9.5f, 18).Line(14.5f, 15, 14.5f, 18).Line(9.5f, 18, 14.5f, 18).Line(10.5f, 21, 13.5f, 21);
        break;
    case Icon::kVolume:
        s.FillPoly({3, 9, 7, 9, 12, 4.5f, 12, 19.5f, 7, 15, 3, 15}).Arc(13, 12, 4, 300, 420).Arc(13, 12, 8, 300, 420);
        break;
    case Icon::kVolumeOff:
        s.FillPoly({3, 9, 7, 9, 12, 4.5f, 12, 19.5f, 7, 15, 3, 15}).Line(16, 9, 21, 15).Line(21, 9, 16, 15);
        break;
    case Icon::kPlay:
        s.FillPoly({7, 4, 20, 12, 7, 20});
        break;
    case Icon::kPause:
        s.FillPoly({6, 4, 10, 4, 10, 20, 6, 20}).FillPoly({14, 4, 18, 4, 18, 20, 14, 20});
        break;
    case Icon::kSkip:
        s.FillPoly({5, 5, 15, 12, 5, 19}).Line(18, 5, 18, 19);
        break;
    case Icon::kStop:
        s.FillPoly({6, 6, 18, 6, 18, 18, 6, 18});
        break;
    case Icon::kCalendar:
        s.Poly({3, 5, 21, 5, 21, 21, 3, 21}, true).Line(3, 10, 21, 10).Line(8, 3, 8, 7).Line(16, 3, 16, 7);
        break;
    case Icon::kComputer:
        s.Poly({3, 4, 21, 4, 21, 16, 3, 16}, true).Line(8, 20, 16, 20).Line(12, 16, 12, 20);
        break;
    case Icon::kTimer:
        s.Circle(12, 13.5f, 8).Line(12, 13.5f, 12, 9).Line(9.5f, 2.5f, 14.5f, 2.5f);
        break;
    case Icon::kSun:
        s.Circle(12, 12, 4);
        for (int i = 0; i < 8; ++i) {
            const float a = i * 3.14159265f / 4;
            s.Line(12 + 6.5f * std::cos(a), 12 + 6.5f * std::sin(a), 12 + 9.5f * std::cos(a), 12 + 9.5f * std::sin(a));
        }
        break;
    case Icon::kPartly: {
        Shape sun(static_cast<float>(x), static_cast<float>(y), static_cast<float>(size), 24, stroke);
        sun.Circle(8.5f, 8.5f, 3.5f).Line(8.5f, 1.5f, 8.5f, 3.2f).Line(1.5f, 8.5f, 3.2f, 8.5f).Line(3.5f, 3.5f, 4.7f, 4.7f).Line(13.5f, 3.5f, 12.3f, 4.7f);
        sun.Draw(ink, paper);
        // The cloud in front hides part of the sun.
        Shape(static_cast<float>(x), static_cast<float>(y), static_cast<float>(size), 24, stroke)
            .FillPoly({6.5f, 20, 18, 20, 21.5f, 17, 21, 13, 17, 11.5f, 15.5f, 9, 11, 9, 8, 12, 5, 13.5f, 3.5f, 17})
            .Draw(paper, paper);
        Cloud(s, 2);
        break;
    }
    case Icon::kCloud:
        Cloud(s, 0);
        break;
    case Icon::kRain:
        Cloud(s, -3);
        s.Line(8, 18, 7, 21).Line(12, 18, 11, 21).Line(16, 18, 15, 21);
        break;
    case Icon::kStorm:
        Cloud(s, -3);
        s.Poly({13, 15.5f, 10.5f, 19, 13.5f, 19, 11, 22.5f});
        break;
    case Icon::kSnow:
        Cloud(s, -3);
        s.Dot(8, 19, 1.2f).Dot(12, 21, 1.2f).Dot(16, 19, 1.2f);
        break;
    case Icon::kFog:
        s.Line(4, 8, 20, 8).Line(2, 12, 18, 12).Line(6, 16, 22, 16).Line(4, 20, 16, 20);
        break;
    case Icon::kGlobe:
        s.Circle(12, 12, 9).Line(3, 12, 21, 12).Line(12, 3, 12, 21);
        break;
    case Icon::kSend:
        s.Line(12, 18, 12, 4).Poly({6.5f, 9.5f, 12, 4, 17.5f, 9.5f}).Line(4, 21, 20, 21);
        break;
    case Icon::kBookmark:
        s.Poly({6, 3, 18, 3, 18, 21, 12, 16, 6, 21}, true);
        break;
    case Icon::kFolder:
        s.Poly({3, 6, 9, 6, 11, 8.5f, 21, 8.5f, 21, 19, 3, 19}, true);
        break;
    case Icon::kFile:
        s.Poly({6, 3, 14, 3, 19, 8, 19, 21, 6, 21}, true).Poly({14, 3, 14, 8, 19, 8});
        break;
    case Icon::kApps:
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) s.Dot(5.5f + c * 6.5f, 5.5f + r * 6.5f, 2.2f);
        }
        break;
    case Icon::kChip:
        s.Poly({6, 6, 18, 6, 18, 18, 6, 18}, true).Poly({9.5f, 9.5f, 14.5f, 9.5f, 14.5f, 14.5f, 9.5f, 14.5f}, true);
        for (int i = 0; i < 3; ++i) {
            const float p = 8.5f + i * 3.5f;
            s.Line(p, 2.5f, p, 6).Line(p, 18, p, 21.5f).Line(2.5f, p, 6, p).Line(18, p, 21.5f, p);
        }
        break;
    case Icon::kMic: // a capsule on a stand
        s.Arc(12, 6.5f, 3.5f, 180, 360).Line(8.5f, 6.5f, 8.5f, 11).Line(15.5f, 6.5f, 15.5f, 11).Arc(12, 11, 3.5f, 0, 180);
        s.Arc(12, 11, 7, 0, 180).Line(12, 18, 12, 21.5f).Line(8, 21.5f, 16, 21.5f);
        break;
    }
    s.Draw(ink, paper);
}

// ---- Screen parts -----------------------------------------------------------

void SetWifiState(const std::string& text) { g_wifi = text; }

void StatusBar() {
    Fill({0, 0, kW, kStatusH}, kWhite);
    constexpr int kBaseline = 33;
    if (MetalioRtc_TimeValid()) {
        static const char* const kDays[] = {"CN", "T2", "T3", "T4", "T5", "T6", "T7"};
        const time_t now = time(nullptr);
        struct tm t = {};
        localtime_r(&now, &t);
        char buf[48];
        snprintf(buf, sizeof(buf), "%02d:%02d · %s %d/%d", t.tm_hour, t.tm_min, kDays[t.tm_wday], t.tm_mday, t.tm_mon + 1);
        Text(UiSize::kSmall, buf, kPad, kBaseline, kInk2);
    }
    TextPage& f = Face(UiSize::kSmall);
    f.SetInk(kInk2);
    // Battery at the right (its width is at most about 150 px with "Sạc 100%").
    int x = kW - kPad - 120;
    const metalio_battery_t b = metalio_battery();
    if (b.charging) x -= 50;
    DrawBattery(f, x, kBaseline);
    f.SetInk(kBlack);
    if (!g_wifi.empty()) TextRight(UiSize::kSmall, g_wifi, x - 20, kBaseline, kInk2);
    // The microphone is on: a black mark in the middle, whatever the screen.
    if (metalio_audio_capturing()) {
        const Rect mark = MicMark();
        RoundFill(mark, mark.h / 2, kBlack);
        DrawIcon(Icon::kMic, mark.x + 12, mark.y + 4, mark.h - 8, kWhite, kBlack);
        Text(UiSize::kSmallBold, "Mic", mark.x + mark.h + 10, kBaseline - 2, kWhite, kBlack);
    }
}

Rect MicMark() { return {kW / 2 - 52, 6, 104, 34}; }

Rect BackButton() { return {kPad, kStatusH + 14, 64, 64}; }

int Header(const std::string& title, bool back, const std::string& note, bool rule) {
    const int top = kStatusH;
    Fill({0, top, kW, kHeaderH}, kWhite);
    int x = kPad;
    const int mid = top + 46;
    if (back) {
        const Rect b = BackButton();
        Ring(b.CenterX(), b.CenterY(), b.w / 2, 3, kBlack);
        DrawIcon(Icon::kBack, b.CenterX() - 15, b.CenterY() - 15, 30);
        x = b.Right() + 20;
    }
    const int note_w = note.empty() ? 0 : Width(UiSize::kSmall, note) + 16;
    Text(UiSize::kTitle, title, x, mid + Ascender(UiSize::kTitle) * 3 / 8, kBlack, kWhite, kW - kPad - x - note_w);
    if (!note.empty()) TextRight(UiSize::kSmall, note, kW - kPad, mid + Ascender(UiSize::kSmall) * 3 / 8, kInk2);
    if (rule) HLine(0, top + kHeaderH - 3, kW, 3, kBlack);
    return top + kHeaderH;
}

const char* TabName(Tab t) {
    switch (t) {
    case Tab::kToday: return "Hôm nay";
    case Tab::kLibrary: return "Thư viện";
    case Tab::kExplore: return "Thêm";
    case Tab::kSettings: return "Cài đặt";
    case Tab::kNone: break;
    }
    return "";
}

void TabBar(Tab active) {
    static const Icon kIcons[] = {Icon::kToday, Icon::kLibrary, Icon::kSettings, Icon::kApps};
    Fill({0, kTabBarY, kW, kTabBarH}, kWhite);
    HLine(0, kTabBarY, kW, 3, kBlack);
    const int cell = kW / 4;
    for (int i = 0; i < 4; ++i) {
        const bool on = static_cast<int>(active) == i;
        const Rect c{i * cell, kTabBarY + 3, i == 3 ? kW - 3 * cell : cell, kTabBarH - 3};
        const uint8_t ink = on ? kWhite : kBlack, paper = on ? kBlack : kWhite;
        if (on) Fill(c, kBlack);
        DrawIcon(kIcons[i], c.CenterX() - 18, c.y + 12, 36, ink, paper);
        TextCenter(on ? UiSize::kSmallBold : UiSize::kSmall, TabName(static_cast<Tab>(i)), c.CenterX(), c.y + 82, ink, paper);
    }
}

Tab HitTab(int x, int y) {
    if (y < kTabBarY || x < 0 || x >= kW) return Tab::kNone;
    return static_cast<Tab>(std::min(3, x / (kW / 4)));
}

Rect Toggle(int x, int y, bool on) {
    const Rect r{x, y, 76, 40};
    if (on) {
        RoundFill(r, 20, kBlack);
        Disc(r.Right() - 20, r.CenterY(), 14, kWhite, kBlack);
    } else {
        RoundFrame(r, 20, 3, kBlack);
        Disc(r.x + 20, r.CenterY(), 12, kBlack);
    }
    return r;
}

void Segmented(const Rect& r, const std::vector<std::string>& labels, int sel) {
    const int n = static_cast<int>(labels.size());
    if (n == 0) return;
    Fill(r, kWhite);
    for (int i = 0; i < n; ++i) {
        const int x0 = r.x + r.w * i / n, x1 = r.x + r.w * (i + 1) / n;
        const Rect c{x0, r.y, x1 - x0, r.h};
        const bool on = i == sel;
        if (on) Fill(c, kBlack);
        if (i > 0) Fill({x0 - 1, r.y, 3, r.h}, kBlack);
        TextMiddle(UiSize::kSmall, labels[i], c, true, on ? kWhite : kBlack, on ? kBlack : kWhite);
    }
    Frame(r, 3, kBlack);
}

int HitSegment(const Rect& r, int count, int x, int y) {
    if (count <= 0 || !r.Hit(x, y, 10)) return -1;
    return std::clamp((x - r.x) * count / std::max(1, r.w), 0, count - 1);
}

void Stepper(const Rect& r, const std::string& value) {
    const int s = r.h;
    const Rect minus{r.x, r.y, s, s}, plus{r.Right() - s, r.y, s, s};
    Fill(r, kWhite);
    Frame(minus, 3, kBlack);
    Frame(plus, 3, kBlack);
    const int bar = s / 3;
    Fill({minus.CenterX() - bar / 2, minus.CenterY() - 2, bar, 4}, kBlack);
    Fill({plus.CenterX() - bar / 2, plus.CenterY() - 2, bar, 4}, kBlack);
    Fill({plus.CenterX() - 2, plus.CenterY() - bar / 2, 4, bar}, kBlack);
    TextMiddle(UiSize::kBodyBold, value, {minus.Right(), r.y, r.w - 2 * s, r.h}, true);
}

int HitStepper(const Rect& r, int x, int y) {
    if (!r.Hit(x, y, 12)) return 0;
    if (x < r.x + r.h + 8) return -1;
    if (x >= r.Right() - r.h - 8) return 1;
    return 0;
}

Rect Chip(int x, int y, const std::string& label, bool selected) {
    const Rect r{x, y, Width(UiSize::kSmall, label) + 28, 54};
    if (selected) {
        Fill(r, kBlack);
        TextMiddle(UiSize::kSmall, label, r, true, kWhite, kBlack);
    } else {
        Fill(r, kWhite);
        Frame(r, 2, kBlack);
        TextMiddle(UiSize::kSmall, label, r, true);
    }
    return r;
}

void ProgressBar(const Rect& r, int permille, bool framed) {
    permille = std::clamp(permille, 0, 1000);
    if (framed) {
        Fill(r, kWhite);
        Frame(r, 2, kBlack);
        const Rect in = r.Inset(4);
        Fill({in.x, in.y, in.w * permille / 1000, in.h}, kBlack);
    } else {
        Fill(r, kTrack);
        Fill({r.x, r.y, r.w * permille / 1000, r.h}, kBlack);
    }
}

void PageDots(int cx, int cy, int count, int active) {
    if (count <= 1) return;
    constexpr int kDot = 14, kLong = 32, kGap = 10;
    const int total = (count - 1) * (kDot + kGap) + kLong;
    int x = cx - total / 2;
    for (int i = 0; i < count; ++i) {
        if (i == active) {
            RoundFill({x, cy - kDot / 2, kLong, kDot}, kDot / 2, kBlack);
            x += kLong + kGap;
        } else {
            Ring(x + kDot / 2, cy, kDot / 2, 2, kBlack);
            x += kDot + kGap;
        }
    }
}

int PageFooter(int page, int pages, bool tabs, const std::string& hint) {
    const int bottom = tabs ? kTabBarY : kH;
    const int top = bottom - 60;
    Fill({0, top, kW, 60}, kWhite);
    if (pages <= 1) return top;
    const int baseline = top + 38;
    if (!hint.empty()) Text(UiSize::kCaption, hint, kPad, baseline, kInk2);
    PageDots(kW / 2 + 40, top + 30, std::min(pages, 7), std::min(page, 6));
    char buf[32];
    snprintf(buf, sizeof(buf), "Trang %d/%d", page + 1, pages);
    TextRight(UiSize::kCaption, buf, kW - kPad, baseline, kInk2);
    return top;
}

int Section(const std::string& label, int y) {
    const int baseline = y + Ascender(UiSize::kCaption) + 4;
    Text(UiSize::kCaption, label, kPad, baseline, kInk2);
    HLine(kPad, baseline + 12, kW - 2 * kPad, 3, kBlack);
    return baseline + 15;
}

Rect ValueRow(int y, int h, const std::string& label, const std::string& note, const std::string& value, bool chevron) {
    const Rect r{kPad, y, kW - 2 * kPad, h};
    // A long value (a card font's name) is cut before it runs over the label.
    const std::string arrow = chevron ? " ›" : "";
    const int room = r.w - std::min(Width(UiSize::kBody, label), r.w / 2) - 20 - (chevron ? Width(UiSize::kSmall, arrow) : 0);
    const std::string fit = Width(UiSize::kSmall, value) > room ? EllipsizeLine(Face(UiSize::kSmall), value, room) : value;
    const std::string v = fit + arrow;
    const int vw = v.empty() ? 0 : Width(UiSize::kSmall, v);
    const int text_w = r.w - vw - 20;
    if (note.empty()) {
        TextMiddle(UiSize::kBody, label, {r.x, r.y, text_w, r.h}, false);
    } else {
        Text(UiSize::kBody, label, r.x, y + h / 2 - 4, kBlack, kWhite, text_w);
        Text(UiSize::kCaption, note, r.x, y + h / 2 + Ascender(UiSize::kCaption) + 6, kInk2, kWhite, text_w);
    }
    if (!v.empty()) TextRight(UiSize::kSmall, v, r.Right(), r.CenterY() + Ascender(UiSize::kSmall) * 3 / 8, kInk2);
    HLine(r.x, r.Bottom() - 1, r.w, 1, kRule);
    return r;
}

void Sheet::Draw(const std::string& title, const std::string& note, const std::vector<Row>& rows, int chosen, bool radio,
                 int head_h) {
    constexpr int kRowH = 88;
    const int title_h = 118 + (note.empty() ? 0 : 34);
    const int height = title_h + head_h + static_cast<int>(rows.size()) * kRowH + 28;
    top_ = std::max(kStatusH + 40, kH - height);
    Fill({0, top_, kW, kH - top_}, kWhite);
    HLine(0, top_, kW, 3, kBlack);
    RoundFill({kW / 2 - 45, top_ + 18, 90, 8}, 4, kInk3);
    Text(UiSize::kLargeBold, title, kPad, top_ + 88, kBlack, kWhite, kW - 2 * kPad);
    if (!note.empty()) Text(UiSize::kCaption, note, kPad, top_ + 124, kInk2, kWhite, kW - 2 * kPad);
    int y = top_ + title_h;
    head_ = {kPad, y, kW - 2 * kPad, head_h};
    y += head_h;
    rows_.clear();
    for (size_t i = 0; i < rows.size() && y + kRowH <= kH; ++i) {
        const Row& row = rows[i];
        const Rect r{kPad, y, kW - 2 * kPad, kRowH};
        int x = r.x;
        if (radio) {
            Ring(x + 18, r.CenterY(), 17, 3, kBlack);
            if (static_cast<int>(i) == chosen) Disc(x + 18, r.CenterY(), 9, kBlack);
            x += 56;
        } else if (row.has_icon) {
            DrawIcon(row.icon, x, r.CenterY() - 18, 36);
            x += 60;
        }
        const int note_w = row.note.empty() ? 0 : Width(UiSize::kSmall, row.note) + 16;
        TextMiddle(row.bold || static_cast<int>(i) == chosen ? UiSize::kBodyBold : UiSize::kBody, row.label,
                   {x, r.y, r.Right() - x - note_w, r.h}, false);
        if (!row.note.empty()) TextRight(UiSize::kSmall, row.note, r.Right(), r.CenterY() + Ascender(UiSize::kSmall) * 3 / 8, kInk2);
        if (i + 1 < rows.size()) HLine(r.x, r.Bottom() - 1, r.w, 1, kRule);
        rows_.push_back(r);
        y += kRowH;
    }
}

int Sheet::Hit(int x, int y) const {
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].Hit(x, y)) return static_cast<int>(i);
    }
    return -1;
}

} // namespace ui
