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

#include <algorithm>

#include "epub_text.h"
#include "fonts.h"
#include "highlights.h"
#include "metalio_bsp.h"
#include "Utf8.h"
#include "note_editor.h"
#include "bookmarks.h"
#include "reader_view.h"
#include "settings_view.h"
#include "book_search.h"
#include "clock_view.h"
#include "wifi_view.h"
#include "library_view.h"
#include "thumbnail.h"
#include "sd_fonts.h"
#include "toc_view.h"
#include "dictionary.h"
#include "reading_stats.h"
#include "stats_view.h"
#include "text_page.h"
#include "txt_book.h"
#include "kosync_map.h"
#include "opds.h"
#include "panel_view.h"
#include "md5.h"
#include "net_util.h"
#include "ui.h"
#include "gesture.h"
#include "explore_view.h"
#include "pokemon_view.h"
#include "quick_panel.h"
#include "home_view.h"
#include "files_view.h"
#include "desk_view.h"
#include "desk_service.h"
#include "AgentStats.h"
#include "OpenMeteo.h"
#include <sys/stat.h>

static uint8_t g_fb[1216][684];

static int g_rotation = 0; // as metalio_bsp.cc: 0 portrait, 1 / 3 landscape
extern "C" int metalio_panel_width(void) { return g_rotation % 2 ? 1216 : 684; }
extern "C" int metalio_panel_height(void) { return g_rotation % 2 ? 684 : 1216; }
extern "C" void metalio_panel_set_rotation(int q) { g_rotation = q >= 1 && q <= 3 ? q : 0; }
extern "C" int metalio_panel_rotation(void) { return g_rotation; }
extern "C" void metalio_panel_pixel(int x, int y, uint8_t gray) {
  if (x < 0 || y < 0 || x >= metalio_panel_width() || y >= metalio_panel_height()) return;
  if (g_rotation == 1) {
    const int cx = x;
    x = 683 - y;
    y = cx;
  } else if (g_rotation == 3) {
    const int cx = x;
    x = y;
    y = 1215 - cx;
  } else if (g_rotation == 2) {
    x = 683 - x;
    y = 1215 - y;
  }
  g_fb[y][x] = gray;
}
extern "C" void metalio_panel_fill_rect(int x, int y, int w, int h, uint8_t gray) {
  for (int j = y; j < y + h; ++j)
    for (int i = x; i < x + w; ++i) metalio_panel_pixel(i, j, gray);
}
extern "C" void metalio_panel_clear(void) {
  for (auto& row : g_fb) for (auto& p : row) p = 15;
}
extern "C" int metalio_panel_refresh(metalio_refresh_t) { return 0; }
extern "C" int metalio_panel_refresh_area(metalio_refresh_t, int, int, int, int) { return 0; }

static void WritePgm(const std::string& name) {
  FILE* f = fopen(name.c_str(), "wb");
  fprintf(f, "P5\n684 1216\n255\n");
  for (auto& row : g_fb) for (auto p : row) fputc(p * 17, f);
  fclose(f);
}

// --note: type `keys` on the note editor's keyboard by touching its keys
// ('^' is the capital key, '<' backspace, '#1'..'#3' a suggestion), as a
// finger would.
static std::string NoteTest(const std::string& quote, const char* keys, const std::string& out) {
  NoteEditor editor;
  editor.Open(quote, "");
  bool capital = false; // after '^' the letter keys show (and type) capitals
  for (const char* k = keys; *k; ++k) {
    if (*k == '#' && k[1] >= '1' && k[1] <= '3') {
      int x = 0, y = 0;
      const std::string word = editor.SuggestionAt(*++k - '1', &x, &y);
      fprintf(stderr, "NOTE suggestion %c: \"%s\"\n", *k, word.c_str());
      editor.Touch(x, y);
      continue;
    }
    // Codes of the editor's special keys (note_editor.cc): 1 capital, 2 backspace.
    const auto* u = reinterpret_cast<const unsigned char*>(k);
    uint32_t code = utf8NextCodepoint(&u);
    k = reinterpret_cast<const char*>(u) - 1;
    if (code == '^') code = 1;
    else if (code == '<') code = 2;
    if (capital && code >= 'a' && code <= 'z') code -= 0x20;
    capital = code == 1;
    int x = 0, y = 0;
    int tries = 0; // letters -> ?123 -> =\< -> letters
    while (!editor.KeyCenter(code, &x, &y) && tries++ < 3) {
      editor.NextLayerKeyCenter(&x, &y);
      editor.Touch(x, y);
    }
    if (tries > 3) {
      fprintf(stderr, "NOTE: no key for U+%04X\n", code);
      continue;
    }
    editor.Touch(x, y);
  }
  WritePgm(out + "/page-note.pgm");
  return editor.Text();
}

