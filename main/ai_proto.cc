#include "ai_proto.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <cstdio>
#include <cstring>

using aijson::At;
using aijson::Int;
using aijson::Node;
using aijson::Quote;
using aijson::Str;

namespace {

constexpr const char* kAnthropicVersion = "2026-10-21";
constexpr const char* kGeminiBase = "https://generativelanguage.googleapis.com/v1beta/models/";
// 2.5 Flash is closed to new keys ("no longer available to new users", seen on
// the device, 2026-11): the 3.x Flash answers instead.
constexpr const char* kGeminiSttModel = "gemini-flash-lite-latest";
constexpr const char* kGeminiTtsModel = "gemini-2.5-flash-preview-tts";
constexpr const char* kGeminiTtsVoice = "Kore";
constexpr const char* kOpenAiSttModel = "gpt-4o-mini-transcribe";
constexpr const char* kOpenAiTtsModel = "gpt-4o-mini-tts";
constexpr const char* kOpenAiVoice = "marin";
constexpr const char* kMcpPrefix = "self.reader.";
constexpr size_t kMaxTaskText = 12000; // bytes of book text sent with a task

bool StartsWith(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }

// Cut `s` to at most `max` bytes at a character boundary.
std::string CutUtf8(const std::string& s, size_t max) {
    if (s.size() <= max) return s;
    size_t n = max;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;
    return s.substr(0, n);
}

std::string ErrorMessageOf(const std::string& body) {
    Node root;
    if (!aijson::Parse(body, &root)) return {};
    const Node* err = At(&root, "error");
    if (err == nullptr) return {};
    if (err->type == Node::Type::kString) return err->text;
    return Str(At(err, "message"));
}

std::string Pcm16Le(const int16_t* pcm, size_t n) {
    std::string out(n * 2, '\0');
    for (size_t i = 0; i < n; ++i) {
        const uint16_t v = static_cast<uint16_t>(pcm[i]);
        out[2 * i] = static_cast<char>(v & 0xFF);
        out[2 * i + 1] = static_cast<char>(v >> 8);
    }
    return out;
}

void PcmFromLe(const std::vector<uint8_t>& bytes, std::vector<int16_t>* out) {
    const size_t n = bytes.size() / 2;
    const size_t at = out->size();
    out->resize(at + n);
    for (size_t i = 0; i < n; ++i) {
        (*out)[at + i] = static_cast<int16_t>(bytes[2 * i] | (bytes[2 * i + 1] << 8));
    }
}

// Gemini's generationConfig for the effort: 3.x takes a level (Pro only low or
// high), 2.5 a token budget (Flash may skip thinking, Pro needs 128 at least).
std::string GeminiThinking(const std::string& model, AiEffort effort = AiEffort::kLow) {
    // "-latest" aliases point at the current (3.x or later) models, which take a level.
    if (model.find("gemini-3") != std::string::npos || model.find("-latest") != std::string::npos) {
        const bool flash = model.find("flash") != std::string::npos;
        const char* level = effort == AiEffort::kLow ? "low" : effort == AiEffort::kMedium && flash ? "medium" : "high";
        return std::string(",\"generationConfig\":{\"thinkingConfig\":{\"thinkingLevel\":\"") + level + "\"}}";
    }
    if (model.find("2.5") != std::string::npos) {
        const bool flash = model.find("flash") != std::string::npos;
        const int budget = effort == AiEffort::kLow ? (flash ? 0 : 128) : effort == AiEffort::kMedium ? 2048 : -1;
        return ",\"generationConfig\":{\"thinkingConfig\":{\"thinkingBudget\":" + std::to_string(budget) + "}}";
    }
    return {};
}

} // namespace

// ---- Vendors --------------------------------------------------------------------

const char* AiVendorName(AiVendor v) {
    switch (v) {
    case AiVendor::kXiaozhi: return "Xiaozhi";
    case AiVendor::kGemini: return "Gemini";
    case AiVendor::kChatGpt: return "ChatGPT";
    case AiVendor::kClaude: return "Claude";
    default: return "?";
    }
}

const char* AiVendorId(AiVendor v) {
    switch (v) {
    case AiVendor::kXiaozhi: return "xiaozhi";
    case AiVendor::kGemini: return "gemini";
    case AiVendor::kChatGpt: return "openai";
    case AiVendor::kClaude: return "claude";
    default: return "";
    }
}

bool AiVendorFromId(const std::string& id, AiVendor* out) {
    for (int i = 0; i < static_cast<int>(AiVendor::kCount); ++i) {
        if (id == AiVendorId(static_cast<AiVendor>(i))) {
            *out = static_cast<AiVendor>(i);
            return true;
        }
    }
    if (id == "chatgpt") {
        *out = AiVendor::kChatGpt;
        return true;
    }
    return false;
}

const char* AiDefaultModel(AiVendor v) {
    switch (v) {
    // The alias Google keeps current; answered in ~1.5 s on the device while
    // 3.8 Flash was overloaded (503, or no answer for 30 s), 29 Nov 2026.
    case AiVendor::kGemini: return "gemini-flash-lite-latest";
    case AiVendor::kChatGpt: return "gpt-5-mini";
    case AiVendor::kClaude: return "claude-haiku-5-5";
    default: return "";
    }
}

std::vector<std::string> AiModelChoices(AiVendor v) {
    switch (v) {
    // 2.5 is closed to new keys (Google points to 3.8 Flash and 3.5 Flash-Lite).
    case AiVendor::kGemini: return {"gemini-flash-lite-latest", "gemini-flash-latest", "gemini-3.8-flash"};
    case AiVendor::kChatGpt: return {"gpt-5-mini", "gpt-5-nano", "gpt-5", "gpt-4.1-mini"};
    case AiVendor::kClaude: return {"claude-haiku-5-5", "claude-sonnet-5-5", "claude-opus-5-5"};
    default: return {};
    }
}

const char* AiDefaultVoiceModel(AiVendor v) {
    switch (v) {
    case AiVendor::kGemini: return "gemini-2.5-flash-native-audio-preview-09-2025";
    case AiVendor::kChatGpt: return "gpt-realtime";
    default: return "";
    }
}

std::string AiKeyTail(const std::string& key) {
    if (key.empty()) return {};
    if (key.size() <= 8) return "…"; // too short to show any of it
    return "…" + key.substr(key.size() - 4);
}

std::string AiCleanKey(const std::string& key) {
    size_t b = 0, e = key.size();
    auto junk = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '"' || c == '\''; };
    while (b < e && junk(key[b])) ++b;
    while (e > b && junk(key[e - 1])) --e;
    std::string k = key.substr(b, e - b);
    for (const char c : k) {
        if (static_cast<unsigned char>(c) < 0x21 || static_cast<unsigned char>(c) > 0x7E) return {};
    }
    return k;
}

