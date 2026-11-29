#pragma once

// The assistant behind one interface, whichever vendor answers:
// - AiProvider::TextAsk: a question (with the conversation so far), the
//   answer streamed piece by piece. Gemini, ChatGPT and Claude are called
//   straight from the device with the owner's key; xiaozhi answers through
//   a short session (its answers come with their own voice).
// - Speak: one sentence read aloud into a PcmRing (Gemini or ChatGPT text to
//   speech; Claude borrows one of them, see AiConfig::ClaudeVoice).
// - AiTextJob: TextAsk on a task of its own, for a screen to show the text
//   as it comes and read it aloud sentence by sentence.
// Voice conversations are in ai_voice.h.

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "ai_audio.h"
#include "ai_proto.h"

class AiProvider {
public:
    using TextFn = std::function<void(const std::string& delta)>;
    virtual ~AiProvider() = default;
    virtual AiVendor Vendor() const = 0;
    /**
     * Ask; the answer goes to `on_text` as it streams. Blocking; returns ""
     * when answered, else why not (Vietnamese). `cancel` stops it (returns "").
     * `audio` (may be nullptr): the provider's own spoken answer (xiaozhi).
     */
    virtual std::string TextAsk(const std::string& system, const std::vector<AiMessage>& messages, const TextFn& on_text,
                                const std::atomic<bool>* cancel, PcmRing* audio) = 0;
    /** Its answers come spoken already (xiaozhi): no separate text to speech. */
    virtual bool SpeaksItself() const { return false; }
};

/** The provider for `v`; nullptr when it cannot work yet (`why` says what is missing). */
std::unique_ptr<AiProvider> AiMakeProvider(AiVendor v, std::string* why);

/**
 * Ask the vendor which models the key may use and keep the lists (text and
 * live) in AiConfig. Wi-Fi must be on; blocking (a few seconds). "" when
 * done, else why not (for the screen). Call on a task with an internal stack
 * (it writes NVS).
 */
std::string AiRefreshModels(AiVendor v);

/** Who reads `v`'s text answers aloud: itself, Claude's lender, or kCount for nobody. */
AiVendor AiSpeakerFor(AiVendor v);
/** `text` read aloud by `voice` (Gemini or ChatGPT) into `out` at 16 kHz; blocks until queued. */
bool AiSpeak(AiVendor voice, const std::string& text, PcmRing* out, const std::atomic<bool>* cancel, std::string* error);
/** Words heard in 16 kHz `pcm` by `voice` (Gemini or ChatGPT); "" with `error` set on failure. */
std::string AiTranscribe(AiVendor voice, const int16_t* pcm, size_t n, const std::atomic<bool>* cancel,
                         std::string* error);

/** Run `fn` on a new task (stack in PSRAM, deleted when `fn` returns); false if it could not start. */
bool AiRunTask(const char* name, int stack_bytes, std::function<void()> fn);

/** TextAsk on a task of its own; the screen polls Snapshot(). */
class AiTextJob {
public:
    struct Snapshot {
        std::string text;   // the answer so far (plain text)
        std::string error;  // why it failed
        bool done = false;  // finished (answered, failed or cancelled)
        bool speaking = false;
        int version = 0;    // counted up on every change
    };
    /**
     * Start asking `vendor`. With `speak` the answer is also read aloud
     * (when someone can: AiSpeakerFor). False if it could not start (`why`).
     */
    static std::shared_ptr<AiTextJob> Start(AiVendor vendor, const std::string& system,
                                            const std::vector<AiMessage>& messages, bool speak, std::string* why);
    Snapshot Get() const;
    /** Stop asking and speaking (returns at once; the task ends soon after). */
    void Cancel();
    ~AiTextJob();

private:
    AiTextJob() : ring_(16000 * 90) {} // 90 s of speech queued at most
    void Run(std::unique_ptr<AiProvider> provider, std::string system, std::vector<AiMessage> messages, AiVendor voice);
    mutable std::mutex mu_;
    Snapshot snap_;
    std::atomic<bool> cancel_{false};
    PcmRing ring_;
    AiSpeaker speaker_;
};
