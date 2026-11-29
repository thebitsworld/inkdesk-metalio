#include "assistant_view.h"

#include <algorithm>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "ai_config.h"
#include "ai_picker.h"
#include "ai_ui.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "settings.h"

#define TAG "Assistant"

using namespace ui;
using State = AiVoice::State;

namespace {

constexpr int64_t kHoldUs = 450 * 1000;    // held this long: talking (the vendor: ~500 ms)
// A panel refresh holds both cores for ~0.4-0.7 s (the epd_prep tasks), which
// starves the voice task: while the mic is on nothing but the button is
// redrawn, and while the answer plays the text follows every few seconds
// with the quick (black and white) refresh; the clean one comes after.
constexpr int64_t kRedrawUs = 4000 * 1000;
constexpr UiSize kText = UiSize::kBody;

const char* StateText(State s) {
    switch (s) {
    case State::kIdle: return "Giữ nút để nói";
    case State::kConnecting: return "Đang kết nối…";
    case State::kActivation: return "Cần kích hoạt xiaozhi";
    case State::kReady: return "Giữ nút để nói, thả ra để gửi";
    case State::kListening: return "Đang nghe… thả nút để gửi";
    case State::kThinking: return "Đang nghĩ…";
    case State::kSpeaking: return "Đang nói… giữ nút để ngắt lời";
    case State::kError: return "Có lỗi";
    }
    return "";
}

bool SameLines(const std::vector<AiVoice::Line>& a, const std::vector<AiVoice::Line>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i].user != b[i].user || a[i].text != b[i].text) return false;
    }
    return true;
}

} // namespace

bool AssistantView::StartSession() {
    if (hooks_.wifi_on) {
        note_ = "Đang nối Wi-Fi…";
        DrawState();
        RefreshState();
        if (!hooks_.wifi_on()) {
            note_ = "Không nối được mạng Wi-Fi đã lưu (Cài đặt › Wi-Fi).";
            DrawState();
            RefreshState();
            return false;
        }
    }
    note_.clear();
    std::string why;
    if (!voice_.Start(vendor_, &why)) {
        note_ = why;
        DrawState();
        RefreshState();
        return false;
    }
    connected_once_ = true;
    return true;
}

void AssistantView::SetTalk(bool down) {
    if (down == talking_) return;
    if (down && !voice_.Running()) {
        if (!StartSession()) return;
    }
    talking_ = down;
    voice_.Talk(down);
    DrawButton();
    metalio_panel_refresh_area(METALIO_REFRESH_FAST, button_.x - 6, button_.y - 6, button_.w + 12, button_.h + 12);
}