// ---- Reader tasks -----------------------------------------------------------------

const char* AiTaskName(AiTask t) {
    switch (t) {
    case AiTask::kExplain: return "Giải thích";
    case AiTask::kTranslate: return "Dịch";
    case AiTask::kSummarize: return "Tóm tắt";
    default: return "Hỏi";
    }
}

std::string AiSystemPrompt() {
    return "Bạn là trợ lý đọc sách trên máy đọc sách màn hình e-ink inkdesk. Trả lời bằng tiếng Việt (trừ khi "
           "được yêu cầu dịch sang ngôn ngữ khác), ngắn gọn và rõ ràng. Chỉ viết văn bản thuần: không dùng "
           "Markdown, không bảng, không biểu tượng cảm xúc. Nếu không chắc, hãy nói là không chắc.";
}

std::string AiTaskPrompt(AiTask t, const std::string& text, const std::string& title) {
    const std::string book = title.empty() ? std::string() : " trong sách \"" + title + "\"";
    const std::string quoted = "\n\n\"\"\"\n" + CutUtf8(text, kMaxTaskText) + "\n\"\"\"";
    switch (t) {
    case AiTask::kExplain:
        return "Giải thích đoạn sau" + book +
               ": ý nghĩa, các từ hoặc khái niệm khó, bối cảnh nếu cần. Khoảng 80 đến 160 từ." + quoted;
    case AiTask::kTranslate:
        return "Dịch đoạn sau sang tiếng Việt; nếu nó đã là tiếng Việt thì dịch sang tiếng Anh. Chỉ đưa bản dịch, "
               "giữ ý và giọng văn." + quoted;
    case AiTask::kSummarize:
        return "Tóm tắt ý chính của đoạn sau" + book + " trong 3 đến 6 câu." + quoted;
    default:
        return text;
    }
}

std::string AiPlainText(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    bool line_start = true;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (line_start) {
            size_t j = i;
            while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) ++j;
            if (j < s.size() && s[j] == '#') { // a heading: its marks dropped
                while (j < s.size() && s[j] == '#') ++j;
                while (j < s.size() && s[j] == ' ') ++j;
                i = j - 1;
                line_start = false;
                continue;
            }
            if (j + 1 < s.size() && (s[j] == '*' || s[j] == '-' || s[j] == '+') && s[j + 1] == ' ') {
                out.append(j - i, ' ');
                out += "• ";
                i = j + 1;
                line_start = false;
                continue;
            }
        }
        if (c == '*' && i + 1 < s.size() && s[i + 1] == '*') { // bold
            ++i;
            continue;
        }
        if (c == '`') continue;
        if (c == '_' && i + 1 < s.size() && s[i + 1] == '_') {
            ++i;
            continue;
        }
        out += c;
        line_start = c == '\n';
    }
    return out;
}

// ---- Text requests ------------------------------------------------------------------

AiRequest AiBuildModelsRequest(AiVendor v, const std::string& key) {
    AiRequest r;
    r.method = "GET";
    switch (v) {
    case AiVendor::kGemini:
        r.url = "https://generativelanguage.googleapis.com/v1beta/models?pageSize=1000";
        r.headers = {{"x-goog-api-key", key}};
        break;
    case AiVendor::kChatGpt:
        r.url = "https://api.openai.com/v1/models";
        r.headers = {{"Authorization", "Bearer " + key}};
        break;
    case AiVendor::kClaude:
        r.url = "https://api.anthropic.com/v1/models?limit=100";
        r.headers = {{"x-api-key", key}, {"anthropic-version", kAnthropicVersion}};
        break;
    default:
        break;
    }
    return r;
}

namespace {

bool HasAny(const std::string& s, std::initializer_list<const char*> parts) {
    for (const char* p : parts) {
        if (s.find(p) != std::string::npos) return true;
    }
    return false;
}

// A dated snapshot ("gpt-5-2025-08-07", "claude-x-20251001"): the alias is enough.
bool Dated(const std::string& id) {
    for (size_t i = 0; i + 8 <= id.size(); ++i) {
        if (id[i] != '-' && id[i] != '@') continue;
        size_t d = 0;
        while (i + 1 + d < id.size() && isdigit(static_cast<unsigned char>(id[i + 1 + d]))) ++d;
        if (d >= 8 || (d == 4 && i + 5 < id.size() && id[i + 5] == '-' && id.compare(i + 1, 2, "20") == 0)) return true;
    }
    return false;
}

void Finish(std::vector<std::string>* list, size_t max) {
    std::sort(list->begin(), list->end(), std::greater<std::string>());
    list->erase(std::unique(list->begin(), list->end()), list->end());
    if (list->size() > max) list->resize(max);
}

} // namespace

bool AiParseModels(AiVendor v, const std::string& body, std::vector<std::string>* text, std::vector<std::string>* live,
                   size_t max) {
    text->clear();
    live->clear();
    Node root;
    if (!aijson::Parse(body, &root) || root.type != Node::Type::kObject) return false;
    const Node* list = At(&root, v == AiVendor::kGemini ? "models" : "data");
    if (list == nullptr || list->type != Node::Type::kArray) return false;
    for (const Node& m : list->items) {
        if (v == AiVendor::kGemini) {
            std::string id = Str(At(&m, "name"));
            if (StartsWith(id, "models/")) id = id.substr(7);
            if (!StartsWith(id, "gemini")) continue;
            bool gen = false, bidi = false;
            if (const Node* ms = At(&m, "supportedGenerationMethods")) {
                for (const Node& x : ms->items) {
                    gen = gen || x.text == "generateContent";
                    bidi = bidi || x.text == "bidiGenerateContent";
                }
            }
            if (bidi) live->push_back(id);
            else if (gen && !HasAny(id, {"tts", "image", "embedding", "audio", "robotics", "computer-use", "live"}))
                text->push_back(id);
        } else {
            const std::string id = Str(At(&m, "id"));
            if (id.empty() || Dated(id)) continue;
            if (v == AiVendor::kClaude) {
                if (StartsWith(id, "claude-")) text->push_back(id);
                continue;
            }
            const bool chat = StartsWith(id, "gpt-") || StartsWith(id, "o3") || StartsWith(id, "o4");
            if (!chat) continue;
            if (id.find("realtime") != std::string::npos) {
                live->push_back(id);
            } else if (!HasAny(id, {"audio", "tts", "transcribe", "image", "search", "instruct", "embedding", "codex", "oss"})) {
                text->push_back(id);
            }
        }
    }
    Finish(text, max);
    Finish(live, max);
    return true;
}

