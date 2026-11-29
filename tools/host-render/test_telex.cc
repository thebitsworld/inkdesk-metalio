// Host test of the Telex composer: bash tools/host-render/test_telex.sh
#include <cstdio>
#include <string>

#include "telex.h"

namespace {

int failures = 0;

// Type `keys` ('<' is backspace) and compare the text with `want`.
void Check(const char* keys, const char* want, const char* start = "") {
    TelexComposer t;
    t.Reset(start);
    for (const char* k = keys; *k; ++k) {
        if (*k == '<') t.Backspace();
        else t.Key(static_cast<unsigned char>(*k));
    }
    const std::string got = t.Text();
    if (got != want) {
        ++failures;
        printf("FAIL %-22s -> \"%s\", want \"%s\"\n", keys, got.c_str(), want);
    }
}

// Type `keys` and compare WordKeys() with `want`; `first` is typed before
// (a capital first letter). Re-typing WordKeys() must give the same word.
void CheckKeys(const char* keys, const char* want, const char* first = "") {
    TelexComposer t;
    t.Reset("");
    std::string all = std::string(first) + keys;
    for (char k : all) {
        if (k == '<') t.Backspace();
        else t.Key(static_cast<unsigned char>(k));
    }
    if (t.WordKeys() != want) {
        ++failures;
        printf("FAIL keys %-16s -> \"%s\", want \"%s\"\n", all.c_str(), t.WordKeys().c_str(), want);
        return;
    }
    TelexComposer again;
    again.Reset("");
    for (char k : t.WordKeys()) again.Key(static_cast<unsigned char>(k));
    const std::string text = t.Text();
    const std::string word = text.substr(text.find_last_of(' ') == std::string::npos ? 0 : text.find_last_of(' ') + 1);
    if (again.Text() != word) {
        ++failures;
        printf("FAIL re-typed %s -> \"%s\", want \"%s\"\n", t.WordKeys().c_str(), again.Text().c_str(), word.c_str());
    }
}

} // namespace

int main() {
    // Letters and shapes
    Check("Vieejt Nam", "Việt Nam");
    Check("tieesng", "tiếng");
    Check("khoong", "không");
    Check("ddaays", "đấy");
    Check("aw", "ă");
    Check("ow", "ơ");
    Check("uow", "ươ");
    Check("tw", "tư");
    Check("w", "ư");
    Check("Uw", "Ư");
    Check("nguyeen", "nguyên");
    // Tone placement (classic: hòa, thủy)
    Check("hoaf", "hòa");
    Check("hoangf", "hoàng");
    Check("toans", "toán");
    Check("thuyr", "thủy");
    Check("muaf", "mùa");
    Check("mias", "mía");
    Check("ngoaif", "ngoài");
    Check("khuyeenr", "khuyển");
    Check("chuyeenj", "chuyện");
    Check("quyeets", "quyết");
    Check("quas", "quá");
    Check("quoocs", "quốc");
    Check("gias", "giá");
    Check("gif", "gì");
    Check("giuwax", "giữa");
    Check("nguwowfi", "người");
    Check("dduwowngf", "đường");
    Check("nuwowcs", "nước");
    Check("cuar", "của");
    Check("vaof", "vào");
    Check("trungf", "trùng");
    Check("Vieetj", "Việt");
    Check("VIEETJ", "VIỆT");
    Check("aaj", "ậ");
    Check("awj", "ặ");
    Check("eej", "ệ");
    Check("ooj", "ộ");
    Check("owj", "ợ");
    // The tone moves as the word grows: typed early, placed right at the end.
    Check("hoafng", "hoàng");
    Check("nguowif", "người");
    Check("Vieejt<", "Việ");
    Check("tooi", "tôi");
    Check("tofoi", "tồi");
    // Undo by typing twice, z removes the tone
    Check("ass", "as");
    Check("aaa", "aa");
    Check("ddd", "dd");
    Check("aww", "aw");
    Check("uoww", "uow");
    Check("asz", "a");
    Check("z", "z");
    Check("s", "s");
    // Words, punctuation, backspace, existing text
    Check("xin chaof, banj!", "xin chào, bạn!");
    Check("Vieejt<<", "Vi");
    Check("as <<", "");
    Check("hay", "Ghi chú hay", "Ghi chú ");
    Check("abc 123.", "abc 123.");
    // Word keys (for suggestions): as typed, re-spelled after a backspace;
    // re-typing the re-spelled keys gives the same word.
    CheckKeys("xin moo", "moo");
    CheckKeys("guowif<", "Nguwowf", "N");
    CheckKeys("Vieejt<", "Vieej");
    CheckKeys("dduwowngf<", "dduwownf");
    CheckKeys("ab ", "");
    // Backspace after an undo: deletes the last letter shown; once the letter
    // the undo left is gone, Telex works again.
    Check("ass<", "a");
    Check("ass<s", "á");
    Check("ass<<", "");
    Check("aaa<a", "â");
    Check("ddd<d", "đ");
    Check("aww<w", "ă");
    Check("uoww<w", "ươ");
    Check("tieess<s", "tiế");
    Check("asso<", "as");
    Check("asso<s", "ass"); // the undo's letter is still there: as typed
    Check("Ass<S", "Á");
    CheckKeys("asso<", "ass");
    CheckKeys("aasao<", "asaa");
    CheckKeys("ddda<", "ddd");
    CheckKeys("ass<", "a");
    {
        TelexComposer t;
        t.Reset("");
        for (const char* k = "xin mor"; *k; ++k) t.Key(static_cast<unsigned char>(*k));
        t.ReplaceWord("một");
        t.Key(' ');
        if (t.Text() != "xin một " || !t.WordKeys().empty()) {
            ++failures;
            printf("FAIL ReplaceWord -> \"%s\"\n", t.Text().c_str());
        }
    }
    if (failures == 0) printf("TELEX OK\n");
    return failures == 0 ? 0 : 1;
}
