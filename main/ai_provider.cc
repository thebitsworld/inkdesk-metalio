#include "ai_provider.h"

#include <algorithm>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>
#include <opus_decoder.h>

#include "ai_config.h"
#include "ai_net.h"
#include "ai_xiaozhi.h"

#define TAG "AiProvider"

namespace {

// A typed question goes to xiaozhi as if it had been heard: one line, short
// (its server is built for spoken sentences).
constexpr size_t kXiaozhiMaxText = 1500;

// Push all of `pcm` into `ring`, waiting for room (the speaker drains it).
bool PushAll(PcmRing* ring, const int16_t* pcm, size_t n, const std::atomic<bool>* cancel) {
    size_t done = 0;
    while (done < n) {
        if (cancel && cancel->load()) return false;
        const size_t k = ring->Push(pcm + done, n - done);
        done += k;
        if (k == 0) vTaskDelay(pdMS_TO_TICKS(30));
    }
    return true;
}

// Gemini, ChatGPT, Claude: straight from the device with the owner's key.
class DirectProvider : public AiProvider {
public:
    DirectProvider(AiVendor v, std::string key, std::string model, AiEffort effort)
        : v_(v), key_(std::move(key)), model_(std::move(model)), effort_(effort) {}
    AiVendor Vendor() const override { return v_; }

    std::string TextAsk(const std::string& system, const std::vector<AiMessage>& messages, const TextFn& on_text,
                        const std::atomic<bool>* cancel, PcmRing* audio) override {
        (void)audio;
        const AiRequest req = AiBuildTextRequest(v_, key_, model_, system, messages, effort_);
        SseParser sse;
        std::string stream_error;
        const SseParser::Fn on_event = [&](const std::string& ev, const std::string& data) {
            const AiDelta d = AiParseStreamEvent(v_, ev, data);
            if (!d.text.empty()) on_text(d.text);
            if (!d.error.empty()) stream_error = d.error;
            return d.error.empty();
        };
        bool streamed = false;
        AiHttpResult r;
        // Busy (503, 500, 429 "high demand", seen on Gemini): tried again twice, a few seconds apart.
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (attempt > 0) {
                ESP_LOGW(TAG, "%s busy (%d), again in %d s", AiVendorId(v_), r.status, 2 * attempt);
                for (int i = 0; i < 20 * attempt; ++i) {
                    if (cancel && cancel->load()) return {};
                    vTaskDelay(pdMS_TO_TICKS(100));
                }
            }
            r = AiHttp(req, [&](const char* data, size_t len) {
                streamed = true;
                return sse.Feed(data, len, on_event);
            }, cancel);
            // A 429 over the quota ("exceeded your current quota") stays so: not tried again.
            const bool quota = r.status == 429 && r.body.find("quota") != std::string::npos;
            const bool busy = !quota && (r.status == 503 || r.status == 500 || r.status == 429);
            if (!busy || streamed) break;
        }
        if (r.status == -1) return {};
        if (r.status >= 200 && r.status < 300) sse.Finish(on_event);
        if (r.status <= 0) return r.error;
        if (r.status < 200 || r.status >= 300) return AiErrorText(v_, r.status, r.body);
        return stream_error;
    }

private:
    AiVendor v_;
    std::string key_, model_;
    AiEffort effort_;
};

// xiaozhi: a short session; the question goes in as if it had been heard.
class XiaozhiProvider : public AiProvider {
public:
    AiVendor Vendor() const override { return AiVendor::kXiaozhi; }
    bool SpeaksItself() const override { return true; }

