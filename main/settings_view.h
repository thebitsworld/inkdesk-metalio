#pragma once

// Settings tab (design A+). The first level lists groups ("Trang sách",
// "Chân trang", "Đọc và phím", "Màn hình", "Đèn nền", "Nghỉ và tắt máy",
// "Desk") and the screens of their own (Wi-Fi, KOReader sync, online
// libraries, date and time), each with its current state. A group page shows
// each setting with the control its number of choices calls for:
//   2 on/off: a switch;  2-4 short choices: segmented buttons (a tap
//   applies);  numbers: −/+ buttons;  5-8 choices: a sheet rising from the
//   bottom (a tap chooses and closes, a tap above it cancels);  the reading
//   font: a page of its own listing the built-in and card fonts.
// Swipe left/right pages through long lists; the back button, a swipe in
// from the left edge or BOOT go up one level.

#include <string>
#include <vector>

#include "gesture.h"
#include "key_map.h"
#include "settings.h"
#include "ui.h"

class SettingsView {
public:
    enum class Event {
        kNone,
        kChanged, // a setting changed: apply Changed()
        kWifi,
        kSync,
        kOpds,
        kClock,
        kDeskCity,  // type the city for the weather
        kDeskAgent, // type the PC agent's address
        kDeskOpen,  // show Desk now
        kHaptic,    // the key tick's strength changed
        kUpdate,    // the firmware update screen
        kTouchHaptic, // the touch tick's strength changed
        kAi,          // Trợ lý AI (its own screen)
        kOffPreview,  // show the power-off screen as it is set, until a touch or key
    };

    /** States shown on the first level (the app knows them). */
    struct Status {
        std::string wifi, sync, opds, clock, desk_city, desk_agent, version, ai;
    };
    void SetStatus(const Status& s) { status_ = s; }
    /** VCOM read from the unit (mV) or 0: the black depth is then fixed. */
    void SetCalibratedVcom(int mv) { calibrated_vcom_ = mv; }

    /** The tab: the first level, first page. */
    void ShowTop();
    /** Draw where it is (after another screen). */
    void Show();
    Event Touch(int x, int y, Gesture g);
    /** One level up (BOOT, the back swipe); false when already at the first level. */
    bool Back();
    Setting Changed() const { return changed_; }
    /** A sheet covers the bottom of the screen (and the tab bar). */
    bool SheetOpen() const { return level_ == Level::kSheet; }

private:
    enum class Ctl { kSegment, kStepper, kToggle, kSheet, kFonts, kAction, kKeys, kSleepImages, kSleepDir };
    struct Item {
        Setting s;
        Ctl ctl;
        const char* note;
        std::vector<const char*> labels; // short segment labels (empty: the choice texts)
        int on_index = 0;                // kToggle: the choice meaning "on"
        const char* unit = "";           // kStepper: after the value
        const char* label = nullptr;     // kAction: its row (no setting)
        Event event = Event::kNone;      // kAction: what a tap asks the app
    };
    struct Group {
        const char* title;
        std::vector<Item> items;
    };
    enum class Level { kTop, kGroup, kSheet, kFonts, kKeys, kActions, kSleepImages, kSleepDirs };
    // A drawn row: where, and what a touch on it does.
    struct Row {
        ui::Rect box, control;
        int item = -1;  // group item, or top-level entry
    };

    static const std::vector<Group>& Groups();
    std::string Summary(int group) const;
    int ItemHeight(const Item& it) const;
    void DrawTop();
    void DrawGroup();
    void DrawItem(const Item& it, int y, Row* row);
    void DrawFonts();
    void DrawKeys();
    void DrawActions();
    void DrawSleepImages(); // the pictures in the chosen folder, one to choose
    void DrawSleepDirs();   // card folders to browse, one to use for the pictures
    void OpenSleepDir(const std::string& dir); // browse `dir` (first page)
    Event TouchSleepDirs(int x, int y);
    Event TouchKeys(int x, int y);
    void OpenSheet(int item);
    std::vector<std::string> FontChoices() const; // "" for each built-in, then card families
    int FontChosen() const;
    Event TouchGroup(int x, int y);
    void Refresh();

    Status status_;
    int calibrated_vcom_ = 0;
    Level level_ = Level::kTop;
    int group_ = 0;
    int page_ = 0, pages_ = 1;
    int sheet_item_ = -1;
    KeyMap::Input key_input_ = KeyMap::kVolUp; // the key whose action is being chosen
    bool key_long_ = false;
    int keys_page_ = 0;
    Setting changed_ = Setting::kCount;
    std::vector<Row> rows_;
    std::vector<std::string> sleep_images_; // file names, read when the page opens
    std::string browse_dir_ = "/";          // the folder page: where it is on the card
    std::vector<std::string> browse_folders_; // its sub-folders
    int browse_pictures_ = 0;                 // pictures in it
    ui::Sheet sheet_;
};
