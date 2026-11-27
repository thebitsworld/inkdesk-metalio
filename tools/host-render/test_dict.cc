// Host test of the StarDict reader: bash tools/host-render/test_dict.sh
#include <cstdio>
#include <string>

#include "dictionary.h"

namespace {

int failures = 0;

void Check(Dictionary& dict, const char* word, const char* head, const char* contains) {
    Dictionary::Result r;
    const bool found = dict.Lookup(word, &r);
    const bool ok = head == nullptr ? !found
                                    : found && r.headword == head && r.text.find(contains) != std::string::npos;
    if (!ok) {
        ++failures;
        printf("FAIL %-14s -> %s \"%s\" [%s]\n", word, found ? "found" : "not found", r.headword.c_str(), r.text.c_str());
    }
}

} // namespace

int main() {
    Dictionary dict;
    dict.Scan();
    if (!dict.Available()) {
        printf("FAIL no dictionary found\n");
        return 1;
    }
    for (int pass = 0; pass < 2; ++pass) { // the second pass reads the saved samples
        Check(dict, "book", "book", "quyển sách");
        Check(dict, "Book", "Book", "danh từ riêng");
        Check(dict, "BOOK", "Book", "");        // case-insensitive: the first match
        Check(dict, "books", "book", "đặt chỗ & giữ"); // plural; entity decoded
        Check(dict, "“books,”", "book", "");     // punctuation around a selection
        Check(dict, "running", "run", "chạy\nđiều hành");
        Check(dict, "studied", "study", "nghiên cứu");
        Check(dict, "stopped", "stop", "dừng");
        Check(dict, "making", "make", "chế tạo");
        Check(dict, "happiest", nullptr, "");     // not handled: no "happy" from "happi"
        Check(dict, "don’t", "don't", "do not"); // curly apostrophe
        Check(dict, "zebra", "zebra", "ố");       // numeric entity
        Check(dict, "filler0250", "filler0250", "number 250");
        Check(dict, "filler0499", "filler0499", "number 499");
        Check(dict, "nonexistent", nullptr, "");
        Dictionary again;
        again.Scan();
        dict = std::move(again);
    }
    if (failures == 0) printf("DICT OK\n");
    return failures == 0 ? 0 : 1;
}