std::vector<std::string> AiVoiceModelChoices(AiVendor v) {
    switch (v) {
    case AiVendor::kGemini: return {AiDefaultVoiceModel(v)};
    case AiVendor::kChatGpt: return {AiDefaultVoiceModel(v), "gpt-realtime-mini"};
    default: return {};
    }
}

const char* AiEffortName(AiEffort e) {
    switch (e) {
    case AiEffort::kLow: return "Thấp";
    case AiEffort::kMedium: return "Vừa";
    case AiEffort::kHigh: return "Cao";
    default: return "";
    }
}

bool AiTakesEffort(AiVendor v, const std::string& model) {
    const std::string m = model.empty() ? AiDefaultModel(v) : model;
    switch (v) {
    case AiVendor::kGemini:
        return m.find("gemini-3") != std::string::npos || m.find("-latest") != std::string::npos ||
               m.find("2.5") != std::string::npos;
    case AiVendor::kChatGpt: return StartsWith(m, "gpt-5") || StartsWith(m, "o3") || StartsWith(m, "o4");
    case AiVendor::kClaude: return true;
    default: return false;
    }
}

AiRequest AiBuildTextRequest(AiVendor v, const std::string& key, const std::string& model,
                             const std::string& system, const std::vector<AiMessage>& messages, AiEffort effort) {
    AiRequest r;
    const std::string m = model.empty() ? AiDefaultModel(v) : model;
    std::string body;
    switch (v) {
    case AiVendor::kGemini: {
        // The key in a header, not "?key=" (it would be in the URL).
        r.url = std::string(kGeminiBase) + m + ":streamGenerateContent?alt=sse";
        r.headers = {{"x-goog-api-key", key}};
        body = "{\"systemInstruction\":{\"parts\":[{\"text\":" + Quote(system) + "}]},\"contents\":[";
        for (size_t i = 0; i < messages.size(); ++i) {
            if (i) body += ',';
            body += std::string("{\"role\":\"") + (messages[i].user ? "user" : "model") +
                    "\",\"parts\":[{\"text\":" + Quote(messages[i].text) + "}]}";
        }
        body += "]";
        body += GeminiThinking(m, effort);
        body += "}";
        break;
    }
    case AiVendor::kChatGpt: {
        r.url = "https://api.openai.com/v1/chat/completions";
        r.headers = {{"Authorization", "Bearer " + key}};
        body = "{\"model\":" + Quote(m) + ",\"stream\":true,\"messages\":[{\"role\":\"system\",\"content\":" +
               Quote(system) + "}";
        for (const AiMessage& msg : messages) {
            body += std::string(",{\"role\":\"") + (msg.user ? "user" : "assistant") + "\",\"content\":" +
                    Quote(msg.text) + "}";
        }
        body += "]";
        // Reasoning models only (others reject the field); low is "minimal", the quickest.
        if (AiTakesEffort(v, m)) {
            const bool gpt5 = StartsWith(m, "gpt-5");
            const char* e = effort == AiEffort::kLow ? (gpt5 ? "minimal" : "low") : effort == AiEffort::kMedium ? "medium" : "high";
            body += std::string(",\"reasoning_effort\":\"") + e + "\"";
        }
        body += "}";
        break;
    }
    case AiVendor::kClaude: {
        r.url = "https://api.anthropic.com/v1/messages";
        r.headers = {{"x-api-key", key}, {"anthropic-version", kAnthropicVersion}};
        body = "{\"model\":" + Quote(m) + ",\"max_tokens\":16000,\"stream\":true,\"system\":" + Quote(system) +
               ",\"messages\":[";
        for (size_t i = 0; i < messages.size(); ++i) {
            if (i) body += ',';
            body += std::string("{\"role\":\"") + (messages[i].user ? "user" : "assistant") + "\",\"content\":" +
                    Quote(messages[i].text) + "}";
        }
        body += "]";
        // Low by default: short answers on a reader (thinking stays adaptive, never disabled).
        body += std::string(",\"output_config\":{\"effort\":\"") +
                (effort == AiEffort::kLow ? "low" : effort == AiEffort::kMedium ? "medium" : "high") + "\"}";
        // Opus 5.5 and Sonnet 5.5 may decline on a safety classifier: let the
        // server retry on its fallback model instead of stopping.
        if (StartsWith(m, "claude-opus-5-5") || StartsWith(m, "claude-sonnet-5-5")) {
            r.headers.push_back({"anthropic-beta", "server-side-fallback-2026-07-01"});
            body += ",\"fallbacks\":\"default\"";
        }
        body += "}";
        break;
    }
    default:
        break;
    }
    r.headers.push_back({"Accept", "text/event-stream"});
    r.body = std::move(body);
    return r;
}

bool SseParser::Line(const std::string& line, const Fn& fn) {
    if (line.empty()) { // end of an event
        if (!has_data_) {
            event_.clear();
            return true;
        }
        const bool go = fn(event_, data_);
        event_.clear();
        data_.clear();
        has_data_ = false;
        return go;
    }
    if (line[0] == ':') return true; // a comment (keep-alive)
    const size_t colon = line.find(':');
    const std::string field = line.substr(0, colon);
    std::string value = colon == std::string::npos ? std::string() : line.substr(colon + 1);
    if (!value.empty() && value[0] == ' ') value.erase(0, 1);
    if (field == "event") {
        event_ = value;
    } else if (field == "data") {
        if (has_data_) data_ += '\n';
        data_ += value;
        has_data_ = true;
    }
    return true;
}

bool SseParser::Feed(const char* data, size_t len, const Fn& fn) {
    for (size_t i = 0; i < len; ++i) {
        const char c = data[i];
        if (c == '\n') {
            if (!line_.empty() && line_.back() == '\r') line_.pop_back();
            const std::string line = std::move(line_);
            line_.clear();
            if (!Line(line, fn)) return false;
        } else {
            line_ += c;
            if (line_.size() > 256 * 1024) line_.clear(); // a runaway line: dropped
        }
    }
    return true;
}

bool SseParser::Finish(const Fn& fn) {
    if (!line_.empty()) {
        const std::string line = std::move(line_);
        line_.clear();
        if (!Line(line, fn)) return false;
    }
    return Line(std::string(), fn);
}