// "uikit": every part of the interface kit on one screen, to look at.
static void UiKitGallery() {
  using namespace ui;
  metalio_panel_clear();
  SetWifiState("Wi-Fi");
  StatusBar();
  int y = Header("Bộ giao diện", true, "A+");
  static const Icon kIcons[] = {Icon::kToday, Icon::kLibrary, Icon::kExplore, Icon::kSettings, Icon::kStats, Icon::kSearch,
                                Icon::kBack, Icon::kNext, Icon::kWifi, Icon::kSync, Icon::kUsb, Icon::kSleep, Icon::kRead,
                                Icon::kCheck, Icon::kTrash, Icon::kRefresh, Icon::kInfo, Icon::kLight, Icon::kVolume,
                                Icon::kVolumeOff, Icon::kPlay, Icon::kPause, Icon::kSkip, Icon::kStop, Icon::kCalendar,
                                Icon::kComputer, Icon::kTimer, Icon::kSun, Icon::kPartly, Icon::kCloud, Icon::kRain,
                                Icon::kStorm, Icon::kSnow, Icon::kFog, Icon::kGlobe, Icon::kSend, Icon::kBookmark};
  int i = 0;
  for (Icon ic : kIcons) {
    DrawIcon(ic, kPad + (i % 10) * 62, y + 16 + (i / 10) * 62, 44);
    ++i;
  }
  y += 16 + 4 * 62 + 8;
  y = Section("ĐIỀU KHIỂN", y);
  Toggle(kPad, y + 16, true);
  Toggle(kPad + 100, y + 16, false);
  Stepper({kPad + 220, y + 6, 300, 60}, "30 phút");
  y += 80;
  Segmented({kPad, y, kW - 2 * kPad, 60}, {"Đều hai bên", "Trái", "Giữa"}, 0);
  y += 76;
  int x = kPad;
  for (const char* c : {"Tất cả 24", "Đang đọc 5", "Chưa đọc"}) x = Chip(x, y, c, x == kPad).Right() + 12;
  y += 70;
  ProgressBar({kPad, y, 280, 12}, 420);
  ProgressBar({kPad + 320, y - 6, 280, 26}, 550, true);
  y += 40;
  ValueRow(y, 90, "Chân trang", "góc dưới bên trái", "% sách");
  y += 100;
  Text(UiSize::kCaption, "Chữ chú thích 10", kPad, y);
  Text(UiSize::kSmall, "Chữ nhỏ 12", kPad + 220, y);
  Text(UiSize::kBodyBold, "Đậm 14", kPad + 420, y);
  y += 60;
  Text(UiSize::kDigits, "08:42 24°", kPad, y + 50);
  RoundFrame({kPad + 380, y - 10, 260, 90}, 18, 3, kBlack);
  TextMiddle(UiSize::kLargeBold, "Thẻ bo", {kPad + 380, y - 10, 260, 90}, true);
  PageFooter(1, 4, true);
  TabBar(Tab::kLibrary);
}

static SettingsView settings_view; // kept between steps (its level and page)

