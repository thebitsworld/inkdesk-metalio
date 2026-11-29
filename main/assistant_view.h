#pragma once

// Thêm › Trợ lý AI: a spoken conversation, push to talk. Hold the "Giữ để
// nói" button (or BOOT) for about half a second to talk, let go to send;
// the state shows above it (connecting, listening, thinking, speaking, an
// error) and the mic mark in the status bar while capturing. The
// conversation is in pages (the e-ink screen does not scroll): the latest
// page shows, swipe right for older ones. xiaozhi's first run shows the
// 6-digit code to type at xiaozhi.me. About a minute after the last turn the
// session closes, radio and audio off; holding the button again reconnects.
//
// Run() owns the touch and keys until the user leaves (back, a short BOOT
// press, the left touch key, the power key's click left for the app).

#include <functional>
#include <string>
#include <vector>

#include "ai_proto.h"
#include "ai_voice.h"
#include "ui.h"

class AssistantView {
public:
    struct Hooks {
        /** Join Wi-Fi (a saved network); false if none answered. Blocking. */
        std::function<bool()> wifi_on;
        /** Wi-Fi off again: `leaving` the screen (it may stay on a little, for coming back), else the session closed. */
        std::function<void(bool leaving)> wifi_off;
        /** Run a device tool on the app's task; `error` set when it failed. */
        std::function<std::string(const AiTool& tool, const AiToolArgs& args, bool* error)> tool;
    };
    void Run(const Hooks& hooks);

private:
    void DrawAll();
    void DrawState();
    void DrawConversation();
    void DrawButton();
    void RefreshState();
    void RefreshConversation(bool final);
    void RefreshMic();
    /** Audio is going (mic or answer): quick refreshes only. */
    bool Live() const;
    bool StartSession();
    void SetTalk(bool down);
    /** "Đổi AI": vendor, model, effort; the session restarts with them. */
    void PickAi();

    Hooks hooks_;
    AiVoice voice_;
    AiVendor vendor_ = AiVendor::kXiaozhi;
    AiVoice::View view_;
    std::string note_; // a line of our own over the state (Wi-Fi, memory)
    bool talking_ = false, connected_once_ = false, wifi_ours_ = false;
    int page_from_end_ = 0, pages_ = 1;
    ui::Rect state_, convo_, button_, pick_;
};
