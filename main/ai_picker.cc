#include "ai_picker.h"

#include <algorithm>
#include <functional>
#include <vector>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "ai_config.h"
#include "ai_provider.h"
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

// The models the key may use (fetched with "Cập nhật danh sách"), else the
// built-in few; the one in use always first.
std::vector<std::string> Models(PickFor what, AiVendor v) {
    if (v == AiVendor::kXiaozhi) return {};
    const bool live = LiveVoice(what, v);
    std::vector<std::string> list = AiConfig::Get().ModelList(v, live);
    if (list.empty()) list = live ? AiVoiceModelChoices(v) : AiModelChoices(v);
    const std::string cur = CurrentModel(what, v);
    list.erase(std::remove(list.begin(), list.end(), cur), list.end());
    if (!cur.empty()) list.insert(list.begin(), cur);
    return list;
}

constexpr int kChipRows = 4; // rows of model chips on one page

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
    Rect vendor, model_area, effort, done, refresh, more;
    std::vector<Rect> chips;
    std::vector<int> chip_model; // index into Models() of each chip
    int next_page = 0;           // where "Thêm ›" goes
};

Layout Draw(PickFor what, int page_from, const std::string& status) {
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
        const std::string more = "Thêm ›";
        const int more_w = Width(UiSize::kSmall, more) + 28;
        int x = kPad, cy = y + 16, row = 0;
        size_t i = page_from > 0 && page_from < static_cast<int>(models.size()) ? static_cast<size_t>(page_from) : 0;
        for (; i < models.size(); ++i) {
            const int w = std::min(Width(UiSize::kSmall, models[i]) + 28, kW - 2 * kPad);
            if (x > kPad && x + w > kW - kPad) {
                if (++row >= kChipRows) break;
                x = kPad;
                cy += 54 + 14;
            }
            // On the last row, room for "Thêm ›" when more follow.
            if (row == kChipRows - 1 && i + 1 < models.size() && x + w + 14 + more_w > kW - kPad) break;
            l.chips.push_back(Chip(x, cy, models[i], models[i] == cur));
            l.chip_model.push_back(static_cast<int>(i));
            x += w + 14;
        }
        if (i < models.size() || page_from > 0) { // more than one page: "Thêm ›" goes on, then back to the start
            if (x > kPad && x + more_w > kW - kPad) {
                x = kPad;
                cy += 54 + 14;
            }
            l.more = Chip(x, cy, more, false);
            l.next_page = i < models.size() ? static_cast<int>(i) : 0;
        }
        y = cy + 54 + 20;
    }
    if (v != AiVendor::kXiaozhi && AiConfig::Get().HasKey(v)) {
        l.refresh = Chip(kPad, y, "Cập nhật danh sách theo key", false);
        if (!status.empty()) {
            Text(UiSize::kSmall, status, l.refresh.Right() + 16, l.refresh.y + 36, kInk2, kWhite,
                 kW - kPad - l.refresh.Right() - 16);
        }
        y = l.refresh.Bottom() + 16;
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

bool PickAi(PickFor what, const std::function<bool()>& online) {
    AiConfig& cfg = AiConfig::Get();
    int page_from = 0;
    std::string status;
    Layout l = Draw(what, page_from, status);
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
            page_from = 0;
            status.clear();
            redraw = true;
        }
        const std::vector<std::string> models = Models(what, v);
        for (size_t c = 0; !redraw && c < l.chips.size(); ++c) {
            const int i = l.chip_model[c];
            if (!l.chips[c].Hit(t.x, t.y, 6) || i >= static_cast<int>(models.size()) ||
                models[i] == CurrentModel(what, v)) {
                continue;
            }
            if (LiveVoice(what, v)) cfg.SetVoiceModel(v, models[i]);
            else cfg.SetModel(v, models[i]);
            page_from = 0; // the chosen one leads the list now
            redraw = true;
        }
        if (!redraw && l.more.Hit(t.x, t.y, 6)) {
            page_from = l.next_page;
            l = Draw(what, page_from, status);
            metalio_panel_refresh(METALIO_REFRESH_GRAY);
            continue;
        }
        if (!redraw && l.refresh.Hit(t.x, t.y, 6)) {
            Text(UiSize::kSmall, "Đang tải…", l.refresh.Right() + 16, l.refresh.y + 36, kInk2);
            metalio_panel_refresh_area(METALIO_REFRESH_FAST, l.refresh.Right(), l.refresh.y, kW - l.refresh.Right(),
                                       l.refresh.h);
            if (online && !online()) {
                status = "Không nối được Wi-Fi đã lưu";
            } else {
                const std::string err = AiRefreshModels(v);
                const size_t n = cfg.ModelList(v, LiveVoice(what, v)).size();
                status = err.empty() ? "Đã cập nhật: " + std::to_string(n) + " mô hình" : err;
            }
            page_from = 0;
            redraw = true;
        }
        const int e = HitSegment(l.effort, static_cast<int>(AiEffort::kCount), t.x, t.y);
        if (!redraw && e >= 0 && e != static_cast<int>(cfg.Effort(v))) {
            cfg.SetEffort(v, static_cast<AiEffort>(e));
            redraw = true;
        }
        if (redraw) {
            changed = true;
            l = Draw(what, page_from, status);
            metalio_panel_refresh(METALIO_REFRESH_GRAY);
        }
    }
    ESP_LOGI(TAG, "%s: %s%s", what == PickFor::kVoice ? "voice" : "text", PickSummary(what).c_str(),
             changed ? " (changed)" : "");
    return changed;
}

} // namespace aiui
