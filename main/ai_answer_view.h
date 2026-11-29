#pragma once

// The answer to "Giải thích / Dịch / Tóm tắt" (the reader's selection bar
// and menu): the text asked about, small, on top, then the answer as it
// streams in, in pages (swipe or the volume keys), read aloud sentence by
// sentence when "Đọc trả lời bằng giọng" is on. Run() owns the touch and keys
// until the user leaves (back, BOOT, the left touch key, a swipe down); the
// request is cancelled then. Wi-Fi must be connected.

#include <string>
#include <vector>

#include "ai_proto.h"
#include "ui.h"

class AiAnswerView {
public:
    /** Ask the chosen provider about `quote` (`messages`: the question) and show the answer. */
    void Run(const std::string& title, const std::string& quote, const std::vector<AiMessage>& messages);

private:
    void DrawAll();
    void DrawAnswer();
    void DrawFooter();
    void Refresh(bool final);

    std::string title_, quote_, vendor_;
    std::string text_, error_, status_;
    bool done_ = false, speaking_ = false;
    std::vector<std::string> lines_;
    int page_ = 0, pages_ = 1, per_page_ = 1;
    ui::Rect area_, footer_, stop_;
};
