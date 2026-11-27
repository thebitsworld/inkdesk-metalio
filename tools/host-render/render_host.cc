// Host check: open a book through TxtBook (cache files in <outdir>/cache) and
// render reader pages to PGM files with a fake panel.
//   render_host <book> <outdir> [toc-index] [--check]
// --check pages through the whole book through the text window, as the
// reader does, and compares every page break with a layout of the full text.
#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "epub_text.h"
#include "fonts.h"
#include "text_page.h"
#include "txt_book.h"

static uint8_t g_fb[1216][684];

extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray) {
  if (x < 0 || y < 0 || x >= 684 || y >= 1216) return;
  g_fb[y][x] = gray;
}
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray) {
  for (int j = y; j < y + h; ++j)
    for (int i = x; i < x + w; ++i) metalio_panel_pixel(i, j, gray);
}

static const TextBox kBox = {40, 48, 684 - 80, 1216 - 48 - 90};
static constexpr size_t kAhead = 16 * 1024; // as in reader_view.cc

// One page through the window, as ReaderView::Show does; returns the next start.
static size_t WindowPage(const TxtBook& book, TextPage& page, size_t start, bool draw) {
  size_t base = 0;
  const std::string& text = book.Window(start, start + kAhead, &base);
  if (start < base || start - base > text.size()) {
    fprintf(stderr, "window %zu+%zu does not cover %zu\n", base, text.size(), start);
    exit(2);
  }
  PageStyle style;
  return base + (draw ? page.DrawPage(text, start - base, kBox, style) : page.MeasurePage(text, start - base, kBox, style));
}

static std::string AllText(const TxtBook& book) {
  std::string all;
  for (size_t pos = 0; pos < book.Size();) {
    size_t base = 0;
    const std::string& w = book.Window(pos, pos + 1, &base);
    all.append(w, pos - base, std::string::npos);
    pos = base + w.size();
  }
  return all;
}

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s <book> <outdir> [toc-index] [--check]\n", argv[0]);
    return 1;
  }
  const std::string path = argv[1], out = argv[2];
  bool check = false;
  int toc_index = -1;
  for (int i = 3; i < argc; ++i) {
    if (strcmp(argv[i], "--check") == 0) check = true;
    else toc_index = atoi(argv[i]);
  }
  TxtBook book;
  if (!book.Open(path)) return 1;
  for (const TocEntry& e : book.Toc()) fprintf(stderr, "toc %zu depth %d: %s\n", e.offset, e.depth, e.label.c_str());
  fprintf(stderr, "\"%s\": %zu bytes, %zu TOC entries\n", book.Title().c_str(), book.Size(), book.Toc().size());
  const std::string all = AllText(book);
  if (all.size() != book.Size()) {
    fprintf(stderr, "FAIL: windows give %zu bytes, book has %zu\n", all.size(), book.Size());
    return 2;
  }
  if (FILE* dump = fopen((out + "/text.txt").c_str(), "wb")) {
    fprintf(dump, "%s\n", book.Title().c_str());
    fwrite(all.data(), 1, all.size(), dump);
    fclose(dump);
  }

  TextPage page(ReaderFont(), HeadingFont());
  page.SetStyleFonts(ReaderItalicFont(), ReaderBoldFont(), ReaderBoldItalicFont());
  page.SetImageReader([&book](uint32_t offset, size_t bytes, uint8_t* out) { return book.ReadImage(offset, bytes, out); });
  page.SetHyphenate(book.Hyphenate());
  fprintf(stderr, "hyphenation %s\n", book.Hyphenate() ? "on" : "off");
  size_t start = toc_index >= 0 ? book.Toc().at(toc_index).offset : 0;
  for (int n = 1; n <= 6 && start < book.Size(); ++n) {
    for (auto& row : g_fb) for (auto& p : row) p = 15;
    const size_t next = WindowPage(book, page, start, true);
    char footer[32];
    snprintf(footer, sizeof footer, "%d", n);
    page.DrawLine(footer, 40, 1216 - 36);
    metalio_panel_fill_rect(40, 1216 - 36 - page.Ascender() - 14, 684 - 80, 1, 8);
    char name[300];
    snprintf(name, sizeof name, "%s/page%d.pgm", out.c_str(), n);
    FILE* f = fopen(name, "wb");
    fprintf(f, "P5\n684 1216\n255\n");
    for (auto& row : g_fb) for (auto p : row) fputc(p * 17, f);
    fclose(f);
    fprintf(stderr, "page %d: bytes %zu..%zu\n", n, start, next);
    if (next == start) break;
    start = next;
  }

  if (check) {
    const auto t0 = std::chrono::steady_clock::now();
    PageStyle style;
    size_t a = 0, b = 0, pages = 0;
    while (a < book.Size()) {
      const size_t na = WindowPage(book, page, a, false);
      const size_t nb = page.MeasurePage(all, b, kBox, style);
      ++pages;
      if (na != nb) {
        fprintf(stderr, "FAIL: page %zu at %zu: window gives next %zu, full text %zu\n", pages, a, na, nb);
        return 3;
      }
      if (na <= a) {
        fprintf(stderr, "FAIL: no progress at %zu\n", a);
        return 3;
      }
      a = b = na;
    }
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    fprintf(stderr, "CHECK OK: %zu pages, every break matches the full-text layout (%lld ms)\n", pages,
            static_cast<long long>(ms));
  }
  return 0;
}
