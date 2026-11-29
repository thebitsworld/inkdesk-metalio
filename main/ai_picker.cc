#include "ai_picker.h"

#include <algorithm>
#include <vector>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "ai_config.h"
#include "ai_ui.h"
#include "metalio_bsp.h"
#include "ui.h"

#define TAG "AiPicker"

using namespace ui;

namespace aiui {
namespace {

const std::vector<std::string> kVendorLabels = {"Xiaozhi", "Gemini", "ChatGPT", "Claude"};

AiVendor Chosen(PickFor what) {
    const AiConfig& cfg = AiConfig::Get();
    return what == PickFor::kVoice ? cfg.Provider() : cfg.TextProvider();
}

// The model list for the vendor: the voice of Gemini and ChatGPT is a live
// model; Claude speaks through its text model; xiaozhi's is set on xiaozhi.me.
bool LiveVoice(PickFor what, AiVendor v) {
    return what == PickFor::kVoice && (v == AiVendor::kGemini || v == AiVendor::kChatGpt);
}

std::string CurrentModel(PickFor what, AiVendor v) {
    if (v == AiVendor::kXiaozhi) return {};
    const AiConfig& cfg = AiConfig::Get();
    if (LiveVoice(what, v)) return cfg.VoiceModel(v);
    const std::string m = cfg.Model(v);
    return m.empty() ? std::string(AiDefaultModel(v)) : m;
}

std::vector<std::string> Models(PickFor what, AiVendor v) {
    std::vector<std::string> list = LiveVoice(what, v) ? AiVoiceModelChoices(v) : AiModelChoices(v);
    const std::string cur = CurrentModel(what, v);
    if (!cur.empty() && std::find(list.begin(), list.end(), cur) == list.end()) list.push_back(cur); // typed in Cài đặt
    return list;
}

bool HasEffort(PickFor what, AiVendor v) {
    return v != AiVendor::kXiaozhi && !LiveVoice(what, v) && AiTakesEffort(v, CurrentModel(what, v));
}

// Under the vendor row: why it may not answer.
std::string VendorNote(PickFor what, AiVendor v) {
    const AiConfig& cfg = AiConfig::Get();
    if (v == AiVendor::kXiaozhi) {
        if (what == PickFor::kText && cfg.XiaozhiServer().empty()) {
            return "Xiaozhi công cộng chỉ trả lời bằng giọng nói, không trả lời câu hỏi bằng chữ.";
        }
        return cfg.XiaozhiActivated() ? "Mô hình và giọng chọn trên xiaozhi.me." : "Chưa kích hoạt: mở Trợ lý AI để lấy mã.";
    }
    if (!cfg.HasKey(v)) return std::string("Chưa có key ") + AiVendorName(v) + ": Cài đặt › Trợ lý AI.";
    if (what == PickFor::kVoice && v == AiVendor::kClaude) {
        const AiVendor lend = cfg.ClaudeVoice();
        return lend == AiVendor::kXiaozhi ? "Claude không có giọng: thêm key Gemini hoặc ChatGPT để nghe và nói."
                                          : std::string("Nghe và nói nhờ ") + AiVendorName(lend) + ".";
    }
    return "Key " + cfg.KeyTail(v);
}

struct Layout {
    Rect vendor, model_area, effort, done;
    std::vector<Rect> chips;
};

Layout Draw(PickFor what) {
    Layout l;
    const AiVendor v = Chosen(what);
    metalio_panel_clear();
    StatusBar();
    int y = Header(what == PickFor::kVoice ? "Đổi AI · trợ lý giọng nói" : "Đổi AI · Hỏi AI", true);
    y = Section("Trả lời bởi", y + 24);
    l.vendor = {kPad, y + 16, kW - 2 * kPad, 72};
    Segmented(l.vendor, kVendorLabels, static_cast<int>(v));
    y = l.vendor.Bottom() + 40;
    for (const std::string& s : Wrap(UiSize::kSmall, VendorNote(what, v), kW - 2 * kPad, 2)) {
        Text(UiSize::kSmall, s, kPad, y, kInk2);
        y += LineHeight(UiSize::kSmall);
    }

    y = Section(LiveVoice(what, v) ? "Mô hình giọng nói" : "Mô hình", y + 20);
    l.model_area = {kPad, y + 16, kW - 2 * kPad, 0};
    const std::vector<std::string> models = Models(what, v);
    if (models.empty()) {
        Text(UiSize::kSmall, "Chọn trên xiaozhi.me.", kPad, y + 50, kInk2);
        y += 80;
    } else {
        const std::string cur = CurrentModel(what, v);
        int x = kPad, cy = y + 16;
        for (const std::string& m : models) {
            const int w = Width(UiSize::kSmall, m) + 28;
            if (x > kPad && x + w > kW - kPad) {
                x = kPad;
                cy += 54 + 14;
            }
            l.chips.push_back(Chip(x, cy, m, m == cur));
            x += w + 14;
        }
        y = cy + 54 + 20;
    }

    y = Section("Mức suy nghĩ", y + 10);
    if (HasEffort(what, v)) {
        l.effort = {kPad, y + 16, kW - 2 * kPad, 72};
        std::vector<std::string> labels;
        for (int i = 0; i < static_cast<int>(AiEffort::kCount); ++i) labels.push_back(AiEffortName(static_cast<AiEffort>(i)));
        Segmented(l.effort, labels, static_cast<int>(AiConfig::Get().Effort(v)));
        Text(UiSize::kSmall, "Thấp: nhanh và rẻ · Cao: kỹ hơn, chậm và tốn hơn", kPad, l.effort.Bottom() + 40, kInk2);
    } else {
        Text(UiSize::kSmall, v == AiVendor::kXiaozhi ? "Do xiaozhi chọn." : "Mô hình này không có mức suy nghĩ.", kPad,
             y + 50, kInk2);
    }

    l.done = {kPad + 70, kH - 200, kW - 2 * (kPad + 70), 110};
    RoundFrame(l.done, l.done.h / 2, 4, kBlack);
    TextMiddle(UiSize::kLargeBold, "Xong", l.done, true);
    return l;
}

} // namespace

std::string PickSummary(PickFor what) {
    const AiVendor v = Chosen(what);
    std::string s = AiVendorName(v);
    const std::string m = CurrentModel(what, v);
    if (!m.empty()) s += " · " + m;
    if (HasEffort(what, v)) s += std::string(" · ") + AiEffortName(AiConfig::Get().Effort(v));
    return s;
}

bool PickAi(PickFor what) {
    AiConfig& cfg = AiConfig::Get();
    Layout l = Draw(what);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
    TouchReader touch;
    bool changed = false;
    while (true) {
        const Touch t = touch.Poll();
        if (t.kind == Touch::Kind::kKeyLeft) break;
        if (t.kind != Touch::Kind::kTap) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (BackButton().Hit(t.x, t.y, 16) || l.done.Hit(t.x, t.y, 10)) break;
        const AiVendor v = Chosen(what);
        bool redraw = false;
        const int seg = HitSegment(l.vendor, static_cast<int>(kVendorLabels.size()), t.x, t.y);
        if (seg >= 0 && seg != static_cast<int>(v)) {
            if (what == PickFor::kVoice) cfg.SetProvider(static_cast<AiVendor>(seg));
            else cfg.SetTextProvider(static_cast<AiVendor>(seg));
            redraw = true;
        }
        const std::vector<std::string> models = Models(what, v);
        for (size_t i = 0; !redraw && i < l.chips.size() && i < models.size(); ++i) {
            if (!l.chips[i].Hit(t.x, t.y, 6) || models[i] == CurrentModel(what, v)) continue;
            if (LiveVoice(what, v)) cfg.SetVoiceModel(v, models[i]);
            else cfg.SetModel(v, models[i]);
            redraw = true;
        }
        const int e = HitSegment(l.effort, static_cast<int>(AiEffort::kCount), t.x, t.y);
        if (!redraw && e >= 0 && e != static_cast<int>(cfg.Effort(v))) {
            cfg.SetEffort(v, static_cast<AiEffort>(e));
            redraw = true;
        }
        if (redraw) {
            changed = true;
            l = Draw(what);
            metalio_panel_refresh(METALIO_REFRESH_GRAY);
        }
    }
    ESP_LOGI(TAG, "%s: %s%s", what == PickFor::kVoice ? "voice" : "text", PickSummary(what).c_str(),
             changed ? " (changed)" : "");
    return changed;
}

} // namespace aiui