AiDelta AiParseStreamEvent(AiVendor v, const std::string& event, const std::string& data) {
    AiDelta d;
    if (v == AiVendor::kChatGpt && data == "[DONE]") {
        d.done = true;
        return d;
    }
    Node root;
    if (!aijson::Parse(data, &root)) return d; // not JSON: skipped
    if (const Node* err = At(&root, "error")) {
        d.error = err->type == Node::Type::kString ? err->text : Str(At(err, "message"));
        if (d.error.empty()) d.error = "Máy chủ báo lỗi";
        return d;
    }
    switch (v) {
    case AiVendor::kGemini: {
        const Node* cand = At(At(&root, "candidates"), 0);
        const Node* parts = At(At(cand, "content"), "parts");
        for (size_t i = 0; parts != nullptr && i < parts->items.size(); ++i) {
            const Node* p = &parts->items[i];
            if (aijson::IsTrue(At(p, "thought"))) continue;
            d.text += Str(At(p, "text"));
        }
        const std::string finish = Str(At(cand, "finishReason"));
        if (!finish.empty()) {
            d.done = true;
            if (finish == "SAFETY" || finish == "PROHIBITED_CONTENT" || finish == "BLOCKLIST") {
                d.error = "Gemini từ chối trả lời đoạn này.";
            }
        }
        if (const Node* fb = At(&root, "promptFeedback"); fb != nullptr && !Str(At(fb, "blockReason")).empty()) {
            d.error = "Gemini từ chối câu hỏi này.";
            d.done = true;
        }
        break;
    }
    case AiVendor::kChatGpt: {
        const Node* choice = At(At(&root, "choices"), 0);
        d.text = Str(At(At(choice, "delta"), "content"));
        const std::string finish = Str(At(choice, "finish_reason"));
        if (finish == "content_filter") d.error = "ChatGPT từ chối trả lời đoạn này.";
        break;
    }
    case AiVendor::kClaude: {
        const std::string type = Str(At(&root, "type"));
        if (type == "content_block_delta") {
            const Node* delta = At(&root, "delta");
            if (Str(At(delta, "type")) == "text_delta") d.text = Str(At(delta, "text"));
        } else if (type == "message_delta") {
            if (Str(At(At(&root, "delta"), "stop_reason")) == "refusal") d.error = "Claude từ chối trả lời đoạn này.";
        } else if (type == "message_stop") {
            d.done = true;
        }
        (void)event;
        break;
    }
    default:
        break;
    }
    return d;
}

std::string AiErrorText(AiVendor v, int status, const std::string& body) {
    const std::string name = AiVendorName(v);
    std::string server = ErrorMessageOf(body);
    if (server.size() > 160) server = CutUtf8(server, 160) + "…";
    char code[16];
    snprintf(code, sizeof(code), " (%d)", status);
    std::string what;
    if (status == 0) {
        what = "Không nối được tới " + name + ".";
    } else if (status == 400) {
        what = name + " không nhận yêu cầu (mô hình sai?)" + code;
    } else if (status == 401 || status == 403) {
        what = "Key " + name + " sai hoặc không có quyền" + code;
    } else if (status == 404) {
        what = "Không có mô hình này ở " + name + code;
    } else if (status == 429) {
        what = name + " báo hết hạn mức hoặc gửi quá nhanh" + code;
    } else if (status >= 500) {
        what = name + " đang lỗi hoặc quá tải" + code;
    } else {
        what = name + " trả lời lỗi" + code;
    }
    return server.empty() ? what : what + ": " + server;
}

// ---- Reading aloud ----------------------------------------------------------------------

void SentenceSplitter::Push(const std::string& text) { buf_ += text; }

bool SentenceSplitter::Pop(std::string* sentence) {
    // An end mark followed by a space or a line break; long text without one
    // is cut at a comma past 200 bytes so reading starts in time.
    for (size_t i = 0; i < buf_.size(); ++i) {
        const char c = buf_[i];
        bool end = false;
        size_t cut = i + 1;
        if (c == '\n') {
            end = true;
        } else if ((c == '.' || c == '!' || c == '?' || c == ';' || c == ':') && i + 1 < buf_.size() &&
                   (buf_[i + 1] == ' ' || buf_[i + 1] == '\n')) {
            end = true;
        } else if (static_cast<unsigned char>(c) == 0xE2 && i + 3 < buf_.size() && buf_.compare(i, 3, "…") == 0 &&
                   buf_[i + 3] == ' ') {
            end = true;
            cut = i + 3;
        } else if (c == ',' && i >= 200 && i + 1 < buf_.size() && buf_[i + 1] == ' ') {
            end = true;
        }
        if (!end) continue;
        std::string s = buf_.substr(0, cut);
        buf_.erase(0, cut);
        while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.pop_back();
        while (!s.empty() && (s.front() == ' ' || s.front() == '\n')) s.erase(0, 1);
        if (s.empty()) {
            i = static_cast<size_t>(-1); // only spaces: look again from the start
            continue;
        }
        *sentence = std::move(s);
        return true;
    }
    return false;
}

std::string SentenceSplitter::Flush() {
    std::string s = std::move(buf_);
    buf_.clear();
    while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.pop_back();
    while (!s.empty() && (s.front() == ' ' || s.front() == '\n')) s.erase(0, 1);
    return s;
}

void Resampler::Process(const int16_t* in, size_t n, std::vector<int16_t>* out) {
    if (n == 0) return;
    if (in_ == out_) {
        out->insert(out->end(), in, in + n);
        return;
    }
    if (!have_last_) {
        last_ = in[0];
        have_last_ = true;
        pos_ = 0;
        consumed_ = 0;
    }
    // Output sample k sits at input position k * in_ / out_ (in input samples
    // since the start); this block holds input samples consumed_ .. consumed_ + n - 1,
    // and last_ is the one before it.
    while (true) {
        const uint64_t num = pos_ * static_cast<uint64_t>(in_);
        const uint64_t idx = num / static_cast<uint64_t>(out_); // input sample at or before
        const uint64_t frac = num % static_cast<uint64_t>(out_);
        if (idx + 1 >= consumed_ + n) break; // needs the next block
        const int a = idx < consumed_ ? last_ : in[idx - consumed_]; // idx >= consumed_ - 1 always
        const int b = in[idx + 1 - consumed_];
        const int64_t v = a + (static_cast<int64_t>(b - a) * static_cast<int64_t>(frac)) / out_;
        out->push_back(static_cast<int16_t>(v));
        ++pos_;
    }
    consumed_ += n;
    last_ = in[n - 1];
}

