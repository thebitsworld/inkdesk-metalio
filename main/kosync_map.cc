#include "kosync_map.h"

#include "epub_text.h"
#include "md5.h"
#include "txt_book.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

std::string KoDocumentId(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (f == nullptr) return {};
    Md5 md5;
    char buf[1024];
    // KOReader (util.partialMD5): for i = -1..10, 1 KB at 1024 << 2i; the
    // shift by -2 wraps to 0 in LuaJIT's 32-bit bit ops.
    for (int i = -1; i <= 10; ++i) {
        const long offset = i < 0 ? 0 : 1024L << (2 * i);
        if (fseek(f, offset, SEEK_SET) != 0) break;
        const size_t got = fread(buf, 1, sizeof(buf), f);
        if (got == 0) break;
        md5.Update(buf, got);
    }
    fclose(f);
    return md5.HexDigest();
}

namespace {

// Spine document holding `pos`: the last one starting at or before it (an
// empty document shares its start with the next one, which holds the text).
int SpineIndexOf(const TxtBook& book, size_t pos) {
    const auto& spine = book.Spine();
    int found = -1;
    for (size_t i = 0; i < spine.size(); ++i) {
        if (spine[i].first <= pos) found = static_cast<int>(i);
        else break;
    }
    return found;
}

} // namespace

std::string KoXPointer(const TxtBook& book, size_t pos) {
    const int doc = SpineIndexOf(book, pos);
    if (doc < 0) return {};
    const auto& [start, entry] = book.Spine()[static_cast<size_t>(doc)];
    const int para = static_cast<int>(book.CountBreaks(start, pos));
    std::string path = EpubParagraphPath(book.Path(), entry, para);
    if (path.empty()) path = "/body";
    return "/body/DocFragment[" + std::to_string(doc + 1) + "]" + path;
}

size_t KoOffsetOf(const TxtBook& book, const std::string& xpointer, double percentage, bool* exact) {
    if (exact) *exact = false;
    const auto& spine = book.Spine();
    const size_t frag = xpointer.find("DocFragment[");
    if (frag != std::string::npos && !spine.empty()) {
        const int n = atoi(xpointer.c_str() + frag + 12);
        const size_t close = xpointer.find(']', frag);
        if (n >= 1 && static_cast<size_t>(n) <= spine.size() && close != std::string::npos) {
            const auto& [start, entry] = spine[static_cast<size_t>(n - 1)];
            const int para = EpubParagraphAt(book.Path(), entry, xpointer.substr(close + 1));
            if (para >= 0) {
                if (exact) *exact = true;
                return std::min(book.AfterBreaks(start, static_cast<size_t>(para)), book.Size() ? book.Size() - 1 : 0);
            }
            return start;
        }
    }
    percentage = std::min(1.0, std::max(0.0, percentage));
    const size_t at = static_cast<size_t>(percentage * static_cast<double>(book.Size()));
    return std::min(at, book.Size() ? book.Size() - 1 : 0);
}