    std::string TextAsk(const std::string& system, const std::vector<AiMessage>& messages, const TextFn& on_text,
                        const std::atomic<bool>* cancel, PcmRing* audio) override {
        (void)system; // chosen on xiaozhi.me, not sent from here
        // The public server turns typed questions down ("Detect is only for wake
        // words, do not send long texts", seen on the device); a server of one's
        // own (xiaozhi-esp32-server) answers them, so only that one is tried.
        if (AiConfig::Get().XiaozhiServer().empty()) {
            return "Xiaozhi công cộng chỉ trả lời bằng giọng nói (Thêm › Trợ lý AI). Để Hỏi AI trong sách, thêm "
                   "key Gemini, ChatGPT hoặc Claude trong Cài đặt › Trợ lý AI.";
        }
        const xiaozhi::Status st = xiaozhi::CheckConfig();
        if (st.check == xiaozhi::Check::kNeedsCode) {
            return "Xiaozhi chưa kích hoạt: mở Thêm › Trợ lý AI để lấy mã, nhập ở xiaozhi.me.";
        }
        if (st.check != xiaozhi::Check::kReady) return st.error;
        if (cancel && cancel->load()) return {};
        xiaozhi::Link link;
        std::string error;
        if (!xiaozhi::Open(st.config, &link, &error)) return error;
        // Let the server's MCP handshake (initialize, tools/list) settle first, as in
        // a voice session, where the first turn comes after it.
        AiWebSocket::Msg m;
        for (int64_t until = esp_timer_get_time() + 2500 * 1000; esp_timer_get_time() < until;) {
            if (cancel && cancel->load()) return {};
            if (!link.ws.Pop(&m, 200)) {
                if (link.ws.Closed()) return "Xiaozhi đóng kết nối: " + link.ws.CloseReason();
                continue;
            }
            XzMessage x;
            if (m.binary || !XzParse(m.data, &x)) continue;
            ESP_LOGI(TAG, "xiaozhi before the question: %s %s", x.type.c_str(), x.state.c_str());
            if (x.type != "mcp") continue;
            const aijson::Node* payload = aijson::At(&x.root, "payload");
            std::string reply;
            McpCall call;
            if (payload != nullptr && McpHandle(*payload, "inkdesk-metalio", "1", &reply, &call) == McpAction::kReply) {
                link.ws.SendText(XzMcp(link.session_id, reply));
            }
            until = esp_timer_get_time() + 800 * 1000; // a little longer after each one
        }
        std::string question;
        for (const char c : messages.empty() ? std::string() : messages.back().text) {
            if (c == '\n' || c == '\r' || c == '\t') {
                if (!question.empty() && question.back() != ' ') question += ' ';
            } else if (c != '"') {
                question += c;
            }
        }
        if (question.size() > kXiaozhiMaxText) {
            size_t n = kXiaozhiMaxText;
            while (n > 0 && (static_cast<unsigned char>(question[n]) & 0xC0) == 0x80) --n;
            question.resize(n);
        }
        const bool sent = link.ws.SendText(XzDetect(link.session_id, question));
        ESP_LOGI(TAG, "xiaozhi text question: %u bytes %s", static_cast<unsigned>(question.size()), sent ? "sent" : "NOT sent");
        std::unique_ptr<OpusDecoderWrapper> decoder;
        if (audio) decoder = std::make_unique<OpusDecoderWrapper>(link.server_rate, 1, link.server_frame_ms);
        Resampler down(link.server_rate, 16000);
        bool answered = false, done = false;
        int64_t last = esp_timer_get_time();
        std::vector<int16_t> pcm, pcm16;
        while (!done) {
            if (cancel && cancel->load()) break;
            if (!link.ws.Pop(&m, 300)) {
                if (link.ws.Closed()) {
                    if (!answered) error = "Xiaozhi đóng kết nối: " + link.ws.CloseReason();
                    break;
                }
                if ((esp_timer_get_time() - last) / 1000 > 25000) {
                    error = answered ? std::string()
                                     : "Xiaozhi không trả lời câu hỏi bằng chữ. Thêm key Gemini, ChatGPT hoặc Claude "
                                       "trong Cài đặt › Trợ lý AI: Hỏi AI trong sách sẽ dùng key đó.";
                    break;
                }
                continue;
            }
            last = esp_timer_get_time();
            if (m.binary) {
                if (!decoder) continue;
                pcm.clear();
                std::vector<uint8_t> packet(m.data.begin(), m.data.end());
                if (!decoder->Decode(std::move(packet), pcm)) continue;
                pcm16.clear();
                down.Process(pcm.data(), pcm.size(), &pcm16);
                PushAll(audio, pcm16.data(), pcm16.size(), cancel);
                continue;
            }
            XzMessage x;
            if (!XzParse(m.data, &x)) continue;
            if (x.type != "mcp") ESP_LOGI(TAG, "xiaozhi: %s %s", x.type.c_str(), x.state.c_str());
            if (x.type == "alert") { // the server turned the question down; its words say why
                const std::string status = aijson::Str(aijson::At(&x.root, "status"));
                const std::string message = aijson::Str(aijson::At(&x.root, "message"));
                ESP_LOGW(TAG, "xiaozhi alert: status \"%s\", message \"%s\"", status.c_str(), message.c_str());
                if (!answered) {
                    error = "Xiaozhi từ chối câu hỏi bằng chữ";
                    if (!message.empty() || !status.empty()) error += ": " + (message.empty() ? status : message);
                    break;
                }
                continue;
            }
            if (x.type == "tts") {
                if (x.state == "sentence_start" && !x.text.empty()) {
                    on_text(x.text + " ");
                    answered = true;
                } else if (x.state == "stop") {
                    done = true;
                }
            } else if (x.type == "mcp") {
                std::string reply;
                McpCall call;
                const aijson::Node* payload = aijson::At(&x.root, "payload");
                if (payload == nullptr) continue;
                switch (McpHandle(*payload, "inkdesk-metalio", "1", &reply, &call)) {
                case McpAction::kReply:
                    link.ws.SendText(XzMcp(link.session_id, reply));
                    break;
                case McpAction::kCall: // tools only in the voice screen, where the app can run them
                    link.ws.SendText(XzMcp(link.session_id, McpResult(call.id, "Không dùng được công cụ lúc này.", true)));
                    break;
                default:
                    break;
                }
            }
        }
        if (!error.empty()) ESP_LOGW(TAG, "xiaozhi text answer failed: %s", error.c_str());
        link.ws.Close();
        return error;
    }
};

} // namespace