// --reader: ReaderView as on the device (menu, layout settings, jumps).
static int ReaderTest(const TxtBook& book, const char* steps, const std::string& out) {
  SdFonts::Get().Scan(); // <outdir>/fonts
  ReaderView reader;
  Bookmarks bookmarks;
  bookmarks.Load(book.Path(), &book);
  reader.SetBookmarks(&bookmarks);
  reader.SetSyncEnabled(!book.Spine().empty());
  reader.Open(&book);
  reader.Show(METALIO_REFRESH_GRAY);
  int n = 0;
  std::string all = steps;
  size_t pos = 0;
  while (pos <= all.size()) {
    size_t end = all.find(';', pos);
    if (end == std::string::npos) end = all.size();
    const std::string step = all.substr(pos, end - pos);
    pos = end + 1;
    if (step.empty()) continue;
    int x = 0, y = 0;
    if (step == "menu") reader.OpenMenu();
    else if (step == "close") reader.CloseMenu();
    else if (step == "next") reader.Turn(1);
    else if (step == "prev") reader.Turn(-1);
    else if (step == "mark") reader.ToggleBookmark();
    else if (step.rfind("cycle ", 0) == 0) { // a setting's next choice, then the page again
      const Setting which = static_cast<Setting>(atoi(step.c_str() + 6));
      Settings::Get().Cycle(which);
      fprintf(stderr, "READER: %s = %s\n", Settings::Get().Label(which), Settings::Get().ValueText(which));
      reader.SetLayout(Settings::Get().Layout());
      reader.Show(METALIO_REFRESH_GRAY);
    } else if (step == "sleep") {
      reader.ShowSleepScreen("Hôm nay đọc 25 phút");
    } else if (step.rfind("define ", 0) == 0) {
      Dictionary dict;
      dict.Scan();
      Dictionary::Result r;
      const std::string word = step.substr(7);
      if (dict.Lookup(word, &r)) reader.ShowDefinition(r.headword + "  ·  " + r.dictionary, r.text, true, false);
      else reader.ShowDefinition(word, "Không có trong từ điển.", false, false);
    } else if (step.rfind("search ", 0) == 0) {
      static std::vector<TocEntry> rows;
      rows = SearchBook(book, step.substr(7));
      fprintf(stderr, "READER: %zu place(s)\n", rows.size());
      for (size_t i = 0; i < rows.size() && i < 5; ++i) fprintf(stderr, "  %zu %s\n", rows[i].offset, rows[i].label.c_str());
      static TocView list;
      list.Open(&rows, reader.Position(), "‹ Kết quả", "Tìm lại ›", "Không tìm thấy trong sách.");
      if (!rows.empty()) reader.JumpToParagraphOf(rows[0].offset);
    } else if (step == "thumb") {
      const Thumbnail t = reader.MakeThumbnail(150, 212);
      fprintf(stderr, "READER: thumbnail %dx%d %s\n", t.w, t.h, t.w > 0 && t.Save(book.Path()) ? "saved" : "none");
    } else if (step == "wifi") {
      WifiView view;
      view.ShowList(Wifi::Get().Scan(), "Đã nối: Nha Minh 5G · 192.168.1.23");
    } else if (step == "transfer") {
      WifiView view;
      view.ShowTransfer("Nha Minh 5G", "http://192.168.1.23", {"Atomic Habits.epub", "Truyện Kiều.txt"}, 3500000);
    } else if (step == "kosync") {
      PanelView view;
      view.Show("Đồng bộ KOReader", "Đã đăng nhập.",
                {{"Máy chủ", "https://sync.koreader.rocks"}, {"Tên đăng nhập", "minhanh"}, {"Mật khẩu", "••••••••"}},
                "Đồng bộ vị trí đọc sách EPUB với KOReader (điện thoại, Kobo, máy tính…) qua máy chủ KOSync. "
                "Trong KOReader dùng cùng máy chủ và tài khoản (Công cụ › Đồng bộ tiến trình).\n"
                "Khi đọc: mở menu, chạm biểu tượng hai mũi tên cạnh kính lúp.",
                {"Đăng nhập", "Tạo tài khoản"});
    } else if (step == "syncchoice") {
      const size_t there = KoOffsetOf(book, KoXPointer(book, book.Size() / 2), 0.5);
      fprintf(stderr, "READER: half way %s\n", KoXPointer(book, book.Size() / 2).c_str());
      PanelView view;
      view.Show("Đồng bộ vị trí", "Máy chủ giữ một chỗ khác trong sách này.",
                {{"Máy kia (KOReader) · 27/11 22:41", "50.2% · " + std::to_string(there)},
                 {"Đang đọc ở đây", "12.0% · Chương 3"}},
                "", {"Đến chỗ đó", "Gửi chỗ này"});
    } else if (step.rfind("opds ", 0) == 0) { // a feed file: its list as the device shows it
      std::string xml;
      if (FILE* f = fopen(step.substr(5).c_str(), "rb")) {
        char buf[4096];
        size_t got;
        while ((got = fread(buf, 1, sizeof(buf), f)) > 0) xml.append(buf, got);
        fclose(f);
      }
      static OpdsFeed feed;
      if (!ParseOpds(xml, "https://m.gutenberg.org/ebooks.opds/", &feed)) fprintf(stderr, "READER: not a feed\n");
      static std::vector<TocEntry> rows;
      rows.clear();
      for (size_t i = 0; i < feed.entries.size(); ++i) {
        const OpdsEntry& e = feed.entries[i];
        const std::string& by = !e.author.empty() ? e.author : e.summary;
        rows.push_back({i + 1, 0, e.title + (by.empty() || by.size() >= 60 ? "" : " · " + by)});
      }
      if (!feed.next.empty()) rows.push_back({feed.entries.size() + 1, 0, "Xem tiếp ›"});
      static std::string title;
      title = "‹ " + feed.title;
      static TocView list;
      list.Open(&rows, 0, title.c_str(), feed.search.empty() ? "" : "Tìm ›", "Danh mục trống.");
    } else if (step == "opdsbook") {
      PanelView view;
      view.Show("Pride and Prejudice", "Đã tải về thư mục books.", {{"Tác giả", "Austen, Jane"}, {"Định dạng", "EPUB"}},
                "Pride and Prejudice follows the turbulent relationship between Elizabeth Bennet, the daughter of a "
                "country gentleman, and Fitzwilliam Darcy, a rich aristocratic landowner. They must overcome the "
                "titular sins of pride and prejudice in order to fall in love and marry.",
                {"Đọc ngay", "Tải lại"});
    } else if (step == "library" || step == "libhold" || step == "liblist" || step == "libsearch") {
      // The first book of <outdir>/sd as the last one read.
      static LibraryView library;
      library.Scan(true);
      if (const std::string* first = library.Hit(-1, -1); first == nullptr) {
        library.Show(); // places the cells
      }
      const std::string* book = library.LastBook().empty() ? library.Hit(ui::kPad + 10, 300) : &library.LastBook();
      if (book) library.SetLastBook(*book, "Chương 3: Sức mạnh của thói quen nhỏ");
      library.SetTodayLine("Hôm nay 25/30 phút · chuỗi 6 ngày");
      if (step == "liblist") Settings::Get().Cycle(Setting::kLibraryView);
      if (step == "libsearch") library.SetQuery("de men"); // no marks: finds "Dế Mèn Phiêu Lưu Ký"
      library.Show();
      if (step == "libhold" && book) library.ShowHold(*book, true);
    } else if (step == "stats") {
      ReadingStats stats;
      stats.Load();
      StatsView view;
      view.Show(stats);
    } else if (step == "clock") {
      ClockView clock;
      clock.Open();
    } else if (step == "settings") {
      settings_view.SetStatus({"Nha Minh 5G", "mickbo", "2 thư viện", "08:42 28/11", "Hà Nội", "192.168.1.20"});
      settings_view.ShowTop();
    } else if (sscanf(step.c_str(), "stap %d,%d", &x, &y) == 2) { // a tap on the settings
      const SettingsView::Event e = settings_view.Touch(x, y, Gesture::kTap);
      fprintf(stderr, "SETTINGS tap %d,%d: event %d, changed %d\n", x, y, static_cast<int>(e),
              static_cast<int>(settings_view.Changed()));
    } else if (step == "sswipe") {
      settings_view.Touch(400, 600, Gesture::kSwipeLeft);
    } else if (step == "sback") {
      settings_view.Back();
    } else if (step.rfind("desk", 0) == 0) {
      // Desk with a forecast in the cache folder and made-up PC numbers.
      static DeskView desk_view;
      static bool loaded = false;
      if (!loaded) {
        loaded = true;
        FILE* f = fopen((out + "/cache/desk-forecast.json").c_str(), "w");
        fprintf(f, "%lu 78 24\n", static_cast<unsigned long>(time(nullptr)));
        fputs(R"({"current":{"time":"2026-11-28T08:00","temperature_2m":23.6,"weather_code":2,"is_day":1},)"
              R"("hourly":{"time":["2026-11-28T08:00"],"weather_code":[2,2,1,1,0,3,3,61,61,63,3,3],)"
              R"("temperature_2m":[23.6,24,25,26,26,25,24,23,22,21,21,20]},)"
              R"("daily":{"temperature_2m_max":[26.2],"temperature_2m_min":[19.1]}})", f);
        fclose(f);
        DeskService::Get().Load();
        const char* pc = R"({"v":1,"host":"PC-VANPHONG","cpu":23,"ram":[19.5,32],"disks":[["C:",412,1000]],)"
                         R"("net":[2400000,180000],"uptime":274000,"claude":{"session":[34,1795183200],"week":[58,1795417200]}})";
        desk::AgentStats s;
        desk::parseAgentStats(pc, strlen(pc), static_cast<uint32_t>(time(nullptr)), s);
        DeskService::Get().SetPc(s);
      }
      DeskView::Data d;
      d.book_title = "Atomic Habits";
      d.progress = 420;
      d.today_sec = 25 * 60;
      d.goal_sec = 30 * 60;
      d.tasks = {{false, "Họp 14:00", 0}, {true, "Đi chợ", 1}, {false, "Đọc 30 phút", 2}};
      int rotation = 0;
      if (step == "deskmonth") desk_view.SetPage(DeskView::Page::kMonth);
      else if (step == "deskpc") desk_view.SetPage(DeskView::Page::kPc);
      else if (step == "deskpomo") desk_view.SetPage(DeskView::Page::kPomodoro);
      else if (step == "deskland") rotation = 1;
      else desk_view.SetPage(DeskView::Page::kMain);
      if (step == "deskpomo") DeskService::Get().Pomodoro().toggle(DeskService::Seconds() - 7 * 60);
      desk_view.Show(d, rotation);
    } else if (step == "files" || step == "fileshold") {
      static FilesView files;
      mkdir((out + "/sd/fonts").c_str(), 0775);
      mkdir((out + "/sd/update").c_str(), 0775);
      if (FILE* f = fopen((out + "/sd/inkdesk-0.2.99.bin").c_str(), "w")) { fputs("x", f); fclose(f); }
      files.Open("/");
      if (step == "fileshold") files.Touch(100, 300, Gesture::kLongPress);
    } else if (step == "transferap") {
      WifiView view;
      view.ShowTransfer("inkdesk-1A2B", "http://192.168.4.1", {"/books/Atomic Habits.epub"}, 1900000, "48203915");
    } else if (step == "wifiap") {
      WifiView view;
      view.ShowList(Wifi::Get().Scan(), "Chọn mạng cho: Truyền tệp qua Wi-Fi (Không thấy mạng đã lưu nào ở đây.)", true);
    } else if (step == "explore") {
      ExploreView view;
      view.Show("Đã đăng nhập: mickbo", "Hôm nay 25 phút · chuỗi 6 ngày", "Charmander · cấp 7");
    } else if (step == "pokemonchoose" || step == "pokemonpick") {
      PokemonView view;
      view.ShowChoose(step == "pokemonpick" ? 3 : -1);
    } else if (step == "pokemongender") {
      PokemonView view;
      view.ShowGender(4);
    } else if (step == "pokemonnick") {
      PokemonView view;
      view.ShowNickAsk(4, pokemon::Gender::Male);
    } else if (step == "pokemontrainer") {
      PokemonView view;
      PokemonView::Hub h;
      h.leader.recordId = 1;
      h.leader.speciesId = 4;
      h.leader.caughtLevel = 5;
      h.leader.totalXp = pokemon::xpRequired(7) + 11;
      const char nick[] = "Charmander";
      std::copy(nick, nick + sizeof(nick), h.leader.nickname.begin());
      h.hp = 14;
      h.max_hp = 24;
      h.lifetime_minutes = 190;
      h.banner = "Pokémon hoang dã xuất hiện!";
      h.badges = 2;
      h.menu = {"Đội hình", "Pokédex", "Hộp PC", "Túi đồ", "Thách đấu và huy hiệu"};
      view.ShowHub(h);
    } else if (step == "quick" || step == "quickoff") {
      reader.Show(METALIO_REFRESH_GRAY); // the page under the panel
      QuickPanel panel;
      QuickPanel::State s;
      s.light_on = step == "quick";
      s.level = 55;
      s.warmth = 70;
      s.wifi_on = step == "quick";
      s.wifi_note = "Nha Minh 5G · 192.168.1.23";
      panel.Show(s);
    } else if (step == "home" || step == "homeempty") {
      HomeView view;
      HomeView::Data d;
      if (step == "home") {
        d.weather_valid = true;
        const char* json = R"({"current":{"time":"2026-11-28T08:00","temperature_2m":23.6,"weather_code":2,"is_day":1},)"
                           R"("hourly":{"time":["2026-11-28T08:00"],"weather_code":[2],"temperature_2m":[23.6]},)"
                           R"("daily":{"temperature_2m_max":[26.2],"temperature_2m_min":[19.1]}})";
        desk::parseForecast(json, strlen(json), 0, d.weather);
        d.place = "Hà Nội";
        d.book_title = "Atomic Habits – Thay đổi tí hon, hiệu quả bất ngờ";
        d.book_path = "x";
        d.chapter = "Chương 3: Hệ thống quan trọng hơn mục tiêu";
        d.progress = 420;
        d.today_sec = 25 * 60;
        d.goal_sec = 30 * 60;
        d.streak = 6;
        const uint32_t week[7] = {1200, 2250, 1650, 3000, 600, 1950, 1500};
        std::copy(week, week + 7, d.week_sec);
        mkdir((out + "/notes").c_str(), 0775);
        FILE* f = fopen((out + "/notes/Việc cần làm.md").c_str(), "w");
        fputs("# Việc cần làm\n- [x] Gửi báo cáo tuần\n- [ ] Họp 14:00\n- [x] Đi chợ\n- [ ] Đọc 30 phút\n- [ ] Gọi cho mẹ\n", f);
        fclose(f);
        f = fopen((out + "/notes/Từ vựng.md").c_str(), "w");
        fputs("- **habit**: (n) thói quen; điều làm thường xuyên _(Atomic Habits)_\n", f);
        fclose(f);
      } else {
        remove((out + "/notes/Việc cần làm.md").c_str());
        remove((out + "/notes/Từ vựng.md").c_str());
      }
      view.Show(d);
    } else if (int d = 0, c = 0, sm = 1; sscanf(step.c_str(), "tone %d,%d,%d", &d, &c, &sm) == 3) {
      reader.SetTone(d, c, sm != 0); // the page again with this tone
      reader.Show(METALIO_REFRESH_GRAY);
    } else if (step == "uikit") {
      UiKitGallery();
    }
    else if (sscanf(step.c_str(), "%d,%d", &x, &y) == 2) {
      const ReaderView::MenuResult r = reader.MenuTouch(x, y);
      if (r == ReaderView::MenuResult::OpenToc) fprintf(stderr, "READER: table of contents asked\n");
    } else {
      fprintf(stderr, "READER: unknown step \"%s\"\n", step.c_str());
      return 6;
    }
    char name[32];
    snprintf(name, sizeof(name), "/page-r%d.pgm", ++n);
    WritePgm(out + name);
    fprintf(stderr, "READER step %d \"%s\": page at byte %zu\n", n, step.c_str(), reader.Position());
  }
  return 0;
}

