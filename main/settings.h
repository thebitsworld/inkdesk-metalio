#pragma once

// User settings, kept in NVS namespace "settings". Each setting is an index
// into a short list of choices; tapping a row cycles to the next one.

#include <cstdint>

#include "frontlight.h"

enum class Setting : int {
    kBlackDepth,    // panel VCOM when the unit has no calibrated value
    kStandbyAfter,  // idle time before standby
    kPowerOffAfter, // standby time before power off
    kLightColor,    // frontlight colour when switched on
    kLightLevel,    // frontlight brightness when switched on
    kCleanEvery,    // full clean refresh every N page turns
    // Reading layout (the reader menu; not on the settings screen). Global,
    // as in dpReader 1.4.4+: every book uses the same.
    kFontSize,
    kLineSpacing,
    kMargin,
    kAlign,
    kIndent,
    kParagraphGap,
    kCount,
    kDeviceCount = kFontSize, // the settings screen lists the ones before this
};

/** How the reader lays out pages (from the reading settings). */
struct ReaderLayout {
    int font_size;     // points: 12, 14, 16, 18 or 20
    int line_percent;  // line height in percent of the font's own
    int margin;        // left and right margin, pixels
    bool justify;
    bool indent;       // first-line indent
    int paragraph_gap; // pixels after a paragraph
    bool operator==(const ReaderLayout&) const = default;
};

class Settings {
public:
    static Settings& Get();

    void Load();
    /** Next choice of a setting, saved at once. */
    void Cycle(Setting s);
    /** One choice up or down (clamped), saved at once; false if already at the end. */
    bool Step(Setting s, int delta);

    int Index(Setting s) const { return index_[static_cast<int>(s)]; }
    int Choices(Setting s) const;
    const char* Label(Setting s) const;
    /** Text of the current choice, e.g. "5 phút". */
    const char* ValueText(Setting s) const;

    int BlackDepthMv() const;
    int64_t StandbyAfterUs() const;
    int64_t PowerOffAfterUs() const;
    FrontlightCct LightColor() const;
    uint8_t LightLevel() const;
    int CleanEvery() const; // 0: never
    ReaderLayout Layout() const;

private:
    Settings();
    void Save(int i);
    int index_[static_cast<int>(Setting::kCount)];
};
