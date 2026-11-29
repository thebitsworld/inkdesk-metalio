// Host test of the StarDict reader: bash tools/host-render/test_dict.sh
#include <cstdio>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <utime.h>

#include "dictionary.h"

namespace {

int failures = 0;

// A plain StarDict dictionary (sametypesequence=m) at INKDESK_DICT_DIR/<name>/<name>
// with headwords already in StarDict order.
void WriteDict(const std::string& name, const std::vector<std::string>& words) {
    const std::string dir = std::string(INKDESK_DICT_DIR) + "/" + name;
    mkdir(dir.c_str(), 0755);
    const std::string base = dir + "/" + name;
    std::string idx, data;
    for (const std::string& w : words) {
        const std::string body = "meaning of " + w;
        const uint32_t off = static_cast<uint32_t>(data.size()), size = static_cast<uint32_t>(body.size());
        idx += w;
        idx += '\0';
        for (uint32_t v : {off, size}) {
            for (int s = 24; s >= 0; s -= 8) idx += static_cast<char>(v >> s & 0xFF);
        }
        data += body;
    }
    FILE* f = fopen((base + ".ifo").c_str(), "wb");
    fprintf(f, "StarDict's dict ifo file\nversion=2.4.2\nbookname=%s\nsametypesequence=m\n", name.c_str());
    fclose(f);
    f = fopen((base + ".idx").c_str(), "wb");
    fwrite(idx.data(), 1, idx.size(), f);
    fclose(f);
    f = fopen((base + ".dict").c_str(), "wb");
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

std::vector<std::string> Numbered(const char* prefix, int count, size_t pad) {
    std::vector<std::string> v;
    for (int i = 0; i < count; ++i) {
        char n[16];
        snprintf(n, sizeof(n), "%03d", i);
        v.push_back(prefix + std::string(n) + std::string(pad, 'x'));
    }
    return v;
}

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
    // Long headwords (phrases): 64 index entries are far more than a few KB.
    WriteDict("long_dict", Numbered("long-entry-", 200, 150));
    // Two dictionaries in folders named "*_dict" whose .idx files are the
    // same size: each needs its own saved samples.
    WriteDict("p_dict", Numbered("pword", 300, 0));
    WriteDict("q_dict", Numbered("qword", 300, 0));
    // Vietnamese headwords (StarDict order: bytes after ASCII case folding).
    WriteDict("vi_dict", {"ăn", "đi", "ơi", "ước"});
    // A dictionary replaced later by a newer edition with an index of the same size.
    WriteDict("r_dict", Numbered("rword", 300, 0));
    const std::string long63 = "long-entry-063" + std::string(150, 'x');
    const std::string long199 = "long-entry-199" + std::string(150, 'x');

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
        Check(dict, long63.c_str(), long63.c_str(), "meaning of long-entry-063");
        Check(dict, long199.c_str(), long199.c_str(), "meaning of long-entry-199");
        Check(dict, "pword010", "pword010", "meaning of pword010");
        Check(dict, "qword010", "qword010", "meaning of qword010");
        Check(dict, "qword299", "qword299", "meaning of qword299");
        // A capital letter that is not ASCII (a sentence start).
        Check(dict, "Đi", "đi", "meaning of đi");
        Check(dict, "ĐI", "đi", "meaning of đi");
        Check(dict, "Ăn,", "ăn", "meaning of ăn");
        Check(dict, "Ơi!", "ơi", "meaning of ơi");
        Check(dict, "Ước", "ước", "meaning of ước");
        Check(dict, pass == 0 ? "rword200" : "sword200", pass == 0 ? "rword200" : "sword200", "meaning of");
        if (pass == 0) { // the newer edition: same index size, other words, another time
            WriteDict("r_dict", Numbered("sword", 300, 0));
            const std::string idx = std::string(INKDESK_DICT_DIR) + "/r_dict/r_dict.idx";
            struct stat st = {};
            stat(idx.c_str(), &st);
            // Far from now: both builds of test_dict.sh share the cache folder.
            struct utimbuf times = {st.st_atime + 100000, st.st_mtime + 100000};
            utime(idx.c_str(), &times);
        }
        Dictionary again;
        again.Scan();
        dict = std::move(again);
    }
    if (failures == 0) printf("DICT OK\n");
    return failures == 0 ? 0 : 1;
}