std::string AiWav(const int16_t* pcm, size_t samples, int rate) {
    auto le = [](std::string* s, uint32_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) *s += static_cast<char>((v >> (8 * i)) & 0xFF);
    };
    const uint32_t data = static_cast<uint32_t>(samples * 2);
    std::string w;
    w.reserve(44 + data);
    w += "RIFF";
    le(&w, 36 + data, 4);
    w += "WAVEfmt ";
    le(&w, 16, 4);
    le(&w, 1, 2);
    le(&w, 1, 2);
    le(&w, static_cast<uint32_t>(rate), 4);
    le(&w, static_cast<uint32_t>(rate * 2), 4);
    le(&w, 2, 2);
    le(&w, 16, 2);
    w += "data";
    le(&w, data, 4);
    w += Pcm16Le(pcm, samples);
    return w;
}

// ---- Speech to text, text to speech -----------------------------------------------------

AiRequest AiBuildSttRequest(AiVendor v, const std::string& key, const std::string& wav) {
    AiRequest r;
    if (v == AiVendor::kGemini) {
        r.url = std::string(kGeminiBase) + kGeminiSttModel + ":generateContent";
        r.headers = {{"x-goog-api-key", key}};
        r.body = "{\"contents\":[{\"parts\":[{\"text\":" +
                 Quote("Chép lại chính xác lời nói trong đoạn âm thanh, đúng ngôn ngữ đang nói. Chỉ trả về lời nói, "
                       "không thêm gì; im lặng thì trả về chuỗi rỗng.") +
                 "},{\"inline_data\":{\"mime_type\":\"audio/wav\",\"data\":\"" +
                 aijson::Base64Encode(reinterpret_cast<const uint8_t*>(wav.data()), wav.size()) +
                 "\"}}]}]" + GeminiThinking(kGeminiSttModel) + "}";
    } else if (v == AiVendor::kChatGpt) {
        static const char kBoundary[] = "inkdesk-7f3a9c2e51";
        r.url = "https://api.openai.com/v1/audio/transcriptions";
        r.headers = {{"Authorization", "Bearer " + key}};
        r.content_type = std::string("multipart/form-data; boundary=") + kBoundary;
        std::string b;
        b += std::string("--") + kBoundary + "\r\nContent-Disposition: form-data; name=\"model\"\r\n\r\n" +
             kOpenAiSttModel + "\r\n";
        b += std::string("--") + kBoundary +
             "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"talk.wav\"\r\nContent-Type: audio/wav\r\n\r\n";
        b += wav;
        b += std::string("\r\n--") + kBoundary + "--\r\n";
        r.body = std::move(b);
    }
    return r;
}

std::string AiParseStt(AiVendor v, const std::string& body, std::string* error) {
    Node root;
    if (!aijson::Parse(body, &root)) {
        *error = "Câu trả lời nhận dạng lời không đọc được";
        return {};
    }
    if (v == AiVendor::kGemini) {
        std::string text;
        const Node* parts = At(At(At(At(&root, "candidates"), 0), "content"), "parts");
        for (size_t i = 0; parts != nullptr && i < parts->items.size(); ++i) {
            if (!aijson::IsTrue(At(&parts->items[i], "thought"))) text += Str(At(&parts->items[i], "text"));
        }
        while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
        return text;
    }
    return Str(At(&root, "text"));
}

AiRequest AiBuildTtsRequest(AiVendor v, const std::string& key, const std::string& text) {
    AiRequest r;
    if (v == AiVendor::kGemini) {
        r.url = std::string(kGeminiBase) + kGeminiTtsModel + ":generateContent";
        r.headers = {{"x-goog-api-key", key}};
        r.body = "{\"contents\":[{\"parts\":[{\"text\":" + Quote(text) +
                 "}]}],\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],\"speechConfig\":{\"voiceConfig\":{"
                 "\"prebuiltVoiceConfig\":{\"voiceName\":\"" +
                 std::string(kGeminiTtsVoice) + "\"}}}}}";
    } else if (v == AiVendor::kChatGpt) {
        r.url = "https://api.openai.com/v1/audio/speech";
        r.headers = {{"Authorization", "Bearer " + key}};
        r.body = std::string("{\"model\":\"") + kOpenAiTtsModel + "\",\"voice\":\"" + kOpenAiVoice +
                 "\",\"response_format\":\"pcm\",\"input\":" + Quote(text) +
                 ",\"instructions\":\"Đọc tự nhiên, rõ ràng, tốc độ vừa phải.\"}";
    }
    return r;
}

bool AiParseTts(AiVendor v, const std::string& body, std::vector<int16_t>* pcm24k, std::string* error) {
    if (v == AiVendor::kChatGpt) { // raw 24 kHz 16-bit little-endian
        std::vector<uint8_t> bytes(body.begin(), body.end());
        PcmFromLe(bytes, pcm24k);
        return !pcm24k->empty();
    }
    Node root;
    if (!aijson::Parse(body, &root)) {
        *error = "Giọng đọc trả về dữ liệu lạ";
        return false;
    }
    const Node* parts = At(At(At(At(&root, "candidates"), 0), "content"), "parts");
    std::vector<uint8_t> bytes;
    for (size_t i = 0; parts != nullptr && i < parts->items.size(); ++i) {
        const Node* inline_data = At(&parts->items[i], "inlineData");
        const std::string data = Str(At(inline_data, "data"));
        if (!data.empty() && !aijson::Base64Decode(data.data(), data.size(), &bytes)) {
            *error = "Giọng đọc hỏng";
            return false;
        }
    }
    PcmFromLe(bytes, pcm24k);
    if (pcm24k->empty()) *error = "Giọng đọc không có âm thanh";
    return !pcm24k->empty();
}

// ---- Device tools --------------------------------------------------------------------------

const std::vector<AiTool>& AiDeviceTools() {
    static const std::vector<AiTool> kTools = {
        {"get_current_page", "Đọc trang sách đang mở trên máy: tên sách, chương, vị trí và chữ trên trang.", {}},
        {"get_selection", "Đoạn chữ người dùng chọn gần đây nhất trong sách đang mở.", {}},
        {"add_note",
         "Thêm một ghi chú vào sách đang mở, gắn với đoạn đang chọn (hoặc đầu trang nếu không chọn gì).",
         {{"text", "string", "Nội dung ghi chú", true}}},
        {"lookup_word", "Tra một từ trong từ điển trên thẻ nhớ của máy.", {{"word", "string", "Từ cần tra", true}}},
        {"pomodoro",
         "Hẹn giờ Pomodoro của máy: bắt đầu hoặc tạm dừng (toggle), dừng hẳn (stop), hay hỏi trạng thái (status).",
         {{"action", "string", "toggle, stop hoặc status", true}}},
        {"list_books", "Liệt kê tên các cuốn sách trong thư viện (tối đa 40, có thể lọc theo một phần tên).",
         {{"query", "string", "Một phần tên sách để lọc (có thể bỏ trống)", false}}},
        {"open_book", "Mở một cuốn sách trong thư viện theo tên (một phần tên cũng được); máy mở sau khi đóng trợ lý.",
         {{"title", "string", "Tên sách hoặc một phần tên", true}}},
    };
    return kTools;
}

