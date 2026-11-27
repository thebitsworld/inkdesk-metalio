// Host test of the keyboard's word suggestions: bash tools/host-render/test_suggest.sh
// Each case: the keys typed and a word that must be among the first 3
// suggestions (or "-" for none). Run with -v to print every list.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>

#include "suggest.h"

namespace {

int failures = 0;
bool verbose = false;

void Check(const char* keys, const char* want, int within = 3) {
    std::string out[3];
    const int n = SuggestWords(keys, out, 3);
    bool found = std::strcmp(want, "-") == 0 ? n == 0 : false;
    for (int i = 0; i < n && i < within; ++i) found |= out[i] == want;
    if (!found || verbose) {
        printf("%s %-8s ->", found ? "    " : "FAIL", keys);
        for (int i = 0; i < n; ++i) printf(" %s", out[i].c_str());
        printf("   (want %s in first %d)\n", want, within);
    }
    if (!found) ++failures;
}

} // namespace

int main(int argc, char** argv) {
    verbose = argc > 1 && std::strcmp(argv[1], "-v") == 0;
    // Marks left out: offered.
    Check("mot", "một", 1);
    Check("khong", "không", 1);
    Check("nguoi", "người", 1);
    Check("duoc", "được", 1);
    Check("chin", "chín", 1);
    Check("muoi", "mười");
    Check("tieng", "tiếng");
    // Marks typed must stay.
    Check("mootj", "mộ", 1);  // ô and the dot below stay first ("một" itself is on the screen)
    Check("moo", "một");
    Check("mos", "mới");
    Check("Mot", "Một", 1);   // capital kept
    Check("VIEEJ", "VIỆC", 1); // all capitals kept ("việt" is rare in the books counted)
    // Completion.
    Check("ngu", "người");
    Check("khon", "không", 1);
    // Slips from the owner's test (27 November 2026).
    Check("mor", "một");
    Check("mit", "một");
    Check("xhin", "chín", 1);
    Check("by", "bay");
    Check("muoo", "muốn");

    // Speed: the worst inputs are long words with many slips to try.
    const char* slow[] = {"nguyeenx", "khuyeenr", "chuwowng", "a", "ngh"};
    std::string out[3];
    const auto t0 = std::chrono::steady_clock::now();
    for (int r = 0; r < 20; ++r) {
        for (const char* k : slow) SuggestWords(k, out, 3);
    }
    const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
    printf("speed: %.2f ms per word on this PC\n", us / 100.0 / 1000.0);

    if (failures) {
        printf("%d failure(s)\n", failures);
        return 1;
    }
    printf("all suggestion cases pass\n");
    return 0;
}
