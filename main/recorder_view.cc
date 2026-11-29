#include "recorder_view.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "metalio_bsp.h"
#include "metalio_keys.h"
#include "metalio_rtc.h"
#include "metalio_touch.h"
#include "opus_check.h"
#include "settings.h"

#define TAG "Recorder"

using namespace ui;

namespace {

constexpr int kRate = METALIO_AUDIO_RATE;
constexpr int kMaxSamples = 10 * kRate; // 10 s
constexpr int kMinSamples = kRate * 3 / 10; // shorter than 0.3 s: a slip, not a recording
constexpr int64_t kLiveEveryUs = 250 * 1000; // meter and time while recording / playing
constexpr const char* kFolder = METALIO_SD_MOUNT "/Ghi âm";
constexpr int kTouchKeyY = 1250; // raw y past the display: the touch keys (app_main TouchKeyAt)

std::string Seconds(int samples) {
    const int tenths = samples * 10 / kRate;
    char buf[32];
    snprintf(buf, sizeof(buf), "%d,%d giây", tenths / 10, tenths % 10);
    return buf;
}

// Wait for the finger to leave the glass.
void WaitRelease() {
    metalio_touch_point_t p;
    while (metalio_touch_read(&p)) vTaskDelay(pdMS_TO_TICKS(10));
}

void PutLe(FILE* f, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) fputc((v >> (8 * i)) & 0xFF, f);
}

} // namespace