const AiTool* AiFindTool(const std::string& name) {
    std::string n = name;
    if (StartsWith(n, kMcpPrefix)) n.erase(0, strlen(kMcpPrefix));
    for (const AiTool& t : AiDeviceTools()) {
        if (n == t.name) return &t;
    }
    return nullptr;
}

bool AiToolArgsFrom(const AiTool& tool, const Node* args, AiToolArgs* out, std::string* error) {
    out->clear();
    if (args != nullptr && args->type != Node::Type::kObject && args->type != Node::Type::kNull) {
        *error = "arguments must be an object";
        return false;
    }
    for (const AiToolParam& p : tool.params) {
        const Node* v = At(args, p.name);
        if (v == nullptr || v->type == Node::Type::kNull) {
            if (p.required) {
                *error = std::string("missing argument: ") + p.name;
                return false;
            }
            continue;
        }
        if (strcmp(p.type, "integer") == 0) {
            if (v->type != Node::Type::kNumber) {
                *error = std::string("not an integer: ") + p.name;
                return false;
            }
            (*out)[p.name] = std::to_string(Int(v));
        } else {
            if (v->type != Node::Type::kString) {
                *error = std::string("not a string: ") + p.name;
                return false;
            }
            if (v->text.size() > 2000) {
                *error = std::string("too long: ") + p.name;
                return false;
            }
            (*out)[p.name] = v->text;
        }
    }
    return true;
}

namespace {

std::string SchemaJson(const AiTool& t, bool upper) {
    std::string props = "{", req = "[";
    bool first_req = true;
    for (size_t i = 0; i < t.params.size(); ++i) {
        const AiToolParam& p = t.params[i];
        if (i) props += ',';
        std::string type = p.type;
        if (upper) std::transform(type.begin(), type.end(), type.begin(), ::toupper);
        props += Quote(p.name) + ":{\"type\":" + Quote(type) + ",\"description\":" + Quote(p.description) + "}";
        if (p.required) {
            if (!first_req) req += ',';
            req += Quote(p.name);
            first_req = false;
        }
    }
    props += "}";
    req += "]";
    return std::string("{\"type\":") + (upper ? "\"OBJECT\"" : "\"object\"") + ",\"properties\":" + props +
           ",\"required\":" + req + "}";
}

} // namespace

std::string AiGeminiToolsJson() {
    std::string s = "[{\"functionDeclarations\":[";
    const auto& tools = AiDeviceTools();
    for (size_t i = 0; i < tools.size(); ++i) {
        if (i) s += ',';
        s += "{\"name\":" + Quote(tools[i].name) + ",\"description\":" + Quote(tools[i].description);
        if (!tools[i].params.empty()) s += ",\"parameters\":" + SchemaJson(tools[i], true);
        s += "}";
    }
    s += "]}]";
    return s;
}

std::string AiOpenAiToolsJson() {
    std::string s = "[";
    const auto& tools = AiDeviceTools();
    for (size_t i = 0; i < tools.size(); ++i) {
        if (i) s += ',';
        s += "{\"type\":\"function\",\"name\":" + Quote(tools[i].name) + ",\"description\":" +
             Quote(tools[i].description) + ",\"parameters\":" + SchemaJson(tools[i], false) + "}";
    }
    s += "]";
    return s;
}

McpAction McpHandle(const Node& payload, const std::string& device_name, const std::string& version,
                    std::string* reply, McpCall* call) {
    if (Str(At(&payload, "jsonrpc")) != "2.0") return McpAction::kNone;
    const std::string method = Str(At(&payload, "method"));
    if (method.empty() || StartsWith(method, "notifications")) return McpAction::kNone;
    const Node* id_node = At(&payload, "id");
    if (id_node == nullptr || id_node->type != Node::Type::kNumber) return McpAction::kNone;
    const int id = Int(id_node);
    const Node* params = At(&payload, "params");
    if (method == "initialize") {
        *reply = "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) +
                 ",\"result\":{\"protocolVersion\":\"2024-11-05\",\"capabilities\":{\"tools\":{}},\"serverInfo\":{"
                 "\"name\":" + Quote(device_name) + ",\"version\":" + Quote(version) + "}}}";
        return McpAction::kReply;
    }
    if (method == "tools/list") {
        std::string list = "[";
        const auto& tools = AiDeviceTools();
        for (size_t i = 0; i < tools.size(); ++i) {
            if (i) list += ',';
            list += "{\"name\":" + Quote(std::string(kMcpPrefix) + tools[i].name) + ",\"description\":" +
                    Quote(tools[i].description) + ",\"inputSchema\":" + SchemaJson(tools[i], false) + "}";
        }
        list += "]";
        *reply = "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"result\":{\"tools\":" + list + "}}";
        return McpAction::kReply;
    }
    if (method == "tools/call") {
        const std::string name = Str(At(params, "name"));
        const AiTool* tool = AiFindTool(name);
        if (tool == nullptr || !StartsWith(name, kMcpPrefix)) {
            *reply = McpError(id, "Unknown tool: " + name);
            return McpAction::kReply;
        }
        std::string err;
        McpCall c;
        c.id = id;
        c.tool = tool;
        if (!AiToolArgsFrom(*tool, At(params, "arguments"), &c.args, &err)) {
            *reply = McpError(id, "Invalid arguments: " + err);
            return McpAction::kReply;
        }
        *call = std::move(c);
        return McpAction::kCall;
    }
    *reply = McpError(id, "Method not implemented: " + method);
    return McpAction::kReply;
}

std::string McpResult(int id, const std::string& text, bool is_error) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"result\":{\"content\":[{\"type\":\"text\",\"text\":" +
           Quote(text) + "}],\"isError\":" + (is_error ? "true" : "false") + "}}";
}

std::string McpError(int id, const std::string& message) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + std::to_string(id) + ",\"error\":{\"code\":-32601,\"message\":" +
           Quote(message) + "}}";
}

// ---- xiaozhi ------------------------------------------------------------------------------------

namespace {

AiHeaders XzHeaders(const XzDevice& d) {
    return {{"Activation-Version", "1"},
            {"Device-Id", d.mac},
            {"Client-Id", d.uuid},
            {"User-Agent", "inkdesk-metalio/" + d.version},
            {"Accept-Language", "vi-VN"}};
}

} // namespace

