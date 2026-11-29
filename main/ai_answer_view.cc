#include "ai_answer_view.h"

#include <algorithm>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "ai_config.h"
#include "ai_provider.h"
#include "ai_ui.h"
#include "metalio_bsp.h"
#include "metalio_keys.h"

#define TAG "AiAnswer"

using namespace ui;

namespace {
constexpr int64_t kRedrawUs = 1200 * 1000; // at most this often while the answer streams
constexpr UiSize kText = UiSize::kBody;
} // namespace

void AiAnswerView::Run(const std::string& title, const std::string& quote, const std::vector<AiMessage>& messages) {
    title_ = title;
    quote_ = quote;
    const AiVendor vendor = AiConfig::Get().TextProvider();
    vendor_ = AiVendorName(vendor);
    text_.clear();
    error_.clear();
    done_ = false;
    speaking_ = false;
    page_ = 0;
    status_ = std::string("Đang hỏi ") + vendor_ + "…";
    std::string why;
    std::shared_ptr<AiTextJob> job =
        AiTextJob::Start(vendor, AiSystemPrompt(), messages, AiConfig::Get().ReadAloud(), &why);
    if (!job) {
        error_ = why;
        done_ = true;
        status_.clear();
    }
    DrawAll();
    metalio_panel_refresh(METALIO_REFRESH_GRAY);

    aiui::TouchReader touch;
    int version = -1;
    int64_t drawn_at = 0;
    bool pending = false;
    bool was_down[3] = {MetalioKeys_IsDown(0), MetalioKeys_IsDown(1), MetalioKeys_IsDown(2)};
    bool leave = false;
    while (!leave) {
        if (job) {
            const AiTextJob::Snapshot s = job->Get();
            if (s.version != version || s.speaking != speaking_) {
                version = s.version;
                text_ = s.text;
                error_ = s.error;
                speaking_ = s.speaking;
                if (s.done && !done_) {
                    done_ = true;
                    status_ = error_.empty() ? std::string("Trả lời bởi ") + vendor_ : std::string();
                } else if (!s.done && !text_.empty()) {
                    status_ = vendor_ + " đang trả lời…";
                }
                pending = true;
            }
        }
        if (pending && (done_ || esp_timer_get_time() - drawn_at >= kRedrawUs)) {
            pending = false;
            drawn_at = esp_timer_get_time();
            DrawAnswer();
            DrawFooter();
            Refresh(done_);
        }
        AiConfig::Get().Flush(); // xiaozhi bound by the answer task, written on this task
        const aiui::Touch t = touch.Poll();
        int turn = 0;
        switch (t.kind) {
        case aiui::Touch::Kind::kKeyLeft:
        case aiui::Touch::Kind::kSwipeDown:
            leave = true;
            break;
        case aiui::Touch::Kind::kSwipeLeft: turn = 1; break;
        case aiui::Touch::Kind::kSwipeRight: turn = -1; break;
        case aiui::Touch::Kind::kKeyRight: turn = 1; break;
        case aiui::Touch::Kind::kKeyMiddle: turn = -1; break;
        case aiui::Touch::Kind::kTap:
            if (BackButton().Hit(t.x, t.y, 16)) {
                leave = true;
            } else if (speaking_ && job && stop_.Hit(t.x, t.y, 10)) {
                job->Cancel();
            } else if (t.y >= area_.y) {
                turn = t.x >= kW / 2 ? 1 : -1;
            }
            break;
        default:
            break;
        }
        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) {
            const bool down = MetalioKeys_IsDown(k);
            if (down && !was_down[k]) {
                if (k == 0) leave = true;
                else turn = k == 1 ? -1 : 1;
            }
            was_down[k] = down;
        }
        if (MetalioKeys_HasPowerClick()) leave = true; // the app rests on it
        if (turn != 0) {
            const int next = std::clamp(page_ + turn, 0, std::max(0, pages_ - 1));
            if (next != page_) {
                page_ = next;
                DrawAnswer();
                DrawFooter();
                Refresh(true);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    if (job) job->Cancel(); // the task ends on its own soon after
}

void AiAnswerView::DrawAll() {
    metalio_panel_clear();
    StatusBar();
    const int top = Header(title_, true, vendor_);
    int y = top + 24;
    const std::vector<std::string> q = Wrap(UiSize::kSmall, quote_, kW - 2 * kPad - 24, 3);
    if (!q.empty()) {
        const int lh = LineHeight(UiSize::kSmall);
        Fill({kPad, y - 4, 4, static_cast<int>(q.size()) * lh + 8}, kInk3);
        for (const std::string& line : q) {
            Text(UiSize::kSmall, line, kPad + 20, y + Ascender(UiSize::kSmall), kInk2);
            y += lh;
        }
        y += 24;
        HLine(kPad, y, kW - 2 * kPad);
        y += 16;
    }
    footer_ = {0, kH - 110, kW, 110};
    area_ = {kPad, y, kW - 2 * kPad, footer_.y - y - 10};
    per_page_ = std::max(1, area_.h / LineHeight(kText));
    DrawAnswer();
    DrawFooter();
}

void AiAnswerView::DrawAnswer() {
    Fill({0, area_.y, kW, area_.h}, kWhite);
    lines_ = aiui::Lines(kText, text_, area_.w);
    if (!error_.empty()) {
        if (!lines_.empty()) lines_.push_back(std::string());
        for (std::string& l : aiui::Lines(kText, "Lỗi: " + error_, area_.w)) lines_.push_back(std::move(l));
    }
    pages_ = std::max(1, (static_cast<int>(lines_.size()) + per_page_ - 1) / per_page_);
    page_ = std::min(page_, pages_ - 1);
    const int lh = LineHeight(kText);
    int y = area_.y + Ascender(kText);
    if (lines_.empty() && !done_) {
        Text(kText, "…", area_.x, y, kInk3);
        return;
    }
    const int first = page_ * per_page_;
    for (int i = first; i < std::min<int>(first + per_page_, lines_.size()); ++i) {
        Text(kText, lines_[i], area_.x, y);
        y += lh;
    }
}

void AiAnswerView::DrawFooter() {
    Fill(footer_, kWhite);
    HLine(kPad, footer_.y, kW - 2 * kPad);
    const int mid = footer_.y + 56;
    std::string status = status_;
    if (speaking_) status = "Đang đọc…";
    stop_ = {};
    int right = kW - kPad;
    if (speaking_) {
        stop_ = {kW - kPad - 150, mid - 30, 150, 60};
        RoundFrame(stop_, 12, 3, kBlack);
        TextMiddle(UiSize::kBodyBold, "Dừng đọc", stop_, true);
        right = stop_.x - 20;
    }
    if (pages_ > 1) {
        const std::string p = std::to_string(page_ + 1) + "/" + std::to_string(pages_);
        right -= TextRight(UiSize::kSmallBold, "Trang " + p, right, mid + 8) + 16;
    }
    Text(UiSize::kSmall, status, kPad, mid + 8, kInk2, kWhite, std::max(40, right - kPad - 10));
}

void AiAnswerView::Refresh(bool final) {
    metalio_panel_refresh_area(final ? METALIO_REFRESH_GRAY : METALIO_REFRESH_FAST, 0, area_.y, kW, kH - area_.y);
}
