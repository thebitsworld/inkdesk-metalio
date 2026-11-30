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
    kGameClean,  // Game Boy picture: when the game area is cleaned (when still, every 20 s / 45 s, only on request)
    kGameFps,    // Game Boy: pictures a second shown under the game (0 off, 1 on)
    kGameSwing,  // Game Boy picture: pushes for a full black/white move (12 fast .. 18 the panel's own DU, clean)
    kGameStyle,  // Game Boy picture: 0 four grays (the game ladder), 1 black and white dots (the panel's DU)
    kOffScreen,  // what stays on the panel once the device is off (OffScreen)
    kWakeKeys,   // keys that end standby besides the power key (CloudZao v2.0.85)
    kWifiTxPower, // Wi-Fi transmit power cap (advanced; CloudZao v2.0.85 caps it at 12 dBm)
    kCount,
    kDeviceCount = kFontSize, // the settings screen lists the ones before this (reader layout: the menu)
};

/** kOffScreen's choices: the screen left on the panel when the device powers off. */
enum class OffScreen : int {
    kText,   // "Máy đã tắt" and how to switch on
    kImage,  // the picture chosen from <card>/sleep (Settings::SleepImage)
    kRandom, // a picture from <card>/sleep at random, a new one each time
    kCover,  // the book being read: its cover, title and % read
    kStats,  // reading stats: today, the streak, the last 7 days
    kDark,   // black, with "Máy đã tắt" in white
    kBlank,  // nothing (white)
};

/** kSleepScreen's choices: what standby shows. */
enum class SleepScreen : int {
    kCover,   // in a book: its cover (elsewhere: a band over the screen)
    kPage,    // the screen stays, a band over its bottom
    kOffLike, // the same screen as when powered off (kOffScreen)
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
    /** The picture chosen for the power-off screen: a file name in <card>/sleep ("" = none yet), saved. */
    const std::string& SleepImage() const { return sleep_image_; }
    void SetSleepImage(const std::string& name);
    /** The card folder the power-off pictures come from, "/sleep" by default ("/" the card's root), saved. */
    const std::string& SleepDir() const { return sleep_dir_; }
    void SetSleepDir(const std::string& dir);
    OffScreen OffScreenMode() const { return static_cast<OffScreen>(Index(Setting::kOffScreen)); }
    SleepScreen SleepScreenMode() const { return static_cast<SleepScreen>(Index(Setting::kSleepScreen)); }
    /** Besides the power key, the volume keys (and BOOT) end standby too. */
    bool WakeOnVolumeKeys() const { return Index(Setting::kWakeKeys) >= 1; }
    bool WakeOnBootKey() const { return Index(Setting::kWakeKeys) >= 2; }
    /** Wi-Fi transmit power cap for esp_wifi_set_max_tx_power, in 0.25 dBm (48 = 12 dBm). */
    int WifiTxPowerQuarterDbm() const;

private:
    Settings();
    void Save(int i);
    void SaveU8(const char* key, int value);
    int index_[static_cast<int>(Setting::kCount)];
    int light_level_ = -1;  // -1: from the kLightLevel choice
    int light_warmth_ = -1; // -1: from the kLightColor choice
    bool light_was_on_ = false;
    std::string font_name_;
    std::string sleep_image_;
    std::string sleep_dir_ = "/sleep";
    void SaveStr(const char* key, const std::string& value);
};