AiRequest XzBuildOta(const std::string& url, const XzDevice& d) {
    AiRequest r;
    r.url = url;
    r.headers = XzHeaders(d);
    r.body = "{\"version\":2,\"language\":\"vi-VN\",\"flash_size\":" + std::to_string(d.flash_size) +
             ",\"minimum_free_heap_size\":" + std::to_string(d.free_heap) + ",\"mac_address\":" + Quote(d.mac) +
             ",\"uuid\":" + Quote(d.uuid) +
             ",\"chip_model_name\":\"esp32s31\",\"application\":{\"name\":\"inkdesk-metalio\",\"version\":" +
             Quote(d.version) + ",\"compile_time\":" + Quote(d.compile_time) + ",\"idf_version\":" +
             Quote(d.idf_version) + ",\"elf_sha256\":" + Quote(d.elf_sha256) +
             "},\"board\":{\"type\":\"inkdesk-metalio\",\"name\":\"metalio-e-ink4-plus\",\"ssid\":" + Quote(d.ssid) +
             ",\"rssi\":" + std::to_string(d.rssi) + ",\"channel\":" + std::to_string(d.channel) + ",\"ip\":" +
             Quote(d.ip) + ",\"mac\":" + Quote(d.mac) + "}}";
    return r;
}

AiRequest XzBuildActivate(const std::string& url, const XzDevice& d) {
    AiRequest r;
    r.url = url + (url.empty() || url.back() != '/' ? "/activate" : "activate");
    r.headers = XzHeaders(d);
    r.body = "{}"; // Activation-Version 1: no serial number, nothing to sign
    return r;
}

bool XzParseOta(const std::string& body, XzConfig* out) {
    *out = XzConfig();
    Node root;
    if (!aijson::Parse(body, &root) || root.type != Node::Type::kObject) return false;
    if (const Node* a = At(&root, "activation")) {
        out->code = Str(At(a, "code"));
        out->message = Str(At(a, "message"));
        out->challenge = Str(At(a, "challenge"));
        out->timeout_ms = Int(At(a, "timeout_ms"));
    }
    if (const Node* ws = At(&root, "websocket")) {
        out->ws_url = Str(At(ws, "url"));
        out->ws_token = Str(At(ws, "token"));
        out->ws_version = Int(At(ws, "version"), 1);
        if (out->ws_version < 1 || out->ws_version > 3) out->ws_version = 1;
    }
    // "firmware" is ignored: inkdesk never updates itself from this server.
    return true;
}

std::string XzHello() {
    return "{\"type\":\"hello\",\"version\":1,\"transport\":\"websocket\",\"features\":{\"mcp\":true},"
           "\"audio_params\":{\"format\":\"opus\",\"sample_rate\":16000,\"channels\":1,\"frame_duration\":60}}";
}

std::string XzListen(const std::string& session, bool start) {
    return "{\"session_id\":" + Quote(session) + ",\"type\":\"listen\",\"state\":" +
           (start ? "\"start\",\"mode\":\"manual\"}" : "\"stop\"}");
}

std::string XzDetect(const std::string& session, const std::string& text) {
    return "{\"session_id\":" + Quote(session) + ",\"type\":\"listen\",\"state\":\"detect\",\"text\":" + Quote(text) + "}";
}

std::string XzAbort(const std::string& session) {
    return "{\"session_id\":" + Quote(session) + ",\"type\":\"abort\"}";
}

std::string XzMcp(const std::string& session, const std::string& payload) {
    return "{\"session_id\":" + Quote(session) + ",\"type\":\"mcp\",\"payload\":" + payload + "}";
}

bool XzParse(const std::string& json, XzMessage* out) {
    *out = XzMessage();
    if (!aijson::Parse(json, &out->root) || out->root.type != Node::Type::kObject) return false;
    const Node* r = &out->root;
    out->type = Str(At(r, "type"));
    out->state = Str(At(r, "state"));
    out->text = Str(At(r, "text"));
    out->session_id = Str(At(r, "session_id"));
    out->emotion = Str(At(r, "emotion"));
    const Node* ap = At(r, "audio_params");
    out->sample_rate = Int(At(ap, "sample_rate"));
    out->frame_duration = Int(At(ap, "frame_duration"));
    return !out->type.empty();
}

// ---- Gemini Live ------------------------------------------------------------------------------------

std::string GlSetup(const std::string& model, const std::string& system, bool tools) {
    const std::string m = StartsWith(model, "models/") ? model : "models/" + model;
    std::string s = "{\"setup\":{\"model\":" + Quote(m) +
                    ",\"generationConfig\":{\"responseModalities\":[\"AUDIO\"]},\"systemInstruction\":{\"parts\":[{"
                    "\"text\":" + Quote(system) + "}]}";
    if (tools) s += ",\"tools\":" + AiGeminiToolsJson();
    // Push to talk: the device says when speech starts and ends.
    s += ",\"realtimeInputConfig\":{\"automaticActivityDetection\":{\"disabled\":true}},"
         "\"inputAudioTranscription\":{},\"outputAudioTranscription\":{}}}";
    return s;
}

std::string GlActivity(bool start) {
    return start ? "{\"realtimeInput\":{\"activityStart\":{}}}" : "{\"realtimeInput\":{\"activityEnd\":{}}}";
}

std::string GlAudio(const int16_t* pcm16k, size_t n) {
    const std::string raw = Pcm16Le(pcm16k, n);
    return "{\"realtimeInput\":{\"audio\":{\"mimeType\":\"audio/pcm;rate=16000\",\"data\":\"" +
           aijson::Base64Encode(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()) + "\"}}}";
}

std::string GlToolResponse(const std::string& id, const std::string& name, const std::string& result) {
    return "{\"toolResponse\":{\"functionResponses\":[{\"id\":" + Quote(id) + ",\"name\":" + Quote(name) +
           ",\"response\":{\"result\":" + Quote(result) + "}}]}}";
}