static const TextBox kBox = {40, 48, 684 - 80, 1216 - 48 - 90};
static constexpr size_t kAhead = 16 * 1024; // as in reader_view.cc

static const Highlights* g_highlights = nullptr; // drawn like ReaderView does (--hl)

// One page through the window, as ReaderView::Show does; returns the next start.
static size_t WindowPage(const TxtBook& book, TextPage& page, size_t start, bool draw) {
  size_t base = 0;
  const std::string& text = book.Window(start, start + kAhead, &base);
  if (start < base || start - base > text.size()) {
    fprintf(stderr, "window %zu+%zu does not cover %zu\n", base, text.size(), start);
    exit(2);
  }
  if (g_highlights) {
    std::vector<TextPage::Mark> marks;
    for (const Highlight& h : g_highlights->Items()) {
      if (h.found && h.end > base && h.begin < base + text.size())
        marks.push_back({std::max(h.begin, base) - base, std::min(h.end, base + text.size()) - base, 13});
    }
    page.SetMarks(std::move(marks));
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

// --hl: highlight words of the first page through Highlights, as a long
// press would, then check saving, merging, reloading, finding a moved quote
// again and removing. Leaves the highlights in `out` for drawing.
static bool HighlightTest(const std::string& path, const TxtBook& book, TextPage& page, size_t start, Highlights* out) {
  // The first page with enough words (EPUBs often start with a cover).
  size_t base = 0;
  for (int i = 0; i < 10 && start < book.Size(); ++i) {
    for (auto& row : g_fb) for (auto& p : row) p = 15;
    book.Window(start, start + kAhead, &base);
    const size_t next = WindowPage(book, page, start, true); // fills the word boxes
    if (page.WordHits().size() >= 30 || next <= start) break;
    start = next;
  }
  const auto words = page.WordHits();
  if (words.size() < 30) {
    fprintf(stderr, "HL: first page too short (%zu words)\n", words.size());
    return false;
  }
  auto fail = [](const char* what) {
    fprintf(stderr, "HL FAIL: %s\n", what);
    return false;
  };
  Highlights h;
  h.Load(path, &book);
  while (!h.Items().empty()) h.RemoveOverlapping(0, book.Size()); // from an earlier run
  if (!h.Add(base + words[3].begin, base + words[9].end)) return fail("add 1");
  if (!h.Add(base + words[20].begin, base + words[22].end)) return fail("add 2");
  if (!h.Add(base + words[8].begin, base + words[12].end)) return fail("add 3 (merge)");
  if (h.Items().size() != 2) return fail("overlapping highlights were not merged");
  if (h.Items()[0].begin != base + words[3].begin || h.Items()[0].end != base + words[12].end)
    return fail("merged range");
  for (const Highlight& x : h.Items()) fprintf(stderr, "HL %zu..%zu \"%s\"\n", x.begin, x.end, x.quote.c_str());

  Highlights again;
  again.Load(path, &book);
  if (again.Items().size() != 2) return fail("reload count");
  for (size_t i = 0; i < 2; ++i) {
    const Highlight &a = h.Items()[i], &b = again.Items()[i];
    if (a.begin != b.begin || a.end != b.end || a.quote != b.quote || !b.found) return fail("reload differs");
  }

  // A moved text: shift the saved offsets and let Load find the quotes again.
  const std::string file = std::string(BookCacheDir()) + "/" + BookKey(path) + ".hl";
  {
    FILE* f = fopen(file.c_str(), "rb");
    std::string all;
    char buf[4096];
    for (size_t n; f && (n = fread(buf, 1, sizeof buf, f)) > 0;) all.append(buf, n);
    if (f) fclose(f);
    std::string shifted;
    size_t pos = 0;
    for (int line = 0; pos < all.size(); ++line) {
      size_t nl = all.find('\n', pos);
      std::string l = all.substr(pos, nl - pos);
      pos = nl + 1;
      if (line > 0) {
        unsigned b, e;
        char* rest = nullptr;
        b = strtoul(l.c_str(), &rest, 10);
        e = strtoul(rest + 1, &rest, 10);
        l = std::to_string(b + 7) + "\t" + std::to_string(e + 7) + rest;
      }
      shifted += l + "\n";
    }
    f = fopen(file.c_str(), "wb");
    fwrite(shifted.data(), 1, shifted.size(), f);
    fclose(f);
  }
  Highlights moved;
  moved.Load(path, &book);
  for (size_t i = 0; i < 2; ++i) {
    // Found again at the same text; a style mark right before the quote may be left out.
    const Highlight &a = h.Items()[i], &b = moved.Items()[i];
    if (b.begin < a.begin || b.begin > a.begin + 6 || a.end != b.end || !b.found || a.quote != b.quote) {
      fprintf(stderr, "HL want %zu..%zu got %zu..%zu found=%d\n", a.begin, a.end, b.begin, b.end, b.found);
      return fail("moved quote not found again");
    }
  }

  if (moved.RemoveOverlapping(base + words[21].begin, base + words[21].end) != 1 || moved.Items().size() != 1)
    return fail("remove");
  if (!moved.Add(base + words[20].begin, base + words[22].end)) return fail("add again");
  fprintf(stderr, "HL OK: add, merge, reload, moved text, remove; export %s\n", moved.ExportPath().c_str());
  out->Load(path, &book);
  return out->Items().size() == 2;
}

// --hl also: bookmarks are found again by their first words when the text
// moved (the saved offsets shifted, as a newer cache version would).
static bool BookmarkTest(const std::string& path, const TxtBook& book) {
  auto fail = [](const char* what) {
    fprintf(stderr, "BM FAIL: %s\n", what);
    return false;
  };
  Bookmarks bm;
  bm.Load(path, &book);
  if (!bm.Items().empty()) bm.Toggle(0, book.Size()); // from an earlier run: removes them all
  std::vector<size_t> want;
  for (size_t k : {size_t{3}, size_t{12}, size_t{40}}) {
    const size_t at = book.AfterBreaks(0, k);
    if (at >= book.Size() || (!want.empty() && at <= want.back())) continue;
    bm.Toggle(at, at + 1);
    want.push_back(at);
  }
  if (want.empty() || bm.Items().size() != want.size()) return fail("add");
  const std::string file = std::string(BookCacheDir()) + "/" + BookKey(path) + ".bm";
  auto rewrite = [&](long shift, const char* extra) {
    FILE* f = fopen(file.c_str(), "rb");
    std::string all, out;
    char buf[4096];
    for (size_t n; f && (n = fread(buf, 1, sizeof buf, f)) > 0;) all.append(buf, n);
    if (f) fclose(f);
    size_t pos = 0;
    for (int line = 0; pos < all.size(); ++line) {
      const size_t nl = all.find('\n', pos);
      std::string l = all.substr(pos, nl - pos);
      pos = nl + 1;
      if (line > 0) {
        char* rest = nullptr;
        const long off = strtol(l.c_str(), &rest, 10);
        l = std::to_string(off + shift) + rest;
      }
      out += l + "\n";
    }
    out += extra;
    f = fopen(file.c_str(), "wb");
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
  };
  for (long shift : {7L, -5L, 3000L}) {
    rewrite(shift, "");
    Bookmarks moved;
    moved.Load(path, &book);
    if (moved.Items().size() != want.size()) return fail("reload count");
    for (size_t i = 0; i < want.size(); ++i) {
      const Bookmark& b = moved.Items()[i];
      if (b.offset != want[i] || b.snippet != bm.Items()[i].snippet) {
        fprintf(stderr, "BM shift %ld: want %zu got %zu \"%s\"\n", shift, want[i], b.offset, b.snippet.c_str());
        return fail("moved bookmark not found again");
      }
    }
  }
  // Words no longer in the text: the bookmark is kept where it was.
  rewrite(0, "123\t1700000000\tzzqx words that are not in the book\n");
  Bookmarks lost;
  lost.Load(path, &book);
  if (lost.Items().size() != want.size() + 1) return fail("lost bookmark dropped");
  lost.Toggle(123, 124);
  fprintf(stderr, "BM OK: %zu bookmarks found again after shifts\n", want.size());
  return true;
}

// KOSync: the partial MD5, JSON and URL helpers, and every spine document's
// paragraphs through an XPointer and back (the walker must count paragraphs
// as the conversion does).
static int KosyncCheck(const std::string& path, const TxtBook& book) {
  int bad = 0;
  auto expect = [&](const std::string& got, const std::string& want, const char* what) {
    if (got != want) {
      fprintf(stderr, "FAIL %s: \"%s\" (want \"%s\")\n", what, got.c_str(), want.c_str());
      ++bad;
    }
  };
  expect(Md5::Hex(""), "d41d8cd98f00b204e9800998ecf8427e", "md5 empty");
  expect(Md5::Hex("The quick brown fox jumps over the lazy dog"), "9e107d9d372bb6826bd81d3542a419d6", "md5 fox");
  expect(Md5::Hex(std::string(1000, 'a')), "cabe45dcc9ae5b66ba86600cca6b8ba8", "md5 1000a");
  const std::string json = "{\"percentage\": 0.4321, \"progress\":\"/body/DocFragment[3]/body/p[2]\", "
                           "\"device\":\"Kobo \\\"Libra\\\" \\u0110\\u1ecdc\", \"timestamp\":\"1700000000\"}";
  expect(JsonString(json, "progress"), "/body/DocFragment[3]/body/p[2]", "json string");
  expect(JsonString(json, "device"), "Kobo \"Libra\" Đọc", "json escapes");
  if (JsonNumber(json, "percentage") != 0.4321 || JsonNumber(json, "timestamp") != 1700000000) {
    fprintf(stderr, "FAIL json number\n");
    ++bad;
  }
  expect(JsonQuote("a\"b\\c\n"), "\"a\\\"b\\\\c\\u000a\"", "json quote");
  expect(ResolveUrl("https://m.gutenberg.org/ebooks.opds/", "/ebooks/1342.epub3.images"),
         "https://m.gutenberg.org/ebooks/1342.epub3.images", "url absolute path");
  expect(ResolveUrl("https://a.org/opds/root.xml?x=1", "new.xml"), "https://a.org/opds/new.xml", "url relative");
  expect(ResolveUrl("https://a.org/opds/sub/root.xml", "../b/c.xml"), "https://a.org/opds/b/c.xml", "url dotdot");
  expect(ResolveUrl("https://a.org/opds/root.xml", "?page=2"), "https://a.org/opds/root.xml?page=2", "url query");
  expect(ResolveUrl("https://a.org/x", "http://b.org/y"), "http://b.org/y", "url other host");
  expect(Base64("user:pass"), "dXNlcjpwYXNz", "base64");
  expect(Base64("ab"), "YWI=", "base64 pad");
  expect(UrlEncode("chí phèo & co"), "ch%C3%AD%20ph%C3%A8o%20%26%20co", "url encode");
  fprintf(stderr, "document id %s\n", KoDocumentId(path).c_str());
  const auto& spine = book.Spine();
  int docs = 0, counted = 0, tried = 0, exact = 0;
  for (size_t i = 0; i < spine.size(); ++i) {
    const size_t start = spine[i].first, end = i + 1 < spine.size() ? spine[i + 1].first : book.Size();
    if (end <= start) continue;
    ++docs;
    const size_t lines = book.CountBreaks(start, end);
    const size_t paras = lines > 0 ? lines - 1 : 0; // the chapter ends with a blank line
    ++counted;
    for (size_t k : {size_t{0}, paras / 3, paras / 2, paras > 0 ? paras - 1 : 0}) {
      const size_t at = book.AfterBreaks(start, k);
      const std::string xp = KoXPointer(book, at);
      bool ok = false;
      const size_t back = KoOffsetOf(book, xp, 0, &ok);
      ++tried;
      // Back at the same paragraph, or past space-only ones (KOReader does not see those).
      bool same = ok && back >= at && KoXPointer(book, back) == xp;
      if (same && back > at) {
        size_t base = 0;
        const std::string& w = book.Window(at, back, &base);
        for (size_t q = at; q < back && same; ++q) same = q >= base && q - base < w.size() && strchr(" \n!", w[q - base]);
      }
      // Space-only paragraphs at a document's end: the last visible one before them.
      if (!same && ok && back < at && KoXPointer(book, back) == xp) same = true;
      if (same) ++exact;
      else fprintf(stderr, "doc %zu paragraph %zu at %zu: %s -> %zu\n", i + 1, k, at, xp.c_str(), back);
    }
    if (i == 2) fprintf(stderr, "e.g. %s\n", KoXPointer(book, book.AfterBreaks(start, paras / 2)).c_str());
  }
  fprintf(stderr, "KOSYNC: %d/%d documents counted alike, %d/%d positions back exactly, %d helper failures\n", counted,
          docs, exact, tried, bad);
  return bad == 0 && counted == docs && exact == tried ? 0 : 3;
}

int main(int argc, char** argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s <book> <outdir> [toc-index] [--check]\n", argv[0]);
    return 1;
  }
  const std::string path = argv[1], out = argv[2];
  bool check = false, hl = false, kosync = false;
  const char* note_keys = nullptr;
  const char* reader_steps = nullptr;
  int toc_index = -1;
  for (int i = 3; i < argc; ++i) {
    if (strcmp(argv[i], "--check") == 0) check = true;
    else if (strcmp(argv[i], "--hl") == 0) hl = true;
    else if (strcmp(argv[i], "--kosync") == 0) kosync = true;
    else if (strcmp(argv[i], "--note") == 0 && i + 1 < argc) note_keys = argv[++i];
    else if (strcmp(argv[i], "--reader") == 0 && i + 1 < argc) reader_steps = argv[++i];
    else toc_index = atoi(argv[i]);
  }
  TxtBook book;
  if (!book.Open(path)) return 1;
  for (const TocEntry& e : book.Toc()) fprintf(stderr, "toc %zu depth %d: %s\n", e.offset, e.depth, e.label.c_str());
  fprintf(stderr, "\"%s\": %zu bytes, %zu TOC entries\n", book.Title().c_str(), book.Size(), book.Toc().size());
  if (kosync) return KosyncCheck(path, book);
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

  if (reader_steps) return ReaderTest(book, reader_steps, out);

  TextPage page(ReaderFont(), HeadingFont());
  page.SetStyleFonts(ReaderItalicFont(), ReaderBoldFont(), ReaderBoldItalicFont());
  page.SetImageReader([&book](uint32_t offset, size_t bytes, uint8_t* out) { return book.ReadImage(offset, bytes, out); });
  page.SetHyphenate(book.Hyphenate());
  fprintf(stderr, "hyphenation %s\n", book.Hyphenate() ? "on" : "off");
  size_t start = toc_index >= 0 ? book.Toc().at(toc_index).offset : 0;
  Highlights highlights;
  if (hl && !HighlightTest(path, book, page, start, &highlights)) return 4;
  if (hl && !BookmarkTest(path, book)) return 4;
  if (hl) g_highlights = &highlights;
  if (note_keys) {
    const std::string quote = hl && !highlights.Items().empty() ? highlights.Items()[0].quote : book.Title();
    const std::string typed = NoteTest(quote, note_keys, out);
    fprintf(stderr, "NOTE typed: \"%s\"\n", typed.c_str());
    if (hl && !highlights.Items().empty() && !highlights.SetNote(highlights.Items()[0].begin, typed)) {
      fprintf(stderr, "NOTE FAIL: not saved\n");
      return 5;
    }
  }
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
