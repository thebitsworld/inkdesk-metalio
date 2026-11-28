#pragma once

// What the keys do in a book (as CrossInk's Controls and dpReader's "Phím
// cứng & cử chỉ"): a short and a long press for each physical key and each
// of the three touch keys under the screen, chosen from one list of
// actions; plus switches for the light gestures on the page edges.
// Outside a book the keys keep navigating (volume and the middle / right
// touch keys: previous / next page, BOOT and the left touch key: back, held
// left: Hôm nay). Kept in NVS namespace "keys"; actions are stored by
// number, so new ones are only ever appended.

#include <cstdint>

class KeyMap {
public:
    enum Input : int {
        kVolUp,
        kVolDown,
        kBoot,      // the side key (vendor: AI)
        kPower,     // short press only: the long one powers off
        kTouchHome, // the three touch keys under the screen, left to right
        kTouchPrev,
        kTouchNext,
        kInputCount,
    };
    enum Action : uint8_t {
        kNone = 0,
        kNextPage = 1,
        kPrevPage = 2,
        kNextChapter = 3,
        kPrevChapter = 4,
        kToggleLight = 5,
        kQuickPanel = 6,
        kReaderMenu = 7,
        kContents = 8,
        kBookmark = 9,
        kSearch = 10,
        kSync = 11,
        kHome = 12,
        kLibrary = 13,
        kDesk = 14,
        kSleep = 15,
        kCleanScreen = 16,
        kFontBigger = 17,
        kFontSmaller = 18,
        kLeaveBook = 19,
        kActionCount,
    };

    static KeyMap& Get();
    /** Saved choices; without them the defaults follow the old key settings. */
    void Load(bool vol_down_forward, bool hold_steps_chapters);

    Action Short(Input in) const { return short_[in]; }
    Action Long(Input in) const { return long_[in]; }
    void Set(Input in, bool long_press, Action a);
    /** Back to the defaults (keys and gestures). */
    void Reset();

    bool EdgeBrightness() const { return edge_left_; }
    bool EdgeWarmth() const { return edge_right_; }
    void SetEdgeBrightness(bool on);
    void SetEdgeWarmth(bool on);
    /** A tick of the motor when a key goes down: 0 off, 1 light, 2 medium, 3 strong. */
    int Haptic() const { return haptic_; }
    void SetHaptic(int level);
    /** The same when a finger touches the screen (the keyboard's keys too). */
    int TouchHaptic() const { return touch_haptic_; }
    void SetTouchHaptic(int level);

    static const char* InputName(Input in);
    static const char* ActionName(Action a);
    /** Power has no long press here (it powers off). */
    static bool HasLong(Input in) { return in != kPower; }

private:
    KeyMap() { Defaults(); }
    void Defaults();
    void Save();

    bool vol_down_forward_ = true, hold_steps_ = true;
    Action short_[kInputCount] = {};
    Action long_[kInputCount] = {};
    bool edge_left_ = true, edge_right_ = true;
    int haptic_ = 0;
    int touch_haptic_ = 0;
};
