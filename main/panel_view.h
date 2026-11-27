#pragma once

// A plain screen for the network features: a header (touch: back), a status
// line, rows of "label / value" (touch: edit), a paragraph of text and up to
// two buttons at the bottom. Used by KOSync (account, the two positions) and
// OPDS (a book's page), and as the "busy" screen while the network works.

#include <string>
#include <vector>

#include "text_page.h"

class PanelView {
public:
    PanelView();

    struct Row {
        std::string label, value;
    };

    void Show(const std::string& title, const std::string& status, const std::vector<Row>& rows,
              const std::string& body, const std::vector<std::string>& buttons);
    /** A message in the middle of the screen while something slow runs. */
    void ShowBusy(const std::string& title, const std::string& text);
    /** Replace the busy message (a quick partial refresh). */
    void UpdateBusy(const std::string& text);

    bool HitBack(int x, int y) const;
    /** Row index under a touch, -1 if none. */
    int HitRow(int x, int y) const;
    /** Button index under a touch, -1 if none. */
    int HitButton(int x, int y) const;

private:
    TextPage ui_;
    TextPage body_;
    size_t rows_ = 0;
    size_t buttons_ = 0;
};
