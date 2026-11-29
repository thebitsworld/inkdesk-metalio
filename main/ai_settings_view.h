#pragma once

// Cài đặt › Trợ lý AI: which assistant answers (Xiaozhi, Gemini, ChatGPT,
// Claude), xiaozhi's activation and server, a key and a model per vendor
// (only the key's last four characters are shown; "Xóa key"), who lends
// Claude a voice, reading answers aloud, and the volume. Keys are typed on
// the device or pasted from a phone through the device's own Wi-Fi page
// (a QR code points at it). A tap on a vendor opens a sheet of its actions.

#include <string>
#include <vector>

#include "ai_proto.h"
#include "ui.h"

class AiSettingsView {
public:
    enum class Event {
        kNone,
        kBack,
        kTypeKey,     // type `vendor`'s key with the keyboard
        kTypeModel,   // type another model name for `vendor`
        kTypeServer,  // type xiaozhi's server address
        kPaste,       // the Wi-Fi page with the QR code
        kAssistant,   // open the Trợ lý screen (xiaozhi activation)
        kVolume,      // the volume changed
    };
    struct Action {
        Event event = Event::kNone;
        AiVendor vendor = AiVendor::kXiaozhi;
    };

    void Show();
    Action Touch(int x, int y);
    /** A line under the header (e.g. "Đã lưu key Claude"), shown with the next Show. */
    void SetStatus(const std::string& s) { status_ = s; }
    bool SheetOpen() const { return sheet_ != SheetKind::kNone; }
    /** Close a sheet (BOOT); false when none was open. */
    bool CloseSheet();

    /** The page for pasting keys: the network, a QR code of `url`, what arrived. */
    void ShowPaste(const std::string& ssid, const std::string& url, const std::vector<std::string>& received);
    bool HitPasteDone(int x, int y) const { return done_.Hit(x, y, 10) || ui::BackButton().Hit(x, y, 16); }

private:
    enum class SheetKind { kNone, kVendor, kModel, kXiaozhi, kVoice };
    void Draw();
    void OpenSheet(SheetKind kind, AiVendor v);
    Action TouchSheet(int x, int y);

    std::string status_;
    SheetKind sheet_ = SheetKind::kNone;
    AiVendor sheet_vendor_ = AiVendor::kXiaozhi;
    std::vector<int> sheet_actions_;   // what each row does
    std::vector<std::string> models_;  // kModel: the choices
    std::vector<AiVendor> voices_;     // kVoice: the choices
    ui::Sheet sheet_ui_;
    ui::Rect provider_, rows_[4], voice_row_, aloud_, stepper_, paste_, done_;
};
