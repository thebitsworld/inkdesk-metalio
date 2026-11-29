#pragma once

// "Đổi AI": who answers, which model and how hard it thinks, picked from the
// Trợ lý AI screen (the voice) or the reader's "Hỏi AI" sheet (typed
// questions). A screen of its own: three rows (vendor, model, effort) and
// "Xong"; it owns the touch and keys until left. What is picked is saved at
// once (the voice: the provider and its voice model; typed questions: the
// text provider and its text model; the effort is the vendor's).

#include <functional>
#include <string>

namespace aiui {

enum class PickFor { kVoice, kText };

/** Show the picker until "Xong" / back; true if anything changed. `online` joins
 *  Wi-Fi for "Cập nhật danh sách theo key" (false: no network). */
bool PickAi(PickFor what, const std::function<bool()>& online = {});

/** One line naming who answers, e.g. "Gemini · gemini-3.8-flash · Thấp". */
std::string PickSummary(PickFor what);

} // namespace aiui
