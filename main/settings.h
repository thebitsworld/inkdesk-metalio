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
    kCount,
};

class Settings {
public:
    static Settings& Get();

    void Load();
    /** Next choice of a setting, saved at once. */
    void Cycle(Setting s);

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

private:
    Settings();
    int index_[static_cast<int>(Setting::kCount)];
};
