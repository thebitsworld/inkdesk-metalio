// Host test of main/safe_file.cc: a new version replaces the old one, a
// failed write keeps the old one, and a power cut between removing the old
// file and renaming the new one is recovered when the file is read.
#include <cstdio>
#include <string>

#include "safe_file.h"

static int g_failed = 0;

static std::string ReadAll(const std::string& path) {
    FILE* f = OpenSafely(path);
    if (f == nullptr) return "<none>";
    std::string s;
    char buf[64];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

static void Expect(const char* what, const std::string& got, const std::string& want) {
    if (got != want) {
        fprintf(stderr, "FAIL %s: got \"%s\", want \"%s\"\n", what, got.c_str(), want.c_str());
        ++g_failed;
    }
}

static void Write(const std::string& path, const char* text, bool ok) {
    FILE* f = CreateSafely(path);
    if (f == nullptr) return;
    fputs(text, f);
    CommitFile(f, path, ok);
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "/tmp";
    const std::string path = dir + "/safe-test.txt";
    remove(path.c_str());
    remove(TmpPathOf(path).c_str());
    Write(path, "one", true);
    Expect("first write", ReadAll(path), "one");
    Write(path, "two", true);
    Expect("replaced", ReadAll(path), "two");
    Write(path, "three", false);
    Expect("failed write keeps the old", ReadAll(path), "two");
    Expect("failed write leaves no .tmp", ReadAll(TmpPathOf(path)), "<none>");
    // The cut: old removed, the finished .tmp not yet renamed.
    FILE* f = fopen(TmpPathOf(path).c_str(), "wb");
    fputs("four", f);
    fclose(f);
    remove(path.c_str());
    Expect("recovered from the .tmp", ReadAll(path), "four");
    Expect("the .tmp is gone after recovery", ReadAll(TmpPathOf(path)), "<none>");
    // The .tmp is the only copy again (a rename that failed) and the next
    // write comes before any read: it must not truncate the .tmp, and when
    // that write fails the recovered copy is still there.
    f = fopen(TmpPathOf(path).c_str(), "wb");
    fputs("five", f);
    fclose(f);
    remove(path.c_str());
    Write(path, "six", false);
    Expect("a failed write after a lost rename keeps the .tmp copy", ReadAll(path), "five");
    f = fopen(TmpPathOf(path).c_str(), "wb");
    fputs("seven", f);
    fclose(f);
    remove(path.c_str());
    Write(path, "eight", true);
    Expect("a write after a lost rename replaces the recovered copy", ReadAll(path), "eight");
    Expect("no .tmp left after that write", ReadAll(TmpPathOf(path)), "<none>");
    remove(path.c_str());
    if (g_failed) return 1;
    printf("safe file checks passed\n");
    return 0;
}
