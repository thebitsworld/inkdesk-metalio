#pragma once

// Telex input for the on-screen keyboard: letters typed one by one become
// Vietnamese (aa â, aw ă, ee ê, oo ô, ow ơ, uw / w ư, dd đ; tones s f r x j,
// z removes the tone). The tone goes on the vowel the classic rules pick
// (hòa, thủy, người, khuyển) and moves as the word grows. Typing a marking
// key twice undoes it and keeps the letter ("ass" -> "as"); the rest of that
// word is then typed as is, until a backspace deletes the letter the undo
// left ("ass" -> "as", backspace -> "a", s -> "á").

#include <cstdint>
#include <string>
#include <vector>

class TelexComposer {
public:
    /** Start from existing text (typing appends to it). */
    void Reset(const std::string& text);
    /** Plain typing (passwords): keys go in as they are, no Telex. */
    void SetPlain(bool plain) { plain_ = plain; }

    /** A typed character: letters go through Telex, anything else ends the word. */
    void Key(uint32_t c);
    /** Delete the last letter (or character). */
    void Backspace();

    /** The whole text: finished words plus the word being typed. */
    std::string Text() const;

    /**
     * Keys that type the word being typed (empty between words). After a
     * backspace these are the word re-spelled: shapes doubled, tone last.
     */
    const std::string& WordKeys() const { return keys_; }
    /** Replace the word being typed with `word` (UTF-8) and finish it. */
    void ReplaceWord(const std::string& word);

private:
    struct Letter {
        uint32_t base; // lower case: a..z, â ê ô ă ơ ư đ
        bool upper;
    };
    void Commit();
    void Respell(); // keys_ from word_ and tone_
    std::string RenderWord() const;
    // [first, end) of the vowels that carry the tone (qu/gi left out).
    void VowelCluster(size_t* first, size_t* end) const;
    int TonePosition() const;
    bool HasVowel() const;
    void Push(uint32_t lower, bool upper);

    std::string committed_;
    std::vector<Letter> word_;
    int tone_ = 0;     // 0 none; 1 s acute, 2 f grave, 3 r hook, 4 x tilde, 5 j dot below
    bool raw_ = false; // an undo happened: the rest of the word is typed as is
    size_t raw_at_ = 0; // with raw_: index in word_ of the letter the undo added
    std::string keys_; // see WordKeys
    bool plain_ = false;
};