std::string AiRefreshModels(AiVendor v) {
    AiConfig& cfg = AiConfig::Get();
    if (v == AiVendor::kXiaozhi) return "Xiaozhi chọn mô hình trên xiaozhi.me";
    if (!cfg.HasKey(v)) return std::string("Chưa có key ") + AiVendorName(v);
    const AiHttpResult r = AiHttp(AiBuildModelsRequest(v, cfg.Key(v)), nullptr, nullptr, 15000, 512 * 1024);
    if (r.status <= 0) return r.error.empty() ? "Không kết nối được" : r.error;
    if (r.status < 200 || r.status >= 300) return AiErrorText(v, r.status, r.body);
    std::vector<std::string> text, live;
    if (!AiParseModels(v, r.body, &text, &live)) return "Danh sách mô hình không đọc được";
    ESP_LOGI(TAG, "%s models: %u text, %u live (%u bytes)", AiVendorId(v), static_cast<unsigned>(text.size()),
             static_cast<unsigned>(live.size()), static_cast<unsigned>(r.body.size()));
    if (text.empty() && live.empty()) return "Key này không dùng được mô hình nào";
    cfg.SetModelList(v, false, text);
    cfg.SetModelList(v, true, live);
    return {};
}

std::unique_ptr<AiProvider> AiMakeProvider(AiVendor v, std::string* why) {
    if (v == AiVendor::kXiaozhi) return std::make_unique<XiaozhiProvider>();
    AiConfig& cfg = AiConfig::Get();
    if (!cfg.HasKey(v)) {
        *why = std::string("Chưa có key ") + AiVendorName(v) + ". Vào Cài đặt › Trợ lý AI để nhập hoặc dán key.";
        return nullptr;
    }
    return std::make_unique<DirectProvider>(v, cfg.Key(v), cfg.Model(v), cfg.Effort(v));
}

AiVendor AiSpeakerFor(AiVendor v) {
    AiConfig& cfg = AiConfig::Get();
    switch (v) {
    case AiVendor::kXiaozhi: return AiVendor::kXiaozhi;
    case AiVendor::kGemini:
    case AiVendor::kChatGpt: return cfg.HasKey(v) ? v : AiVendor::kCount;
    case AiVendor::kClaude: {
        const AiVendor lender = cfg.ClaudeVoice();
        return lender == AiVendor::kXiaozhi ? AiVendor::kCount : lender;
    }
    default: return AiVendor::kCount;
    }
}

bool AiSpeak(AiVendor voice, const std::string& text, PcmRing* out, const std::atomic<bool>* cancel, std::string* error) {
    const std::string key = AiConfig::Get().Key(voice);
    if (key.empty()) {
        *error = "Không có key cho giọng đọc";
        return false;
    }
    const AiHttpResult r = AiHttp(AiBuildTtsRequest(voice, key, text), nullptr, cancel, 20000, 4 * 1024 * 1024);
    if (r.status == -1) return false;
    if (r.status < 200 || r.status >= 300) {
        *error = r.status <= 0 ? r.error : AiErrorText(voice, r.status, r.body);
        return false;
    }
    std::vector<int16_t> pcm24, pcm16;
    if (!AiParseTts(voice, r.body, &pcm24, error)) return false;
    Resampler down(kAiTtsRate, 16000);
    down.Process(pcm24.data(), pcm24.size(), &pcm16);
    return PushAll(out, pcm16.data(), pcm16.size(), cancel);
}

std::string AiTranscribe(AiVendor voice, const int16_t* pcm, size_t n, const std::atomic<bool>* cancel,
                         std::string* error) {
    const std::string key = AiConfig::Get().Key(voice);
    if (key.empty()) {
        *error = "Không có key để nhận dạng lời";
        return {};
    }
    const AiHttpResult r = AiHttp(AiBuildSttRequest(voice, key, AiWav(pcm, n, 16000)), nullptr, cancel, 20000, 64 * 1024);
    if (r.status == -1) return {};
    if (r.status < 200 || r.status >= 300) {
        *error = r.status <= 0 ? r.error : AiErrorText(voice, r.status, r.body);
        return {};
    }
    return AiParseStt(voice, r.body, error);
}

