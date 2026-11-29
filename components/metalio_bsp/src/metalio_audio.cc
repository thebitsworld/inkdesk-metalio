// inkdesk: microphone and speaker through the Bluetooth audio chip, mode 1
// (local amplifier + microphone). After CloudZao v2.0.83 (MIT)
// common/audio/bluetooth/bt_audio_codec.cc and bluetooth_audio.cc:
//   - I2S duplex, ESP as slave (the chip drives BCLK/WS), 16 kHz, Philips,
//     32-bit stereo slots. bclk_div 8: the driver's slave minimum (it raised
//     the vendor's unset value to 8 with a warning; same clocking).
//   - Capture: the left slot is the microphone (the vendor's channel 0; the
//     right one is its playback reference), 32-bit >> 12, clipped to 16 bit.
//     Checked on the device 29 Nov 2026: speech peaks 2300..16800 on the
//     left, 0 on the right; 160000 samples in 10.13 s, none dropped.
//   - Playback: each mono sample into both slots, scaled by (volume/100)^2
//     << 16 (the AT volume command is unconfirmed: software volume).
//   - PA_EN (TCA P0.4) only while playing; the shared P14 rail stays on as
//     before (the vendor cuts it only for a reset: 3 s with the motor
//     discharging, and mode 4 is not integrated anywhere).
// One I/O task reads a DMA block, then writes one: TX stays in step with RX
// (same clock). 8 blocks of 15 ms each way ride over a panel waveform, whose
// feeder tasks run at the top priority on both cores.

#include "metalio_bsp.h"

#include "config.h"
#include "epd_board_metalio_eink4_plus.h"
#include "metalio_bt_uart.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include <driver/i2s_std.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#define TAG "Audio"