void AssistantView::Run(const Hooks& hooks) {
    hooks_ = hooks;
    vendor_ = AiConfig::Get().Provider();
    view_ = AiVoice::View();
    note_.clear();
    talking_ = false;
    connected_once_ = false;
    page_from_end_ = 0;
    DrawAll();
    metalio_panel_refresh(METALIO_REFRESH_FULL);
    ESP_LOGI(TAG, "open with %s (internal heap %u)", AiVendorId(vendor_),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    StartSession();

    aiui::TouchReader touch;
    bool mic_shown = false, convo_pending = false;
    int64_t convo_at = 0;
    bool was_down[3] = {MetalioKeys_IsDown(0), MetalioKeys_IsDown(1), MetalioKeys_IsDown(2)};
    int64_t boot_at = was_down[0] ? -1 : 0; // -1: held from before the screen opened
    bool boot_talk = false, leave = false;
    while (!leave) {
        // What the session did.
        const AiVoice::View v = voice_.Get();
        if (v.version != view_.version || v.state != view_.state) {
            const bool state_changed = v.state != view_.state || v.code != view_.code || v.error != view_.error;
            const bool lines_changed = !SameLines(v.lines, view_.lines) || (v.state == State::kActivation) != (view_.state == State::kActivation);
            const bool closed = v.closed_idle && !view_.closed_idle;
            view_ = v;
            if (closed) {
                voice_.Stop();
                if (hooks_.wifi_off) hooks_.wifi_off(false);
                note_ = "Phiên đã đóng để tiết kiệm pin. Giữ nút để nói tiếp.";
            }
            if (state_changed || closed) {
                DrawState();
                DrawButton();
                RefreshState();
                metalio_panel_refresh_area(Live() ? METALIO_REFRESH_FAST : METALIO_REFRESH_GRAY, button_.x - 6,
                                           button_.y - 6, button_.w + 12, button_.h + 12);
            }
            if (lines_changed) {
                if (view_.state != State::kActivation) page_from_end_ = 0; // follow the latest
                convo_pending = true;
            }
        }
        const bool busy = view_.state == State::kThinking || view_.state == State::kSpeaking;
        if (convo_pending && !talking_ && view_.state != State::kListening &&
            (!busy || esp_timer_get_time() - convo_at >= kRedrawUs)) {
            convo_pending = false;
            convo_at = esp_timer_get_time();
            DrawConversation();
            RefreshConversation(!busy);
        }
        if (metalio_audio_capturing() != mic_shown) {
            mic_shown = !mic_shown;
            RefreshMic();
        }
        AiConfig::Get().Flush(); // what the session changed (xiaozhi bound), written on this task
        // Tools the assistant asked for, run here on the app's task.
        AiVoice::ToolCall call;
        while (voice_.PopTool(&call)) {
            bool error = false;
            const std::string result = hooks_.tool && call.tool ? hooks_.tool(*call.tool, call.args, &error) : "Không có";
            ESP_LOGI(TAG, "tool %s: %s", call.tool ? call.tool->name : "?", error ? "error" : "ok");
            voice_.ToolDone(call, result, error);
        }

        // The button: held ~half a second to talk, let go to send.
        const aiui::Touch t = touch.Poll();
        if (touch.Down() && !talking_ && button_.Hit(touch.StartX(), touch.StartY(), 10) && touch.HeldUs() >= kHoldUs) {
            touch.Consume();
            SetTalk(true);
        }
        if (talking_ && !boot_talk && !touch.Down()) SetTalk(false);
        switch (t.kind) {
        case aiui::Touch::Kind::kKeyLeft:
            leave = true;
            break;
        case aiui::Touch::Kind::kSwipeRight: // older
            if (page_from_end_ + 1 < pages_) {
                ++page_from_end_;
                DrawConversation();
                RefreshConversation(true);
            }
            break;
        case aiui::Touch::Kind::kSwipeLeft: // newer
            if (page_from_end_ > 0) {
                --page_from_end_;
                DrawConversation();
                RefreshConversation(true);
            }
            break;
        case aiui::Touch::Kind::kTap:
            if (BackButton().Hit(t.x, t.y, 16)) {
                leave = true;
            } else if (pick_.Hit(t.x, t.y, 10) && !talking_) {
                PickAi();
                convo_pending = false;
            }
            break;
        default:
            break;
        }

        // BOOT: held to talk, a short press goes back. The volume keys: the volume.
        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) {
            const bool down = MetalioKeys_IsDown(k);
            if (k == 0) {
                if (down && !was_down[0]) boot_at = esp_timer_get_time();
                if (down && boot_at > 0 && !boot_talk && !talking_ && esp_timer_get_time() - boot_at >= kHoldUs) {
                    boot_talk = true;
                    SetTalk(true);
                }
                if (!down && was_down[0]) {
                    if (boot_talk) {
                        boot_talk = false;
                        SetTalk(false);
                    } else if (boot_at > 0) {
                        leave = true;
                    }
                    boot_at = 0;
                }
            } else if (down && !was_down[k] && Settings::Get().Step(Setting::kVolume, k == 1 ? 1 : -1)) {
                metalio_audio_set_volume(Settings::Get().Index(Setting::kVolume) * 10);
                note_ = "Âm lượng " + std::to_string(Settings::Get().Index(Setting::kVolume) * 10) + "%";
                DrawState();
                RefreshState();
            }
            was_down[k] = down;
        }
        if (MetalioKeys_HasPowerClick()) leave = true; // the app rests on it
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (talking_) voice_.Talk(false);
    note_ = "Đang đóng…";
    DrawState();
    RefreshState();
    voice_.Stop();
    if (hooks_.wifi_off) hooks_.wifi_off(true);
    ESP_LOGI(TAG, "closed (internal heap %u, min %u)", static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
             static_cast<unsigned>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
}

void AssistantView::DrawAll() {
    metalio_panel_clear();
    StatusBar();
    const int top = Header("Trợ lý AI", true);
    // Who answers, as a chip: a tap opens "Đổi AI".
    const std::string chip = std::string(AiVendorName(vendor_)) + " · Đổi ›";
    pick_ = Chip(kW - kPad - (Width(UiSize::kSmall, chip) + 28), kStatusH + (kHeaderH - 54) / 2, chip, false);
    state_ = {0, top + 6, kW, 116};
    button_ = {kPad + 70, kH - 250, kW - 2 * (kPad + 70), 150};
    convo_ = {kPad, state_.Bottom() + 8, kW - 2 * kPad, button_.y - 36 - state_.Bottom() - 8};
    DrawState();
    DrawConversation();
    DrawButton();
    TextCenter(UiSize::kCaption, "Nút BOOT: giữ để nói · bấm nhanh: quay lại · phím âm lượng: to nhỏ", kW / 2, kH - 46,
               kInk2);
}

void AssistantView::DrawState() {
    Fill(state_, kWhite);
    std::string head = StateText(view_.state);
    if (!voice_.Running() && view_.state != State::kError && connected_once_) head = "Giữ nút để nói";
    TextCenter(UiSize::kLargeBold, head, kW / 2, state_.y + 44, kBlack, kWhite, kW - 2 * kPad);
    std::string sub = note_;
    if (sub.empty() && view_.state == State::kError) sub = view_.error;
    if (!sub.empty()) {
        const std::vector<std::string> l = Wrap(UiSize::kSmall, sub, kW - 2 * kPad, 2);
        int y = state_.y + 82;
        for (const std::string& s : l) {
            TextCenter(UiSize::kSmall, s, kW / 2, y, kInk2);
            y += LineHeight(UiSize::kSmall);
        }
    }
    HLine(kPad, state_.Bottom() - 2, kW - 2 * kPad);
}

void AssistantView::DrawConversation() {
    Fill({0, convo_.y, kW, convo_.h}, kWhite);
    if (view_.state == State::kActivation) {
        // The code, large, and where to type it; a QR code to the site.
        int y = convo_.y + 40;
        TextCenter(UiSize::kBody, "Vào xiaozhi.me, đăng nhập, chọn Thêm thiết bị và nhập mã:", kW / 2, y, kBlack, kWhite,
                   kW - 2 * kPad);
        std::string spaced;
        for (const char c : view_.code) {
            if (!spaced.empty()) spaced += ' ';
            spaced += c;
        }
        TextCenter(UiSize::kDigits, spaced, kW / 2, y + 110);
        aiui::DrawQr("https://xiaozhi.me", kW / 2 - 130, y + 160, 260);
        TextCenter(UiSize::kSmall, "Máy tự chờ đến khi mã được nhập.", kW / 2, y + 460, kInk2);
        pages_ = 1;
        return;
    }
    std::vector<std::string> lines;
    std::vector<bool> user;
    for (const AiVoice::Line& l : view_.lines) {
        if (!lines.empty()) {
            lines.push_back(std::string());
            user.push_back(false);
        }
        const std::string text = l.user ? "Bạn: " + l.text : l.text;
        for (std::string& s : aiui::Lines(kText, text, convo_.w)) {
            lines.push_back(std::move(s));
            user.push_back(l.user);
        }
    }
    const int lh = LineHeight(kText);
    const int per = std::max(1, convo_.h / lh);
    const int total = static_cast<int>(lines.size());
    pages_ = std::max(1, (total + per - 1) / per);
    page_from_end_ = std::min(page_from_end_, pages_ - 1);
    if (total == 0) {
        TextCenter(UiSize::kBody, vendor_ == AiVendor::kXiaozhi ? "Hỏi gì cũng được, hoặc nhờ đọc trang sách đang mở."
                                                                : "Hỏi gì cũng được, hoặc nhờ giải thích trang đang đọc.",
                   kW / 2, convo_.y + 80, kInk3, kWhite, kW - 2 * kPad);
        return;
    }
    // Pages counted from the end: the latest lines fill the last page.
    const int end = total - page_from_end_ * per;
    const int begin = std::max(0, end - per);
    int y = convo_.y + Ascender(kText);
    for (int i = begin; i < end; ++i) {
        Text(user[i] ? UiSize::kBodyBold : kText, lines[i], convo_.x, y, user[i] ? kInk2 : kBlack);
        y += lh;
    }
    if (pages_ > 1) {
        const std::string p = "Trang " + std::to_string(pages_ - page_from_end_) + "/" + std::to_string(pages_) +
                              (page_from_end_ > 0 ? " · vuốt trái: mới hơn" : " · vuốt phải: cũ hơn");
        TextRight(UiSize::kCaption, p, kW - kPad, convo_.Bottom() + 24, kInk2);
    }
}

void AssistantView::DrawButton() {
    Fill(button_.Inset(-6), kWhite);
    const bool live = view_.state != State::kActivation && view_.state != State::kConnecting;
    if (talking_) {
        RoundFill(button_, button_.h / 2, kBlack);
    } else {
        RoundFrame(button_, button_.h / 2, 5, live ? kBlack : kInk3);
    }
    const uint8_t ink = talking_ ? kWhite : live ? kBlack : kInk3;
    const uint8_t paper = talking_ ? kBlack : kWhite;
    DrawIcon(Icon::kMic, button_.x + 50, button_.CenterY() - 32, 64, ink, paper);
    TextMiddle(UiSize::kLargeBold, talking_ ? "Đang nghe…" : "Giữ để nói",
               {button_.x + 120, button_.y, button_.w - 140, button_.h}, false, ink, paper);
}

void AssistantView::PickAi() {
    // A session of the old vendor ends first (the picker holds the loop); Wi-Fi stays on.
    const bool was_running = voice_.Running();
    if (was_running) voice_.Stop();
    const bool changed = aiui::PickAi(aiui::PickFor::kVoice, hooks_.wifi_on);
    const AiVendor v = AiConfig::Get().Provider();
    if (v != vendor_) {
        view_ = AiVoice::View(); // a new conversation
        connected_once_ = false;
    }
    vendor_ = v;
    note_.clear();
    page_from_end_ = 0;
    DrawAll();
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
    ESP_LOGI(TAG, "now %s%s", AiVendorId(vendor_), changed ? " (changed)" : "");
    if (was_running || changed) StartSession();
}

bool AssistantView::Live() const {
    return talking_ || view_.state == State::kListening || view_.state == State::kThinking ||
           view_.state == State::kSpeaking;
}

void AssistantView::RefreshState() {
    metalio_panel_refresh_area(Live() ? METALIO_REFRESH_FAST : METALIO_REFRESH_GRAY, state_.x, state_.y, state_.w,
                               state_.h);
}

void AssistantView::RefreshConversation(bool final) {
    metalio_panel_refresh_area(final ? METALIO_REFRESH_GRAY : METALIO_REFRESH_FAST, 0, convo_.y, kW, convo_.h + 40);
}

void AssistantView::RefreshMic() {
    StatusBar();
    const Rect m = MicMark();
    metalio_panel_refresh_area(METALIO_REFRESH_FAST, m.x - 4, 0, m.w + 8, kStatusH); // quick: the mic is on
}