void GlParse(const std::string& msg, std::vector<LiveEvent>* out) {
    Node root;
    if (!aijson::Parse(msg, &root) || root.type != Node::Type::kObject) return;
    LiveEvent e;
    if (At(&root, "setupComplete") != nullptr) {
        e.kind = LiveEvent::Kind::kReady;
        out->push_back(std::move(e));
        return;
    }
    if (const Node* err = At(&root, "error")) {
        e.kind = LiveEvent::Kind::kError;
        e.text = Str(At(err, "message"));
        out->push_back(std::move(e));
        return;
    }
    if (const Node* tc = At(&root, "toolCall")) {
        const Node* calls = At(tc, "functionCalls");
        for (size_t i = 0; calls != nullptr && i < calls->items.size(); ++i) {
            LiveEvent c;
            c.kind = LiveEvent::Kind::kToolCall;
            c.call_id = Str(At(&calls->items[i], "id"));
            c.name = Str(At(&calls->items[i], "name"));
            if (const Node* a = At(&calls->items[i], "args")) c.args = *a;
            out->push_back(std::move(c));
        }
        return;
    }
    const Node* sc = At(&root, "serverContent");
    if (sc == nullptr) return;
    if (const Node* it = At(sc, "inputTranscription"); it != nullptr && !Str(At(it, "text")).empty()) {
        LiveEvent u;
        u.kind = LiveEvent::Kind::kUserText;
        u.text = Str(At(it, "text"));
        out->push_back(std::move(u));
    }
    if (const Node* ot = At(sc, "outputTranscription"); ot != nullptr && !Str(At(ot, "text")).empty()) {
        LiveEvent a;
        a.kind = LiveEvent::Kind::kAnswerText;
        a.text = Str(At(ot, "text"));
        out->push_back(std::move(a));
    }
    const Node* parts = At(At(sc, "modelTurn"), "parts");
    for (size_t i = 0; parts != nullptr && i < parts->items.size(); ++i) {
        const Node* inline_data = At(&parts->items[i], "inlineData");
        const std::string data = Str(At(inline_data, "data"));
        if (data.empty()) continue;
        std::vector<uint8_t> bytes;
        if (!aijson::Base64Decode(data.data(), data.size(), &bytes)) continue;
        LiveEvent a;
        a.kind = LiveEvent::Kind::kAudio;
        PcmFromLe(bytes, &a.pcm);
        out->push_back(std::move(a));
    }
    if (aijson::IsTrue(At(sc, "interrupted"))) {
        LiveEvent x;
        x.kind = LiveEvent::Kind::kInterrupted;
        out->push_back(std::move(x));
    }
    if (aijson::IsTrue(At(sc, "turnComplete"))) {
        LiveEvent d;
        d.kind = LiveEvent::Kind::kTurnDone;
        out->push_back(std::move(d));
    }
}

// ---- ChatGPT Realtime ---------------------------------------------------------------------------------

std::string OaSessionUpdate(const std::string& system, bool tools) {
    std::string s = "{\"type\":\"session.update\",\"session\":{\"type\":\"realtime\",\"instructions\":" +
                    Quote(system) +
                    ",\"output_modalities\":[\"audio\"],\"audio\":{\"input\":{\"format\":{\"type\":\"audio/pcm\","
                    "\"rate\":24000},\"transcription\":{\"model\":\"" + std::string(kOpenAiSttModel) +
                    "\"},\"turn_detection\":null},\"output\":{\"format\":{\"type\":\"audio/pcm\",\"rate\":24000},"
                    "\"voice\":\"" + std::string(kOpenAiVoice) + "\"}}";
    if (tools) s += ",\"tools\":" + AiOpenAiToolsJson() + ",\"tool_choice\":\"auto\"";
    s += "}}";
    return s;
}

std::string OaAppend(const int16_t* pcm24k, size_t n) {
    const std::string raw = Pcm16Le(pcm24k, n);
    return "{\"type\":\"input_audio_buffer.append\",\"audio\":\"" +
           aijson::Base64Encode(reinterpret_cast<const uint8_t*>(raw.data()), raw.size()) + "\"}";
}

std::string OaCommit() { return "{\"type\":\"input_audio_buffer.commit\"}"; }
std::string OaClear() { return "{\"type\":\"input_audio_buffer.clear\"}"; }
std::string OaResponseCreate() { return "{\"type\":\"response.create\"}"; }
std::string OaCancel() { return "{\"type\":\"response.cancel\"}"; }

std::string OaToolOutput(const std::string& call_id, const std::string& output) {
    return "{\"type\":\"conversation.item.create\",\"item\":{\"type\":\"function_call_output\",\"call_id\":" +
           Quote(call_id) + ",\"output\":" + Quote(output) + "}}";
}

void OaParse(const std::string& msg, std::vector<LiveEvent>* out) {
    Node root;
    if (!aijson::Parse(msg, &root) || root.type != Node::Type::kObject) return;
    const std::string type = Str(At(&root, "type"));
    LiveEvent e;
    if (type == "session.updated") {
        e.kind = LiveEvent::Kind::kReady;
    } else if (type == "error") {
        e.kind = LiveEvent::Kind::kError;
        e.text = Str(At(At(&root, "error"), "message"));
    } else if (type == "response.output_audio.delta" || type == "response.audio.delta") {
        const std::string data = Str(At(&root, "delta"));
        std::vector<uint8_t> bytes;
        if (data.empty() || !aijson::Base64Decode(data.data(), data.size(), &bytes)) return;
        e.kind = LiveEvent::Kind::kAudio;
        PcmFromLe(bytes, &e.pcm);
    } else if (type == "response.output_audio_transcript.delta" || type == "response.audio_transcript.delta" ||
               type == "response.output_text.delta") {
        e.kind = LiveEvent::Kind::kAnswerText;
        e.text = Str(At(&root, "delta"));
        if (e.text.empty()) return;
    } else if (type == "conversation.item.input_audio_transcription.completed") {
        e.kind = LiveEvent::Kind::kUserText;
        e.text = Str(At(&root, "transcript"));
        e.final = true;
    } else if (type == "response.function_call_arguments.done") {
        e.kind = LiveEvent::Kind::kToolCall;
        e.call_id = Str(At(&root, "call_id"));
        e.name = Str(At(&root, "name"));
        const std::string args = Str(At(&root, "arguments"));
        if (!args.empty()) aijson::Parse(args, &e.args);
    } else if (type == "response.done") {
        // A response that only called tools is not the end of the turn: the
        // answer comes after the tool output.
        const Node* outputs = At(At(&root, "response"), "output");
        for (size_t i = 0; outputs != nullptr && i < outputs->items.size(); ++i) {
            if (Str(At(&outputs->items[i], "type")) == "function_call") return;
        }
        e.kind = LiveEvent::Kind::kTurnDone;
        const std::string status = Str(At(At(&root, "response"), "status"));
        if (status == "failed") {
            e.kind = LiveEvent::Kind::kError;
            e.text = Str(At(At(At(At(&root, "response"), "status_details"), "error"), "message"));
            if (e.text.empty()) e.text = "ChatGPT không trả lời được";
        }
    } else {
        return;
    }
    out->push_back(std::move(e));
}