namespace {

constexpr int kRate = AUDIO_INPUT_SAMPLE_RATE;
static_assert(kRate == METALIO_AUDIO_RATE, "board rate");
constexpr int kFrames = 240;               // per DMA block: 15 ms
constexpr int kDmaBlocks = 8;              // 120 ms each way
constexpr size_t kQueueSamples = kRate * 2; // 2 s each way, in PSRAM
constexpr int kTaskPriority = configMAX_PRIORITIES - 2; // under the panel feeders only
constexpr int kNoClockMs = 400;            // first DMA block expected by then

// Single producer, single consumer queue of samples; counters only grow.
class Queue {
public:
    bool Alloc(size_t n) {
        buf_ = static_cast<int16_t*>(heap_caps_malloc(n * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        size_ = buf_ ? n : 0;
        head_.store(0);
        tail_.store(0);
        return buf_ != nullptr;
    }
    void Release() {
        heap_caps_free(buf_);
        buf_ = nullptr;
        size_ = 0;
    }
    size_t Used() const { return head_.load(std::memory_order_acquire) - tail_.load(std::memory_order_acquire); }
    size_t Room() const { return size_ - Used(); }
    // Producer.
    size_t Push(const int16_t* src, size_t n) {
        const size_t h = head_.load(std::memory_order_relaxed);
        n = std::min(n, size_ - (h - tail_.load(std::memory_order_acquire)));
        const size_t at = h % size_, first = std::min(n, size_ - at);
        memcpy(buf_ + at, src, first * sizeof(int16_t));
        memcpy(buf_, src + first, (n - first) * sizeof(int16_t));
        head_.store(h + n, std::memory_order_release);
        return n;
    }
    // Consumer.
    size_t Pop(int16_t* dst, size_t n) {
        const size_t t = tail_.load(std::memory_order_relaxed);
        n = std::min(n, head_.load(std::memory_order_acquire) - t);
        const size_t at = t % size_, first = std::min(n, size_ - at);
        memcpy(dst, buf_ + at, first * sizeof(int16_t));
        memcpy(dst + first, buf_, (n - first) * sizeof(int16_t));
        tail_.store(t + n, std::memory_order_release);
        return n;
    }
    void Drop() { tail_.store(head_.load(std::memory_order_acquire), std::memory_order_release); } // consumer

private:
    int16_t* buf_ = nullptr;
    size_t size_ = 0;
    std::atomic<size_t> head_{0}, tail_{0};
};

std::mutex s_api; // open / close
i2s_chan_handle_t s_tx = nullptr, s_rx = nullptr;
int32_t* s_rx_buf = nullptr; // one DMA block, internal RAM
int32_t* s_tx_buf = nullptr;
int16_t* s_mono = nullptr;
TaskHandle_t s_task = nullptr;
StaticSemaphore_t s_done_storage;
SemaphoreHandle_t s_done = nullptr;
Queue s_capture, s_play;

std::atomic<bool> s_open{false}, s_stop{false}, s_capturing{false}, s_pa_on{false}, s_pa_known{false}, s_flush{false};
std::atomic<uint32_t> s_blocks{0};          // DMA blocks read since open
std::atomic<size_t> s_dropped{0};
std::atomic<int> s_peak_play{0}, s_peak_cap{0}; // since the last metalio_audio_level()
std::atomic<int> s_peak_left{0}, s_peak_right{0}; // of this capture, for the log
std::atomic<int64_t> s_played_until{0};      // when the last queued sample leaves the DMA
std::atomic<int> s_volume{70};

void Max(std::atomic<int>& a, int v) {
    int old = a.load(std::memory_order_relaxed);
    while (v > old && !a.compare_exchange_weak(old, v, std::memory_order_relaxed)) {
    }
}

int Clip16(int32_t v) {
    return v > INT16_MAX ? INT16_MAX : v < -INT16_MAX ? -INT16_MAX : v;
}

void IoTask(void*) {
    while (!s_stop.load()) {
        size_t got = 0;
        const esp_err_t err =
            i2s_channel_read(s_rx, s_rx_buf, kFrames * 2 * sizeof(int32_t), &got, pdMS_TO_TICKS(100));
        if (err != ESP_OK || got == 0) continue; // no clock (yet): nothing to write either
        const int frames = static_cast<int>(got / (2 * sizeof(int32_t)));
        s_blocks.fetch_add(1, std::memory_order_relaxed);

        if (s_capturing.load(std::memory_order_relaxed)) {
            int peak = 0, peak_r = 0;
            for (int i = 0; i < frames; ++i) {
                const int v = Clip16(s_rx_buf[2 * i] >> 12);
                s_mono[i] = static_cast<int16_t>(v);
                peak = std::max(peak, std::abs(v));
                peak_r = std::max(peak_r, std::abs(Clip16(s_rx_buf[2 * i + 1] >> 12)));
            }
            Max(s_peak_cap, peak);
            Max(s_peak_left, peak);
            Max(s_peak_right, peak_r);
            const size_t pushed = s_capture.Push(s_mono, frames);
            if (pushed < static_cast<size_t>(frames)) s_dropped.fetch_add(frames - pushed, std::memory_order_relaxed);
        }

        // One block out per block in.
        if (s_flush.exchange(false)) s_play.Drop();
        const size_t n = s_play.Pop(s_mono, frames);
        const int32_t gain = static_cast<int32_t>(std::lround(std::pow(s_volume.load() / 100.0, 2) * 65536.0));
        int peak = 0;
        for (int i = 0; i < frames; ++i) {
            const int32_t s = i < static_cast<int>(n) ? s_mono[i] : 0;
            peak = std::max(peak, std::abs(static_cast<int>(s)));
            const int32_t v = s * gain; // at most 32767 * 65536: fits
            s_tx_buf[2 * i] = v;
            s_tx_buf[2 * i + 1] = v;
        }
        if (n > 0) {
            Max(s_peak_play, peak);
            s_played_until.store(esp_timer_get_time() + int64_t(kDmaBlocks + 1) * kFrames * 1000000 / kRate);
        }
        size_t written = 0;
        i2s_channel_write(s_tx, s_tx_buf, frames * 2 * sizeof(int32_t), &written, pdMS_TO_TICKS(100));
    }
    xSemaphoreGive(s_done);
    vTaskSuspend(nullptr); // deleted by Teardown once it has seen s_done
}

void SetPa(bool on) {
    if (s_pa_known.load() && s_pa_on.load() == on) return;
    const esp_err_t err = epd_board_metalio_eink4_plus_pa_set(on);
    // A failed write leaves the pin unknown (the expander keeps the wanted
    // level and applies it with its next write), so the next call of either
    // kind goes to the expander again instead of trusting s_pa_on.
    s_pa_on.store(on);
    s_pa_known.store(err == ESP_OK);
    if (err != ESP_OK) ESP_LOGW(TAG, "amplifier %s failed: %s", on ? "on" : "off", esp_err_to_name(err));
}

// Everything open() may have made, in reverse; s_api held.
void Teardown() {
    s_open.store(false);
    if (s_task) {
        s_stop.store(true);
        xSemaphoreTake(s_done, portMAX_DELAY);
        vTaskDelete(s_task);
        s_task = nullptr;
    }
    s_capturing.store(false);
    SetPa(false);
    for (i2s_chan_handle_t* h : {&s_tx, &s_rx}) {
        if (!*h) continue;
        i2s_channel_disable(*h); // ESP_ERR_INVALID_STATE when never enabled: fine
        i2s_del_channel(*h);
        *h = nullptr;
    }
    heap_caps_free(s_rx_buf);
    heap_caps_free(s_tx_buf);
    heap_caps_free(s_mono);
    s_rx_buf = s_tx_buf = nullptr;
    s_mono = nullptr;
    s_capture.Release();
    s_play.Release();
    s_open.store(false);
}

esp_err_t StartI2s() {
    i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_SLAVE);
    chan.dma_desc_num = kDmaBlocks;
    chan.dma_frame_num = kFrames;
    chan.auto_clear_after_cb = true; // an underrun plays silence
    esp_err_t err = i2s_new_channel(&chan, &s_tx, &s_rx);
    if (err != ESP_OK) return err;

    i2s_std_config_t std = {};
    std.clk_cfg.sample_rate_hz = kRate;
    std.clk_cfg.clk_src = I2S_CLK_SRC_DEFAULT;
#if SOC_I2S_HW_VERSION_2
    std.clk_cfg.ext_clk_freq_hz = 0;
#endif
    std.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
#if SOC_I2S_HW_VERSION_2
    std.clk_cfg.bclk_div = 8; // slave: the driver's minimum (it sets 8 itself, with a warning)
#endif
    std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
    std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    std.gpio_cfg.bclk = AUDIO_I2S_BCLK;
    std.gpio_cfg.ws = AUDIO_I2S_WS;
    std.gpio_cfg.dout = AUDIO_I2S_DOUT;
    std.gpio_cfg.din = AUDIO_I2S_DIN;
    if ((err = i2s_channel_init_std_mode(s_tx, &std)) != ESP_OK) return err;
    if ((err = i2s_channel_init_std_mode(s_rx, &std)) != ESP_OK) return err;
    // Silence queued before the clock starts, so TX never runs dry at the start.
    memset(s_tx_buf, 0, kFrames * 2 * sizeof(int32_t));
    for (int i = 0; i < kDmaBlocks; ++i) {
        size_t loaded = 0;
        i2s_channel_preload_data(s_tx, s_tx_buf, kFrames * 2 * sizeof(int32_t), &loaded);
        if (loaded == 0) break;
    }
    if ((err = i2s_channel_enable(s_tx)) != ESP_OK) return err;
    return i2s_channel_enable(s_rx);
}

esp_err_t OpenOnce() {
    if (!bt_uart::Mode1Confirmed()) {
        bt_uart::Session uart(8000); // at boot the VCOM read holds it for about 2 s
        if (!uart.ok()) return ESP_ERR_TIMEOUT;
        if (!uart.EnterMode1(2)) return ESP_ERR_NOT_FOUND;
    }
    const size_t block = kFrames * 2 * sizeof(int32_t);
    s_rx_buf = static_cast<int32_t*>(heap_caps_malloc(block, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    s_tx_buf = static_cast<int32_t*>(heap_caps_malloc(block, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    s_mono = static_cast<int16_t*>(heap_caps_malloc(kFrames * sizeof(int16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    if (!s_rx_buf || !s_tx_buf || !s_mono || !s_capture.Alloc(kQueueSamples) || !s_play.Alloc(kQueueSamples))
        return ESP_ERR_NO_MEM;
    esp_err_t err = StartI2s();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S start failed: %s", esp_err_to_name(err));
        return err;
    }
    if (s_done == nullptr) s_done = xSemaphoreCreateBinaryStatic(&s_done_storage);
    xSemaphoreTake(s_done, 0);
    s_stop.store(false);
    s_flush.store(false);
    s_blocks.store(0);
    if (xTaskCreate(IoTask, "audio_io", 4096, nullptr, kTaskPriority, &s_task) != pdPASS) {
        s_task = nullptr;
        return ESP_ERR_NO_MEM;
    }
    const int64_t deadline = esp_timer_get_time() + kNoClockMs * 1000;
    while (s_blocks.load() == 0 && esp_timer_get_time() < deadline) vTaskDelay(pdMS_TO_TICKS(10));
    return s_blocks.load() > 0 ? ESP_OK : ESP_ERR_TIMEOUT;
}

} // namespace

extern "C" esp_err_t metalio_audio_open(void) {
    std::lock_guard<std::mutex> lock(s_api);
    if (s_open.load()) return ESP_OK;
    const int64_t t0 = esp_timer_get_time();
    esp_err_t err = OpenOnce();
    if (err == ESP_ERR_TIMEOUT && bt_uart::Mode1Confirmed()) {
        // No I2S clock although mode 1 was set at boot: the chip may have
        // reset. Set the mode again once.
        ESP_LOGW(TAG, "no I2S clock: setting mode 1 again");
        Teardown();
        bt_uart::ForgetMode();
        err = OpenOnce();
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "open failed: %s", esp_err_to_name(err));
        Teardown();
        return err;
    }
    s_open.store(true);
    ESP_LOGI(TAG, "open in %d ms (internal free %u)", static_cast<int>((esp_timer_get_time() - t0) / 1000),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    return ESP_OK;
}

extern "C" void metalio_audio_close(void) {
    std::lock_guard<std::mutex> lock(s_api);
    if (!s_open.load() && !s_task && !s_tx && !s_rx) return;
    Teardown();
    ESP_LOGI(TAG, "closed");
}

extern "C" bool metalio_audio_is_open(void) {
    return s_open.load();
}

extern "C" esp_err_t metalio_audio_capture_start(void) {
    if (!s_open.load()) return ESP_ERR_INVALID_STATE;
    s_capturing.store(false);
    s_capture.Drop();
    s_dropped.store(0);
    s_peak_left.store(0);
    s_peak_right.store(0);
    s_capturing.store(true);
    return ESP_OK;
}

extern "C" void metalio_audio_capture_stop(void) {
    if (!s_capturing.exchange(false)) return;
    // Which slot carries the microphone is the vendor's word; the log lets a
    // device test confirm it (speak: the left peak should be far higher).
    ESP_LOGI(TAG, "capture stopped: peak left %d right %d, dropped %u", s_peak_left.load(), s_peak_right.load(),
             static_cast<unsigned>(s_dropped.load()));
}

extern "C" bool metalio_audio_capturing(void) {
    return s_capturing.load();
}

extern "C" size_t metalio_audio_read(int16_t* dst, size_t samples, uint32_t timeout_ms) {
    if (!s_open.load() || !dst || samples == 0) return 0;
    const int64_t deadline = esp_timer_get_time() + int64_t(timeout_ms) * 1000;
    while (s_capture.Used() == 0) {
        if (!s_capturing.load() || esp_timer_get_time() >= deadline) return 0;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return s_capture.Pop(dst, samples);
}

extern "C" size_t metalio_audio_capture_dropped(void) {
    return s_dropped.load();
}

extern "C" size_t metalio_audio_write(const int16_t* src, size_t samples, uint32_t timeout_ms) {
    if (!s_open.load() || !src) return 0;
    SetPa(true);
    const int64_t deadline = esp_timer_get_time() + int64_t(timeout_ms) * 1000;
    size_t done = 0;
    while (done < samples) {
        done += s_play.Push(src + done, samples - done);
        if (done == samples || esp_timer_get_time() >= deadline) break;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return done;
}

extern "C" size_t metalio_audio_play_pending(void) {
    return s_open.load() ? s_play.Used() : 0;
}

extern "C" void metalio_audio_play_flush(void) {
    if (s_open.load()) s_flush.store(true);
}

extern "C" bool metalio_audio_play_finish(uint32_t timeout_ms) {
    const int64_t deadline = esp_timer_get_time() + int64_t(timeout_ms) * 1000;
    bool drained = !s_open.load();
    while (!drained && esp_timer_get_time() < deadline) {
        drained = s_play.Used() == 0 && !s_flush.load() && esp_timer_get_time() >= s_played_until.load();
        if (!drained) vTaskDelay(pdMS_TO_TICKS(10));
    }
    SetPa(false);
    return drained;
}

extern "C" int metalio_audio_level(void) {
    int peak = s_peak_play.exchange(0);
    const int cap = s_peak_cap.exchange(0);
    if (peak == 0) peak = cap;
    if (peak <= 0) return 0;
    const float db = 20.0f * std::log10(static_cast<float>(peak) / 32767.0f); // -90 .. 0
    return std::clamp(static_cast<int>(std::lround((db + 60.0f) * 100.0f / 60.0f)), 0, 100);
}

extern "C" void metalio_audio_set_volume(int percent) {
    s_volume.store(std::clamp(percent, 0, 100));
}

extern "C" int metalio_audio_volume(void) {
    return s_volume.load();
}
