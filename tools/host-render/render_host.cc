// Host check: render the reader pages to PGM files with a fake panel.
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "Utf8.h"
#include "epub_text.h"
#include "fonts.h"
#include "text_page.h"

static uint8_t g_fb[1216][684];

extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray) {
  if (x < 0 || y < 0 || x >= 684 || y >= 1216) return;
  g_fb[y][x] = gray;
}
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray) {
  for (int j = y; j < y + h; ++j)
    for (int i = x; i < x + w; ++i) metalio_panel_pixel(i, j, gray);
}

int main(int argc, char** argv) {
  const std::string path = argv[1];
  std::string text;
  size_t start_at = 0;
  if (path.size() > 5 && path.compare(path.size() - 5, 5, ".epub") == 0) {
    EpubText epub;
    if (!EpubToText(path, epub)) return 1;
    text = epub.text; // already NFC
    for (const TocEntry& e : epub.toc) fprintf(stderr, "toc %zu depth %d: %s\n", e.offset, e.depth, e.label.c_str());
    if (argc > 3) start_at = epub.toc.at(atoi(argv[3])).offset; // render from a TOC entry
    FILE* dump = fopen((std::string(argv[2]) + "/text.txt").c_str(), "wb");
    fprintf(dump, "%s\n%s", epub.title.c_str(), text.c_str());
    fclose(dump);
  } else {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    text = utf8ComposeNfc(ss.str());
  }
  TextPage page(ReaderFont(), HeadingFont());
  PageStyle style;
  const TextBox box = {40, 48, 684 - 80, 1216 - 48 - 90};
  size_t start = start_at;
  for (int n = 1; n <= 6 && start < text.size(); ++n) {
    for (auto& row : g_fb) for (auto& p : row) p = 15;
    const size_t next = page.DrawPage(text, start, box, style);
    char footer[32];
    snprintf(footer, sizeof footer, "%d", n);
    page.DrawLine(footer, 40, 1216 - 36);
    metalio_panel_fill_rect(40, 1216 - 36 - page.Ascender() - 14, 684 - 80, 1, 8);
    char name[64];
    snprintf(name, sizeof name, "%s/page%d.pgm", argv[2], n);
    FILE* f = fopen(name, "wb");
    fprintf(f, "P5\n684 1216\n255\n");
    for (auto& row : g_fb) for (auto p : row) fputc(p * 17, f);
    fclose(f);
    fprintf(stderr, "page %d: bytes %zu..%zu\n", n, start, next);
    if (next == start) break;
    start = next;
  }
}
