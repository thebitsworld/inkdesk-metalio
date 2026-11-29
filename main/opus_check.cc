#include "opus_check.h"

#include <cmath>
#include <cstdio>
#include <vector>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <opus_decoder.h>
#include <opus_encoder.h>

#define TAG "OpusCheck"

namespace {

constexpr int kRate = 16000, kFrameMs = 60, kFrame = kRate / 1000 * kFrameMs, kFrames = 16; // 0.96 s

struct Job {
    OpusCheck result;
    SemaphoreHandle_t done;
};

void Work(void* arg) {
    Job& job = *static_cast<Job*>(arg);
    OpusCheck& r = job.result;
    {
        OpusEncoderWrapper enc(kRate, 1, kFrameMs);
        OpusDecoderWrapper dec(kRate, 1, kFrameMs);
        enc.SetDtx(false); // a tone throughout: every frame must carry it
        // A vowel-like test signal: 220 Hz with harmonics, at about -12 dBFS.
        std::vector<int16_t> in(kFrame * kFrames);
        for (size_t i = 0; i < in.size(); ++i) {
            const double t = static_cast<double>(i) / kRate;
            const double v = 0.5 * std::sin(2 * M_PI * 220 * t) + 0.3 * std::sin(2 * M_PI * 440 * t) +
                             0.2 * std::sin(2 * M_PI * 1100 * t);
            in[i] = static_cast<int16_t>(v * 8000);
        }
        double e_in = 0, e_out = 0;
        int64_t t_enc = 0, t_dec = 0;
        bool ok = true;
        for (int f = 0; f < kFrames && ok; ++f) {
            std::vector<int16_t> pcm(in.begin() + f * kFrame, in.begin() + (f + 1) * kFrame);
            std::vector<uint8_t> packet;
            int64_t t0 = esp_timer_get_time();
            ok = enc.Encode(std::move(pcm), packet) && !packet.empty();
            t_enc += esp_timer_get_time() - t0;
            if (!ok) break;
            r.bytes += static_cast<int>(packet.size());
            std::vector<int16_t> out;
            t0 = esp_timer_get_time();
            ok = dec.Decode(std::move(packet), out) && static_cast<int>(out.size()) == kFrame;
            t_dec += esp_timer_get_time() - t0;
            if (!ok) break;
            ++r.frames;
            if (f < 2) continue; // the codec's start-up
            for (int i = 0; i < kFrame; ++i) {
                const double a = in[f * kFrame + i], b = out[i];
                e_in += a * a;
                e_out += b * b;
            }
        }
        if (r.frames > 0) {
            r.encode_us = static_cast<int>(t_enc / r.frames);
            r.decode_us = static_cast<int>(t_dec / r.frames);
        }
        r.energy_permille = e_in > 0 ? static_cast<int>(e_out * 1000 / e_in) : 0;
        // Lossy, but the tone must come back at about its level.
        r.ok = ok && r.frames == kFrames && r.energy_permille > 500 && r.energy_permille < 2000;
    }
    xSemaphoreGive(job.done);
    vTaskSuspend(nullptr); // deleted by RunOpusCheck
}

} // namespace

std::string OpusCheck::Summary() const {
    char buf[128];
    if (!ok) {
        snprintf(buf, sizeof(buf), "Opus: lỗi (%d/%d khung, năng lượng %d‰)", frames, kFrames, energy_permille);
    } else {
        snprintf(buf, sizeof(buf), "Opus: tốt · %.1f kbit/s · mã %d ms, giải %d ms/khung",
                 bytes * 8.0 / (frames * kFrameMs), (encode_us + 500) / 1000, (decode_us + 500) / 1000);
    }
    return buf;
}

OpusCheck RunOpusCheck() {
    Job job;
    job.done = xSemaphoreCreateBinary();
    TaskHandle_t task = nullptr;
    if (!job.done || xTaskCreateWithCaps(Work, "opus_check", 32 * 1024, &job, 5, &task,
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        if (job.done) vSemaphoreDelete(job.done);
        ESP_LOGE(TAG, "no task");
        return job.result;
    }
    xSemaphoreTake(job.done, portMAX_DELAY);
    vTaskDeleteWithCaps(task);
    vSemaphoreDelete(job.done);
    const OpusCheck& r = job.result;
    ESP_LOGI(TAG, "%s: %d frames, %d bytes, encode %d us, decode %d us per frame, energy %d permille",
             r.ok ? "ok" : "FAILED", r.frames, r.bytes, r.encode_us, r.decode_us, r.energy_permille);
    return r;
}