namespace {

struct TaskArg {
    std::function<void()> fn;
};

void TaskMain(void* p) {
    std::unique_ptr<TaskArg> arg(static_cast<TaskArg*>(p));
    arg->fn();
    arg.reset(); // what fn captured is released here, on this task
    vTaskDeleteWithCaps(nullptr);
}

} // namespace

bool AiRunTask(const char* name, int stack_bytes, std::function<void()> fn) {
    auto* arg = new TaskArg{std::move(fn)};
    TaskHandle_t t = nullptr;
    if (xTaskCreateWithCaps(TaskMain, name, stack_bytes, arg, 5, &t, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
        delete arg;
        ESP_LOGE(TAG, "no task %s", name);
        return false;
    }
    return true;
}

// ---- AiTextJob ------------------------------------------------------------------------------

std::shared_ptr<AiTextJob> AiTextJob::Start(AiVendor vendor, const std::string& system,
                                            const std::vector<AiMessage>& messages, bool speak, std::string* why) {
    std::unique_ptr<AiProvider> provider = AiMakeProvider(vendor, why);
    if (!provider) return nullptr;
    std::shared_ptr<AiTextJob> job(new AiTextJob());
    const AiVendor voice = speak ? AiSpeakerFor(vendor) : AiVendor::kCount;
    if (voice != AiVendor::kCount && job->ring_.Ok()) job->speaker_.Start(&job->ring_);
    std::shared_ptr<AiTextJob> self = job;
    // The task holds the provider and a reference to the job until it ends.
    auto* raw = provider.release();
    if (!AiRunTask("ai_text", 32 * 1024, [self, raw, system, messages, voice]() mutable {
            self->Run(std::unique_ptr<AiProvider>(raw), std::move(system), std::move(messages), voice);
        })) {
        delete raw;
        *why = "Không đủ bộ nhớ để hỏi";
        return nullptr;
    }
    return job;
}

void AiTextJob::Run(std::unique_ptr<AiProvider> provider, std::string system, std::vector<AiMessage> messages,
                    AiVendor voice) {
    const int64_t t0 = esp_timer_get_time();
    const bool own_voice = voice != AiVendor::kCount && provider->SpeaksItself();
    const bool tts = voice != AiVendor::kCount && !provider->SpeaksItself();
    SentenceSplitter splitter;
    std::vector<std::string> sentences;
    std::string speak_error;
    auto speak_ready = [&]() {
        // Each finished sentence read as soon as it is there (the text keeps streaming meanwhile:
        // the server buffers while a sentence is fetched).
        std::string s;
        while (splitter.Pop(&s) && !cancel_.load()) {
            if (speak_error.empty() && !AiSpeak(voice, AiPlainText(s), &ring_, &cancel_, &speak_error)) {
                ESP_LOGW(TAG, "read aloud stopped: %s", speak_error.c_str());
            }
        }
    };
    std::string raw;
    const std::string error = provider->TextAsk(
        system, messages,
        [&](const std::string& delta) {
            raw += delta;
            {
                std::lock_guard<std::mutex> lock(mu_);
                snap_.text = AiPlainText(raw);
                ++snap_.version;
            }
            if (tts) {
                splitter.Push(delta);
                speak_ready();
            }
        },
        &cancel_, own_voice ? &ring_ : nullptr);
    if (tts && !cancel_.load()) {
        const std::string rest = splitter.Flush();
        if (!rest.empty() && speak_error.empty()) AiSpeak(voice, AiPlainText(rest), &ring_, &cancel_, &speak_error);
    }
    speaker_.Finish();
    {
        std::lock_guard<std::mutex> lock(mu_);
        snap_.error = cancel_.load() ? std::string() : error;
        if (snap_.error.empty() && snap_.text.empty() && !cancel_.load()) snap_.error = "Không có câu trả lời.";
        snap_.done = true;
        ++snap_.version;
    }
    ESP_LOGI(TAG, "%s answered in %d ms: %u bytes%s%s", AiVendorId(provider->Vendor()),
             static_cast<int>((esp_timer_get_time() - t0) / 1000), static_cast<unsigned>(raw.size()),
             error.empty() ? "" : "; error: ", error.c_str()); // the reason only: never a key
}

AiTextJob::Snapshot AiTextJob::Get() const {
    std::lock_guard<std::mutex> lock(mu_);
    Snapshot s = snap_;
    s.speaking = !speaker_.Idle() && (speaker_.Playing() || ring_.Size() > 0);
    return s;
}

void AiTextJob::Cancel() {
    cancel_ = true;
    ring_.Clear();
}

AiTextJob::~AiTextJob() { speaker_.Stop(); }