bool RecorderView::Run(bool sd_ok) {
    sd_ok_ = sd_ok;
    audio_ok_ = false;
    state_ = State::kIdle;
    samples_ = 0;
    level_ = 0;
    file_note_ = sd_ok ? "Tệp WAV lưu vào thẻ nhớ, thư mục \"Ghi âm\"" : "Không có thẻ nhớ: không lưu tệp";
    opus_note_.clear();
    state_note_ = "Đang bật mic và loa…";
    clip_ = static_cast<int16_t*>(heap_caps_malloc(kMaxSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    DrawAll();
    metalio_panel_refresh(METALIO_REFRESH_FULL);

    opus_note_ = RunOpusCheck().Summary();
    metalio_audio_set_volume(Settings::Get().Index(Setting::kVolume) * 10);
    const esp_err_t err = clip_ ? metalio_audio_open() : ESP_ERR_NO_MEM;
    audio_ok_ = err == ESP_OK;
    if (audio_ok_) {
        state_note_ = "Giữ nút tròn để ghi (tối đa 10 giây), thả ra để nghe lại.";
    } else if (err == ESP_ERR_TIMEOUT) {
        state_note_ = "Chip âm thanh không chạy (không có xung I2S).";
    } else if (err == ESP_ERR_NOT_FOUND) {
        state_note_ = "Chip âm thanh không trả lời lệnh chế độ.";
    } else {
        state_note_ = std::string("Không bật được âm thanh: ") + esp_err_to_name(err);
    }
    DrawButton(); // black now if the audio path is up
    DrawInfo();
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, live_.y, kW, kH - live_.y);

    bool was_down[3] = {MetalioKeys_IsDown(0), MetalioKeys_IsDown(1), MetalioKeys_IsDown(2)};
    bool leave = false;
    bool idle = false;
    // The app's standby timer does not run in here: left alone, the screen
    // would keep the I2S path (and its PM lock) up until the battery is flat.
    int64_t last_input = esp_timer_get_time();
    while (!leave) {
        metalio_touch_point_t p;
        if (metalio_touch_read(&p)) {
            last_input = esp_timer_get_time();
            if (p.raw_y >= kTouchKeyY) { // a touch key: the left one goes back
                WaitRelease();
                leave = p.raw_x < 150;
            } else if (BackButton().Hit(p.start_x, p.start_y, 16)) {
                WaitRelease();
                leave = true;
            } else if (audio_ok_ && button_.Hit(p.start_x, p.start_y)) {
                Record(); // until the finger lifts (or 10 s), then plays it back
            } else if (const int d = HitStepper(stepper_, p.start_x, p.start_y); d != 0) {
                WaitRelease();
                StepVolume(d);
            } else if (audio_ok_ && samples_ > 0 && replay_.Hit(p.start_x, p.start_y, 8)) {
                WaitRelease();
                Play();
            } else {
                WaitRelease();
            }
        }
        MetalioKeys_TakeEdge();
        for (int k = 0; k < 3; ++k) {
            const bool down = MetalioKeys_IsDown(k);
            if (down && !was_down[k]) {
                last_input = esp_timer_get_time();
                if (k == 0) leave = true; // BOOT: back
                else StepVolume(k == 1 ? 1 : -1);
            }
            was_down[k] = down;
        }
        // The power key as soon as it goes down: its click (rest) and its long
        // press (power off) are latched by the key task and handled by the
        // app once we are out; waiting here for the click would ignore a hold.
        if (MetalioKeys_HasPowerClick() || MetalioKeys_IsDown(3)) leave = true;
        if (!leave && esp_timer_get_time() - last_input >= Settings::Get().StandbyAfterUs()) {
            ESP_LOGI(TAG, "idle: leaving");
            leave = idle = true;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    metalio_audio_close();
    heap_caps_free(clip_);
    clip_ = nullptr;
    // BOOT still down would reach the app's key loop as a fresh press.
    for (int i = 0; i < 100 && MetalioKeys_IsDown(0); ++i) vTaskDelay(pdMS_TO_TICKS(20));
    return idle;
}

void RecorderView::DrawAll() {
    metalio_panel_clear();
    StatusBar();
    const int top = Header("Ghi âm", true, "Mic và loa");
    button_ = {kW / 2 - 150, top + 70, 300, 300};
    live_ = {0, button_.y - 10, kW, 0};
    meter_ = {kPad + 60, button_.Bottom() + 110, kW - 2 * kPad - 60, 34};
    live_.h = meter_.Bottom() + 12 - live_.y;
    DrawButton();
    DrawTime(samples_);
    DrawMeter(0);
    DrawVolume();
    DrawInfo();
}

void RecorderView::DrawButton() {
    Fill({button_.x - 4, button_.y - 4, button_.w + 8, button_.h + 8}, kWhite);
    const int cx = button_.CenterX(), cy = button_.CenterY(), r = button_.w / 2;
    const bool recording = state_ == State::kRecording;
    if (recording) {
        Disc(cx, cy, r, kBlack);
    } else {
        Ring(cx, cy, r, 6, audio_ok_ ? kBlack : kInk3);
    }
    const uint8_t ink = recording ? kWhite : audio_ok_ ? kBlack : kInk3;
    const uint8_t paper = recording ? kBlack : kWhite;
    if (state_ == State::kPlaying) {
        DrawIcon(Icon::kVolume, cx - 56, cy - 80, 112, ink, paper);
    } else {
        DrawIcon(Icon::kMic, cx - 56, cy - 80, 112, ink, paper);
    }
    const char* label = recording ? "Đang ghi" : state_ == State::kPlaying ? "Đang phát" : "Giữ để ghi";
    TextCenter(UiSize::kLargeBold, label, cx, cy + 82, ink, paper);
}

void RecorderView::DrawTime(int samples) {
    const Rect r{0, button_.Bottom() + 16, kW, 80};
    Fill(r, kWhite);
    TextCenter(UiSize::kHuge, Seconds(samples), kW / 2, r.y + 50);
    TextCenter(UiSize::kSmall, "tối đa 10 giây", kW / 2, r.y + 80, kInk2);
}

void RecorderView::DrawMeter(int level) {
    // Black on white only: drawn again with DU while recording.
    Fill({0, meter_.y - 4, kW, meter_.h + 8}, kWhite);
    Text(UiSize::kSmall, "Mức", kPad, meter_.CenterY() + 9, kBlack);
    Frame(meter_, 3, kBlack);
    const int inner = meter_.w - 12;
    const int w = inner * std::clamp(level, 0, 100) / 100;
    if (w > 0) Fill({meter_.x + 6, meter_.y + 6, w, meter_.h - 12}, kBlack);
    // Ticks every 10 dB (the meter spans -60..0 dBFS).
    for (int i = 1; i < 6; ++i) Fill({meter_.x + 6 + inner * i / 6, meter_.Bottom() + 2, 2, 6}, kBlack);
}

void RecorderView::DrawVolume() {
    const int y = Section("ÂM LƯỢNG LOA", meter_.Bottom() + 40);
    stepper_ = {kPad, y + 20, 300, 72};
    char value[16];
    snprintf(value, sizeof(value), "%d%%", Settings::Get().Index(Setting::kVolume) * 10);
    Stepper(stepper_, value);
    replay_ = {kW - kPad - 250, stepper_.y, 250, stepper_.h};
    const bool can = audio_ok_ && samples_ > 0;
    RoundFill(replay_.Inset(-2), 12, kWhite);
    RoundFrame(replay_, 12, 3, can ? kBlack : kRule);
    DrawIcon(Icon::kPlay, replay_.x + 26, replay_.CenterY() - 18, 36, can ? kBlack : kRule);
    TextMiddle(UiSize::kBodyBold, "Nghe lại", {replay_.x + 70, replay_.y, replay_.w - 80, replay_.h}, false,
               can ? kBlack : kRule);
}

void RecorderView::DrawInfo() {
    const int top = stepper_.Bottom() + 30;
    Fill({0, top, kW, kH - top}, kWhite);
    int y = top + 40;
    for (const std::string& line : Wrap(UiSize::kBody, state_note_, kW - 2 * kPad, 3)) {
        Text(UiSize::kBody, line, kPad, y);
        y += LineHeight(UiSize::kBody);
    }
    y += 16;
    for (const std::string& line : Wrap(UiSize::kSmall, file_note_, kW - 2 * kPad, 3)) {
        Text(UiSize::kSmall, line, kPad, y, kInk2);
        y += LineHeight(UiSize::kSmall);
    }
    if (!opus_note_.empty()) Text(UiSize::kSmall, opus_note_, kPad, y + 8, kInk2, kWhite, kW - 2 * kPad);
}

void RecorderView::RefreshLive(bool final) {
    metalio_panel_refresh_area(final ? METALIO_REFRESH_GRAY : METALIO_REFRESH_FAST, live_.x, live_.y, live_.w,
                               live_.h);
}

void RecorderView::RefreshStatus() {
    StatusBar();
    const Rect m = MicMark();
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, m.x - 4, 0, m.w + 8, kStatusH);
}

void RecorderView::StepVolume(int delta) {
    if (!Settings::Get().Step(Setting::kVolume, delta)) return;
    metalio_audio_set_volume(Settings::Get().Index(Setting::kVolume) * 10);
    DrawVolume();
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, stepper_.x, stepper_.y, stepper_.w, stepper_.h);
}

void RecorderView::Record() {
    if (metalio_audio_capture_start() != ESP_OK) {
        WaitRelease();
        return;
    }
    const int64_t t0 = esp_timer_get_time();
    state_ = State::kRecording;
    samples_ = 0;
    RefreshStatus(); // the mic mark
    DrawButton();
    DrawTime(0);
    DrawMeter(0);
    RefreshLive(false);
    metalio_touch_point_t p;
    bool held = true;
    int64_t next_live = esp_timer_get_time() + kLiveEveryUs;
    while (samples_ < kMaxSamples) {
        samples_ += static_cast<int>(metalio_audio_read(clip_ + samples_, kMaxSamples - samples_, 0));
        if (held) held = metalio_touch_read(&p);
        if (!held) break;
        if (esp_timer_get_time() >= next_live) {
            DrawTime(samples_);
            DrawMeter(metalio_audio_level());
            RefreshLive(false);
            next_live = esp_timer_get_time() + kLiveEveryUs;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    metalio_audio_capture_stop();
    while (samples_ < kMaxSamples) { // what is still queued
        const size_t n = metalio_audio_read(clip_ + samples_, kMaxSamples - samples_, 0);
        if (n == 0) break;
        samples_ += static_cast<int>(n);
    }
    const size_t dropped = metalio_audio_capture_dropped();
    ESP_LOGI(TAG, "recorded %d samples in %d ms (dropped %u)", samples_,
             static_cast<int>((esp_timer_get_time() - t0) / 1000), static_cast<unsigned>(dropped));
    state_ = State::kIdle;
    RefreshStatus();
    if (held) WaitRelease(); // 10 s reached under the finger
    if (samples_ < kMinSamples) {
        samples_ = 0;
        state_note_ = "Giữ nút lâu hơn một chút để ghi.";
        DrawButton();
        DrawTime(0);
        DrawMeter(0);
        DrawVolume();
        DrawInfo();
        metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, live_.y, kW, kH - live_.y);
        return;
    }
    Play();
    std::string path;
    if (!sd_ok_) {
        file_note_ = "Không có thẻ nhớ: không lưu tệp";
    } else if (SaveWav(&path)) {
        file_note_ = "Đã lưu " + path.substr(strlen(METALIO_SD_MOUNT) + 1);
    } else {
        file_note_ = "Không ghi được tệp lên thẻ nhớ";
    }
    state_note_ = "Đã ghi " + Seconds(samples_) + (dropped ? " (mất " + std::to_string(dropped) + " mẫu)" : "") +
                  ". Giữ nút để ghi lại, hoặc nghe lại.";
    DrawVolume();
    DrawInfo();
    metalio_panel_refresh_area(METALIO_REFRESH_GRAY, 0, stepper_.y, kW, kH - stepper_.y);
}

void RecorderView::Play() {
    state_ = State::kPlaying;
    DrawButton();
    DrawTime(samples_);
    DrawMeter(0);
    RefreshLive(false);
    int sent = 0;
    bool stopped = false;
    int64_t next_live = esp_timer_get_time() + kLiveEveryUs;
    metalio_touch_point_t p;
    // The queue only drains while the chip clocks I2S: if it stops (the chip
    // reset), give up instead of waiting here for a touch.
    int last_played = -1; // sent minus still queued: grows while the DMA takes samples
    int64_t last_progress = esp_timer_get_time();
    while (sent < samples_ || metalio_audio_play_pending() > 0) {
        if (sent < samples_) sent += static_cast<int>(metalio_audio_write(clip_ + sent, samples_ - sent, 0));
        if (metalio_touch_read(&p)) { // a touch stops it
            metalio_audio_play_flush();
            WaitRelease();
            stopped = true;
            break;
        }
        const size_t pending = metalio_audio_play_pending();
        const int played = sent - static_cast<int>(pending);
        if (played != last_played) {
            last_played = played;
            last_progress = esp_timer_get_time();
        } else if (esp_timer_get_time() - last_progress > 1000 * 1000) {
            ESP_LOGW(TAG, "playback stalled (%u queued): no I2S clock", static_cast<unsigned>(pending));
            metalio_audio_play_flush();
            stopped = true;
            break;
        }
        if (esp_timer_get_time() >= next_live) {
            const int left = static_cast<int>(samples_ - sent + metalio_audio_play_pending());
            DrawTime(std::max(0, samples_ - left));
            DrawMeter(metalio_audio_level());
            RefreshLive(false);
            next_live = esp_timer_get_time() + kLiveEveryUs;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    metalio_audio_play_finish(stopped ? 300 : 1000); // the DMA tail, then the amplifier off
    state_ = State::kIdle;
    DrawButton();
    DrawTime(samples_);
    DrawMeter(0);
    RefreshLive(true);
}

bool RecorderView::SaveWav(std::string* path) {
    mkdir(kFolder, 0775);
    char name[96];
    const time_t now = time(nullptr);
    struct tm t = {};
    localtime_r(&now, &t);
    struct stat st;
    if (MetalioRtc_TimeValid() && t.tm_year + 1900 >= 2024) {
        snprintf(name, sizeof(name), "%s/%04d-%02d-%02d %02d-%02d-%02d.wav", kFolder, t.tm_year + 1900,
                 t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    } else {
        for (int i = 1; i < 1000; ++i) { // no clock: the first free number
            snprintf(name, sizeof(name), "%s/Bản ghi %03d.wav", kFolder, i);
            if (stat(name, &st) != 0) break;
        }
    }
    FILE* f = fopen(name, "wb");
    if (!f) {
        ESP_LOGW(TAG, "cannot create %s", name);
        return false;
    }
    const uint32_t data = static_cast<uint32_t>(samples_) * 2;
    fwrite("RIFF", 1, 4, f);
    PutLe(f, 36 + data, 4);
    fwrite("WAVEfmt ", 1, 8, f);
    PutLe(f, 16, 4);       // fmt chunk size
    PutLe(f, 1, 2);        // PCM
    PutLe(f, 1, 2);        // mono
    PutLe(f, kRate, 4);
    PutLe(f, kRate * 2, 4); // bytes per second
    PutLe(f, 2, 2);        // block align
    PutLe(f, 16, 2);       // bits per sample
    fwrite("data", 1, 4, f);
    PutLe(f, data, 4);
    // ferror: the header's fputc / fwrite results are not checked one by one.
    const bool ok = fwrite(clip_, 2, samples_, f) == static_cast<size_t>(samples_) && !ferror(f); // little-endian already
    const bool closed = fclose(f) == 0;
    if (!ok || !closed) {
        ESP_LOGW(TAG, "write failed: %s", name);
        remove(name);
        return false;
    }
    ESP_LOGI(TAG, "saved %s (%u bytes)", name, static_cast<unsigned>(44 + data));
    *path = name;
    return true;
}
