#pragma once

// User settings, kept in NVS namespace "settings". Each setting is an index
// into a short list of choices; tapping a row cycles to the next one.

#include <cstdint>
#include <string>

#include "frontlight.h"

enum class Setting : int {
    kBlackDepth,    // panel VCOM when the unit has no calibrated value
    kStandbyAfter,  // idle time before standby
    kPowerOffAfter, // standby time before power off
    kLightColor,    // frontlight colour when switched on
    kLightLevel,    // frontlight brightness when switched on
    kCleanEvery,    // full clean refresh every N page turns
    kFooterLeft,    // reading footer: left end
    kFooterRight,   // reading footer: right end
    kFooterBar,     // reading footer: progress line of the book or the chapter
    kSleepScreen,   // what standby shows: the book's cover or the page
    kKeyDirection,  // which volume key turns forward in a book
    kKeyHold,       // holding a volume key in a book: next/previous chapter, or nothing
    kLightOnAt,     // frontlight on at this hour (needs the clock)
    kLightOffAt,    // frontlight off at this hour
    kWordSpacing,   // reading: space between words (the menu is full: on the settings screen)
    kLetterSpacing, // reading: space between letters
    // Reading layout (the reader menu; not on the settings screen). Global,
    // as in dpReader 1.4.4+: every book uses the same.
    kFontSize,
    kLineSpacing,
    kMargin,
    kAlign,
    kIndent,
    kParagraphGap,
    kFontFamily,
    kDailyGoal, // reading goal per day (the stats screen)
    kLibraryView, // the library as covers or a list (its footer button)
    // Desk (design A+, as on the X4 Pro).
    kDeskWhen,    // the Desk face while resting: never, while charging, always
    kDeskOrient,  // its orientation: from the accelerometer, portrait, landscape
    kDeskWeather, // weather interval on battery (10 minutes while charging)
    kDeskQuiet,   // quiet hours: the clock only, no Wi-Fi
    // Book text's tone (as Tenor Reader): -5..+5 and smoothing.
    kTextDarkness,
    kTextContrast,
    kTextSmooth,
    kVolume, // speaker volume in tens of percent (the "Ghi âm" screen; software volume)
    kGameScreen, // Game Boy picture: 0 the game waveform (steady), 1 the pulse scan (fast, experimental); its menu
    kGameGrays,  // Game Boy picture: how light its two grays are (darkest .. lightest); its menu
    kCount,
    kDeviceCount = kFontSize, // the settings screen lists the ones before this (reader layout: the menu)
};

/** How the reader lays out pages (from the reading settings). */
struct ReaderLayout {
    int font_size;     // points: 12, 14, 16, 18 or 20
    int line_percent;  // line height in percent of the font's own
    int margin;        // left and right margin, pixels
    bool justify;
    bool indent;       // first-line indent
    int paragraph_gap; // pixels after a paragraph
    int family;        // 0 Bitter (serif), 1 Lexend Deca (sans)
    std::string font_name; // a family from the card (SdFonts); wins over `family` when set
    int word_spacing = 100; // percent of the font's space
    int letter_spacing = 0; // pixels after each letter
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
    /** A given choice, saved at once (out of range: ignored). */
    void Set(Setting s, int index);

    int Index(Setting s) const { return index_[static_cast<int>(s)]; }
    int Choices(Setting s) const;
    /** Text of choice `index`. */
    const char* ChoiceText(Setting s, int index) const;
    const char* Label(Setting s) const;
    /** Text of the current choice, e.g. "5 phút". */
    const char* ValueText(Setting s) const;

    int BlackDepthMv() const;
    int64_t StandbyAfterUs() const;
    int64_t PowerOffAfterUs() const;
    FrontlightCct LightColor() const;
    uint8_t LightLevel() const;
    /**
     * Light as set by a swipe on the page's left (brightness) or right
     * (warmth: 0 cool .. 100 warm) edge, 0-100, saved. Choosing "Màu đèn
     * nền" or "Độ sáng đèn nền" on the settings screen sets them again.
     */
    void SetLightLevel(int percent);
    int LightWarmth() const;
    void SetLightWarmth(int percent);
    // The frontlight was on when last switched: it comes back so after a restart.
    bool LightWasOn() const { return light_was_on_; }
    void SetLightWasOn(bool on);
    int CleanEvery() const; // 0: never
    ReaderLayout Layout() const;
    int DailyGoalSeconds() const; // 0: none
    /** Hour the light goes on / off by itself, or -1. */
    int LightOnHour() const;
    int LightOffHour() const;
    /** Book text's darkness and contrast, -5..+5; smoothing on or off. */
    int TextDarkness() const { return Index(Setting::kTextDarkness) - 5; }
    int TextContrast() const { return Index(Setting::kTextContrast) - 5; }
    bool TextSmooth() const { return Index(Setting::kTextSmooth) == 0; }
    /** Minutes between weather fetches on battery. */
    int DeskWeatherMinutes() const;
    /** `hour` (local) is in the Desk's quiet hours. */
    bool DeskQuietAt(int hour) const;
    /** Reading font from the card ("" = the built-in `kFontFamily`), saved. */
    const std::string& FontName() const { return font_name_; }
    void SetFontName(const std::string& name);

private:
    Settings();
    void Save(int i);
    void SaveU8(const char* key, int value);
    int index_[static_cast<int>(Setting::kCount)];
    int light_level_ = -1;  // -1: from the kLightLevel choice
    int light_warmth_ = -1; // -1: from the kLightColor choice
    bool light_was_on_ = false;
    std::string font_name_;
};
