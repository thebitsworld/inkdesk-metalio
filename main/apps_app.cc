#include "apps_app.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "metalio_bsp.h"

using namespace ui;

namespace {

constexpr int kRowH = 124;
constexpr int kRowsPerPage = 7;
constexpr uint32_t kUpdateMs = 50; // on_update this often at most
constexpr uint32_t kPolishMs = 2000; // game-speed updates get a GL16 pass after the picture stands this long

// A 32 x 32 icon.raw at `size` px (2 px a dot at 64).
void DrawAppIcon(const lua_apps::App& a, int x, int y, int size) {
    if (!a.has_icon) {
        DrawIcon(Icon::kApps, x + size / 8, y + size / 8, size * 3 / 4);
        return;
    }
    const int k = size / 32;
    for (int r = 0; r < 32; ++r) {
        for (int c = 0; c < 32; ++c) {
            if (((a.icon[r * 4 + c / 8] >> (7 - c % 8)) & 1) == 0) Fill({x + c * k, y + r * k, k, k}, kBlack);
        }
    }
}

const char* FitLabel(LuaCanvas::Fit f) {
    switch (f) {
    case LuaCanvas::Fit::kCenter: return "Giữa";
    case LuaCanvas::Fit::kNative: return "Toàn màn";
    default: return "Phóng to";
    }
}

// A filled (primary) or framed button with a label in the middle.
void Button(const Rect& r, const std::string& label, bool primary) {
    if (primary) {
        RoundFill(r, 16, kBlack);
        TextMiddle(UiSize::kBodyBold, label, r, true, kWhite, kBlack);
    } else {
        RoundFrame(r, 16, 3, kBlack);
        TextMiddle(UiSize::kBodyBold, label, r, true);
    }
}

uint32_t Random32() {
    return (static_cast<uint32_t>(std::rand()) << 16) ^ static_cast<uint32_t>(std::rand());
}

} // namespace

AppsApp::AppsApp(Host& host) : host_(host) {}

AppsApp::~AppsApp() { Close(); }

void AppsApp::Close() {
    if (runner_) Stop(false);
    screen_ = Screen::kList;
    metalio_panel_set_rotation(0);
    if (link_) {
        link_->Close();
        link_->Poll(host_.AppsMillis()); // the radio off
    }
}

bool AppsApp::KeepAwake() const {
    if (!runner_) return false;
    const bool linked = link_ && link_->state() != peer_link::PeerLink::State::kOff &&
                        link_->state() != peer_link::PeerLink::State::kLost;
    return runner_->PreventSleep() || running_.prevent_sleep || linked;
}

// ---- The list --------------------------------------------------------------------------

void AppsApp::Open() {
    apps_ = lua_apps::Scan();
    page_ = 0;
    ShowList();
}

void AppsApp::ShowList() {
    screen_ = Screen::kList;
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    const int pages = std::max(1, static_cast<int>((apps_.size() + kRowsPerPage - 1) / kRowsPerPage));
    page_ = std::clamp(page_, 0, pages - 1);
    int y = Header("Ứng dụng", true) + 8;
    // "Cửa hàng" at the right of the title: more apps over Wi-Fi.
    store_btn_ = {kW - kPad - 190, kStatusH + 20, 190, 56};
    RoundFrame(store_btn_, 28, 3, kBlack);
    TextMiddle(UiSize::kBodyBold, "Cửa hàng", store_btn_, true);
    rows_.clear();
    guide_buttons_.clear();
    if (apps_.empty()) {
        const int x = kPad, w = kW - 2 * kPad;
        int ty = y + 80;
        DrawIcon(Icon::kApps, kW / 2 - 40, ty, 80);
        ty += 150;
        TextCenter(UiSize::kLargeBold, "Chưa có ứng dụng nào", kW / 2, ty);
        ty += 60;
        const std::string help =
            "Chép thư mục của mỗi ứng dụng (có manifest.json và main.lua) vào .inkdesk/apps trên thẻ nhớ, "
            "qua USB hoặc Truyền tệp qua Wi-Fi. Thẻ dùng chung với Xteink: ứng dụng trong .crosspoint/apps "
            "cũng hiện ở đây.";
        for (const std::string& line : Wrap(UiSize::kBody, help, w, 8)) {
            TextCenter(UiSize::kBody, line, kW / 2, ty, kInk2);
            ty += LineHeight(UiSize::kBody) + 4;
        }
        ty += 40;
        store_btn_ = {kPad, ty, w, 96};
        Button(store_btn_, "Tải ứng dụng qua Wi-Fi", true);
        (void)x;
        metalio_panel_refresh(METALIO_REFRESH_FULL);
        return;
    }
    const int first = page_ * kRowsPerPage;
    for (int i = first; i < std::min<int>(first + kRowsPerPage, static_cast<int>(apps_.size())); ++i) {
        const lua_apps::App& a = apps_[i];
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        DrawAppIcon(a, box.x, box.CenterY() - 32, 64);
        const int tx = box.x + 88;
        const int right = box.Right() - (a.guide.empty() ? 8 : 76);
        Text(UiSize::kLargeBold, a.name, tx, box.y + 52, kBlack, kWhite, right - tx);
        std::string note = a.description;
        if (a.link) note = "2 máy · " + note;
        if (a.shared) note = "Xteink · " + note;
        if (!note.empty()) Text(UiSize::kSmall, note, tx, box.y + 92, kInk2, kWhite, right - tx);
        if (!a.guide.empty()) {
            const Rect q{box.Right() - 56, box.CenterY() - 28, 56, 56};
            Ring(q.CenterX(), q.CenterY(), 26, 3, kBlack);
            TextMiddle(UiSize::kLargeBold, "?", q, true);
            guide_buttons_.push_back({q, i});
        }
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back({box, i});
        y += kRowH;
    }
    if (pages > 1) PageFooter(page_, pages, false);
    else TextCenter(UiSize::kCaption, "Giữ một ứng dụng: hướng dẫn, cách hiển thị", kW / 2, kH - 40, kInk3);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void AppsApp::ShowInfo() {
    screen_ = Screen::kInfo;
    const lua_apps::App& a = apps_[selected_];
    metalio_panel_clear();
    StatusBar();
    int y = Header(a.name, true) + 24;
    DrawAppIcon(a, kPad, y, 96);
    const int tx = kPad + 120;
    std::string by = a.author.empty() ? "" : a.author;
    if (!a.version.empty()) by += (by.empty() ? "Phiên bản " : " · ") + a.version;
    Text(UiSize::kBody, by, tx, y + 36, kInk2, kWhite, kW - kPad - tx);
    Text(UiSize::kSmall, a.shared ? "Từ thẻ Xteink (.crosspoint/apps)" : "Trên thẻ (.inkdesk/apps)", tx, y + 76, kInk3,
         kWhite, kW - kPad - tx);
    y += 130;
    for (const std::string& line : Wrap(UiSize::kBody, a.description, kW - 2 * kPad, 8)) {
        Text(UiSize::kBody, line, kPad, y);
        y += LineHeight(UiSize::kBody) + 4;
    }
    if (a.link) {
        y += 12;
        Text(UiSize::kBodyBold, "Chơi được trên hai máy (ESP-NOW)", kPad, y);
        y += LineHeight(UiSize::kBody) + 4;
    }
    y += 30;
    open_btn_ = {kPad, y, kW - 2 * kPad, 88};
    Button(open_btn_, "Mở", true);
    y += 112;
    guide_btn_ = {};
    if (!a.guide.empty()) {
        guide_btn_ = {kPad, y, kW - 2 * kPad, 88};
        Button(guide_btn_, "Hướng dẫn chơi", false);
        y += 112;
    }
    y = Section("CÁCH HIỂN THỊ", y + 10) + 16;
    fit_seg_ = {kPad, y, kW - 2 * kPad, 76};
    Segmented(fit_seg_, {FitLabel(LuaCanvas::Fit::kScale), FitLabel(LuaCanvas::Fit::kCenter), FitLabel(LuaCanvas::Fit::kNative)},
              static_cast<int>(a.fit));
    y += 100;
    const char* note = a.fit == LuaCanvas::Fit::kScale    ? "Màn 480 x 800 của ứng dụng phóng to vừa màn (như trên Xteink)."
                       : a.fit == LuaCanvas::Fit::kCenter ? "Màn 480 x 800 ở giữa, đúng từng điểm ảnh (nhỏ hơn)."
                                                          : "Ứng dụng dùng cả màn 684 x 1216 (ứng dụng phải hỗ trợ).";
    for (const std::string& line : Wrap(UiSize::kSmall, note, kW - 2 * kPad, 3)) {
        Text(UiSize::kSmall, line, kPad, y, kInk2);
        y += LineHeight(UiSize::kSmall);
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- The guide ---------------------------------------------------------------------------

void AppsApp::ShowGuide(Screen back_to) {
    guide_back_ = back_to;
    const lua_apps::App& a = back_to == Screen::kRun ? running_ : apps_[selected_];
    const lua_apps::Guide g = lua_apps::ReadGuide(a.guide);
    guide_title_ = g.title.empty() ? a.name : g.title;
    guide_lines_.clear();
    const int w = kW - 2 * kPad;
    for (const auto& b : g.blocks) {
        const bool head = b.kind == 1;
        const UiSize size = head ? UiSize::kLargeBold : UiSize::kBody;
        const int indent = b.kind >= 2 ? 40 : 0;
        const auto lines = Wrap(size, b.text, w - indent, 40);
        for (size_t i = 0; i < lines.size(); ++i) {
            std::string t = lines[i];
            if (i == 0 && b.kind >= 2) t = "\x01" + b.mark + "\x02" + t; // the mark hangs left of the indent
            guide_lines_.push_back({t, size, indent, i == 0 ? (head ? 28 : 14) : 0});
        }
    }
    // Pages: lines while they fit between the header and the footer.
    guide_pages_.assign(1, 0);
    const int top = kStatusH + kHeaderH + 16, bottom = kH - 100;
    int y = top;
    for (size_t i = 0; i < guide_lines_.size(); ++i) {
        const GuideLine& l = guide_lines_[i];
        const int h = l.gap_before + LineHeight(l.size) + 4;
        if (y + h > bottom && y > top) {
            guide_pages_.push_back(i);
            y = top;
        }
        y += (y == top ? 0 : l.gap_before) + LineHeight(l.size) + 4;
    }
    guide_page_ = 0;
    screen_ = Screen::kGuide;
    if (back_to == Screen::kRun) {
        canvas_.End();
        FastSession(false);
    }
    DrawGuidePage();
}

void AppsApp::DrawGuidePage() {
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    Header(guide_title_, true);
    const int top = kStatusH + kHeaderH + 16;
    int y = top;
    const size_t from = guide_pages_[guide_page_];
    const size_t to = guide_page_ + 1 < static_cast<int>(guide_pages_.size()) ? guide_pages_[guide_page_ + 1] : guide_lines_.size();
    for (size_t i = from; i < to; ++i) {
        const GuideLine& l = guide_lines_[i];
        if (y != top) y += l.gap_before;
        const int baseline = y + Ascender(l.size);
        std::string t = l.text;
        if (!t.empty() && t[0] == '\x01') {
            const size_t e = t.find('\x02');
            Text(UiSize::kBodyBold, t.substr(1, e - 1), kPad + 4, baseline);
            t = t.substr(e + 1);
        }
        Text(l.size, t, kPad + l.indent, baseline);
        y += LineHeight(l.size) + 4;
    }
    if (guide_lines_.empty()) TextCenter(UiSize::kBody, "Hướng dẫn trống.", kW / 2, top + 80, kInk2);
    PageFooter(guide_page_, static_cast<int>(guide_pages_.size()), false, "Chạm phải / trái: trang sau / trước");
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

// ---- Running an app --------------------------------------------------------------------------

bool AppsApp::OpenApp(const std::string& id) {
    if (apps_.empty()) apps_ = lua_apps::Scan();
    for (size_t i = 0; i < apps_.size(); ++i) {
        if (apps_[i].id == id) {
            selected_ = static_cast<int>(i);
            Start(apps_[i]);
            return true;
        }
    }
    return false;
}

void AppsApp::Run(const std::function<void()>& fn) { host_.AppsRun(fn); }

void AppsApp::RunnerHost::Present(LuaRunner::Refresh kind) {
    app.host_.AppsOnMain([&] { app.Present(kind); });
}

void AppsApp::FastSession(bool on) {
    if (on) {
        // Standby ends the session in the BSP: asked again on the next picture.
        if (!metalio_panel_fast_active()) fast_ = metalio_panel_fast_begin() == ESP_OK;
    } else if (fast_) {
        metalio_panel_fast_end();
        fast_ = false;
    }
}

void AppsApp::Present(LuaRunner::Refresh kind) {
    // What changed goes up at game speed (four grays, ~0.15 s, rails kept up by the
    // fast session); once the picture stands still for kPolishMs, Tick redraws every
    // pixel with GL16 (the 16 grays back, no flash). Every 30 a full one, against
    // ghosting; the first frame of an app, a turn and smudge.full_refresh() a clean
    // (flashing) one.
    if (clean_next_) kind = LuaRunner::kRefreshClean;
    clean_next_ = false;
    FastSession(true);
    switch (kind) {
    case LuaRunner::kRefreshClean:
        metalio_panel_refresh(METALIO_REFRESH_CLEAN);
        partials_ = 0;
        polish_due_ = false;
        break;
    case LuaRunner::kRefreshFull:
        metalio_panel_refresh(METALIO_REFRESH_FULL);
        partials_ = 0;
        polish_due_ = false;
        break;
    case LuaRunner::kRefreshFast:
        metalio_panel_refresh_area(METALIO_REFRESH_FAST, 0, 0, metalio_panel_width(), metalio_panel_height());
        ++partials_;
        break;
    default:
        if (++partials_ >= 30) {
            metalio_panel_refresh(METALIO_REFRESH_FULL);
            partials_ = 0;
            polish_due_ = false;
        } else {
            metalio_panel_refresh_area(METALIO_REFRESH_GAME, 0, 0, metalio_panel_width(), metalio_panel_height());
            polish_due_ = true;
        }
        break;
    }
    last_present_ = host_.AppsMillis();
    canvas_.MarkPresented();
}

void AppsApp::Start(const lua_apps::App& app) {
    if (runner_) Stop(false);
    running_ = app;
    error_.clear();
    if (!link_ && host_.AppsRadio()) link_ = std::make_unique<peer_link::PeerLink>(host_.AppsRadio(), Random32);
    screen_ = Screen::kRun;
    canvas_.Begin(app.fit, 0);
    clean_next_ = true;
    partials_ = 0;
    // "Đang mở" while the scripts compile (the first start of an app takes a moment).
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    TextCenter(UiSize::kLargeBold, app.name, kW / 2, kH / 2 - 20);
    TextCenter(UiSize::kBody, "Đang mở…", kW / 2, kH / 2 + 30, kInk2);
    metalio_panel_refresh(METALIO_REFRESH_FAST);
    canvas_.Begin(app.fit, 0);
    runner_ = std::make_unique<LuaRunner>(app, canvas_, runner_host_, link_.get());
    bool ok = false;
    Run([&] { ok = runner_->Start(); });
    if (!ok) {
        ShowError(runner_->Error());
        return;
    }
    last_update_ = host_.AppsMillis();
    Settle();
    if (screen_ == Screen::kRun && runner_) RunDraw(true);
}

void AppsApp::Stop(bool to_list) {
    if (runner_) {
        Run([&] { runner_->Exit(); });
        runner_.reset();
    }
    if (link_) {
        link_->Close();
        link_->Poll(host_.AppsMillis()); // the radio off now
    }
    canvas_.End();
    FastSession(false);
    if (to_list) ShowList();
}

void AppsApp::RunDraw(bool clean) {
    if (!runner_) return;
    if (clean || clean_pending_) clean_next_ = true;
    clean_pending_ = false;
    pending_draw_ = false;
    Run([&] {
        canvas_.Clear(15);
        runner_->Draw();
    });
    if (runner_->HasError()) {
        ShowError(runner_->Error());
        return;
    }
    Present(LuaRunner::kRefreshAuto);
    // A redraw asked for inside on_draw (an animation) comes at the next Tick, not here.
    in_draw_ = true;
    Settle();
    in_draw_ = false;
}

// What the app asked for in its last callback.
void AppsApp::Settle() {
    if (!runner_) return;
    if (runner_->HasError()) {
        ShowError(runner_->Error());
        return;
    }
    if (runner_->TakeExit()) {
        Stop(true);
        return;
    }
    if (runner_->TakeGuide() && !running_.guide.empty()) {
        ShowGuide(Screen::kRun);
        return;
    }
    if (runner_->TakePair() && link_) {
        ShowPair();
        return;
    }
    const bool turned = runner_->TakeTurned();
    if (turned) clean_pending_ = true;
    if (runner_->TakeRedraw() || turned) {
        if (in_draw_) pending_draw_ = true;
        else RunDraw(false);
    }
}

void AppsApp::ShowError(const std::string& message) {
    error_ = message;
    if (runner_) {
        Run([&] { runner_->Exit(); });
        runner_.reset();
    }
    if (link_) {
        link_->Close();
        link_->Poll(host_.AppsMillis());
    }
    canvas_.End();
    FastSession(false);
    screen_ = Screen::kError;
    metalio_panel_clear();
    StatusBar();
    int y = Header(running_.name, true) + 40;
    DrawIcon(Icon::kInfo, kW / 2 - 36, y, 72);
    y += 130;
    TextCenter(UiSize::kLargeBold, "Ứng dụng gặp lỗi và đã dừng", kW / 2, y);
    y += 50;
    for (const std::string& line : Wrap(UiSize::kSmall, message, kW - 2 * kPad, 14)) {
        Text(UiSize::kSmall, line, kPad, y, kInk2);
        y += LineHeight(UiSize::kSmall) + 2;
    }
    y = std::max(y + 40, kH - 300);
    retry_btn_ = {kPad, y, kW - 2 * kPad, 88};
    Button(retry_btn_, "Mở lại", true);
    close_btn_ = {kPad, y + 112, kW - 2 * kPad, 88};
    Button(close_btn_, "Đóng", false);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- Pairing two readers ------------------------------------------------------------------------

void AppsApp::ShowPair() {
    screen_ = Screen::kPair;
    canvas_.End();
    FastSession(false);
    pair_mode_ = 0;
    typed_.clear();
    if (link_) link_->Close();
    DrawPair(false);
}

void AppsApp::DrawPair(bool fast) {
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    int y = Header("Chơi hai máy", true, running_.name) + 30;
    pair_keys_.clear();
    host_btn_ = join_btn_ = {};
    const int w = kW - 2 * kPad;
    if (pair_mode_ == 0) {
        for (const std::string& line :
             Wrap(UiSize::kBody, "Mở " + running_.name + " trên cả hai máy. Một máy tạo phòng và hiện mã, máy kia vào phòng bằng mã đó.", w, 5)) {
            Text(UiSize::kBody, line, kPad, y + Ascender(UiSize::kBody));
            y += LineHeight(UiSize::kBody) + 4;
        }
        y += 40;
        host_btn_ = {kPad, y, w, 120};
        Button(host_btn_, "Tạo phòng (hiện mã)", true);
        y += 150;
        join_btn_ = {kPad, y, w, 120};
        Button(join_btn_, "Vào phòng (nhập mã)", false);
        y += 170;
        for (const std::string& line : Wrap(UiSize::kSmall,
                                            "Hai máy nói chuyện thẳng với nhau qua ESP-NOW, không cần Wi-Fi; đặt "
                                            "hai máy gần nhau. Sóng chỉ bật khi đang chơi hai máy.",
                                            w, 4)) {
            Text(UiSize::kSmall, line, kPad, y, kInk2);
            y += LineHeight(UiSize::kSmall) + 2;
        }
    } else if (pair_mode_ == 1) {
        TextCenter(UiSize::kBody, "Mã phòng", kW / 2, y + 30, kInk2);
        const std::string code = link_ ? link_->code() : "";
        std::string spaced;
        for (char c : code) spaced += std::string(1, c) + " ";
        if (!spaced.empty()) spaced.pop_back();
        TextCenter(UiSize::kClock, spaced, kW / 2, y + 190);
        y += 260;
        for (const std::string& line :
             Wrap(UiSize::kBody, "Trên máy kia: mở " + running_.name + ", chọn chơi hai máy, Vào phòng, rồi nhập mã này.", w, 4)) {
            TextCenter(UiSize::kBody, line, kW / 2, y);
            y += LineHeight(UiSize::kBody) + 4;
        }
        y += 30;
        TextCenter(UiSize::kBodyBold, pair_status_, kW / 2, y);
    } else {
        TextCenter(UiSize::kBody, "Nhập mã phòng hiện trên máy kia", kW / 2, y + 20, kInk2);
        y += 50;
        // Four boxes for the digits.
        const int bw = 110, gap = 24, bx = (kW - 4 * bw - 3 * gap) / 2;
        for (int i = 0; i < 4; ++i) {
            const Rect b{bx + i * (bw + gap), y, bw, 130};
            RoundFrame(b, 14, i == static_cast<int>(typed_.size()) ? 5 : 3, kBlack);
            if (i < static_cast<int>(typed_.size())) TextMiddle(UiSize::kDigits, typed_.substr(i, 1), b, true);
        }
        y += 160;
        TextCenter(UiSize::kBodyBold, pair_status_, kW / 2, y + 10);
        y += 50;
        // The keypad: 1-9, ⌫ 0.
        const int kw = 180, kh = 110, kgap = 18, kx = (kW - 3 * kw - 2 * kgap) / 2;
        const char* labels[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "Xoá", "0", ""};
        for (int i = 0; i < 12; ++i) {
            if (labels[i][0] == '\0') continue;
            const Rect k{kx + (i % 3) * (kw + kgap), y + (i / 3) * (kh + kgap), kw, kh};
            RoundFrame(k, 16, 3, kBlack);
            TextMiddle(i == 9 ? UiSize::kBodyBold : UiSize::kDigits, labels[i], k, true);
            pair_keys_.push_back({k, i == 9 ? -1 : (i == 10 ? 0 : i + 1)});
        }
    }
    cancel_btn_ = {kPad, kH - 130, w, 90};
    Button(cancel_btn_, pair_mode_ == 0 ? "Quay lại" : "Huỷ", false);
    metalio_panel_refresh(fast ? METALIO_REFRESH_FAST : METALIO_REFRESH_FULL);
}

void AppsApp::PairTouch(int x, int y) {
    if (cancel_btn_.Hit(x, y)) {
        if (pair_mode_ == 0) EndPair(false);
        else {
            if (link_) link_->Close();
            pair_mode_ = 0;
            typed_.clear();
            DrawPair(false);
        }
        return;
    }
    if (pair_mode_ == 0) {
        if (host_btn_.Hit(x, y) && link_) {
            pair_mode_ = 1;
            link_->Host(peer_link::ChannelOf(running_.id), host_.AppsMillis());
            pair_status_ = "Đang chờ máy kia…";
            DrawPair(false);
        } else if (join_btn_.Hit(x, y)) {
            pair_mode_ = 2;
            typed_.clear();
            pair_status_.clear();
            DrawPair(false);
        }
        return;
    }
    if (pair_mode_ != 2) return;
    for (const auto& [r, key] : pair_keys_) {
        if (!r.Hit(x, y, 6)) continue;
        if (key < 0) {
            if (!typed_.empty()) typed_.pop_back();
            if (link_) link_->Close();
            pair_status_.clear();
        } else if (typed_.size() < 4) {
            typed_ += static_cast<char>('0' + key);
            if (typed_.size() == 4 && link_) {
                link_->Join(peer_link::ChannelOf(running_.id), typed_, host_.AppsMillis());
                pair_status_ = "Đang tìm máy có mã " + typed_ + "…";
            }
        }
        DrawPair(true);
        return;
    }
}

void AppsApp::EndPair(bool paired) {
    screen_ = Screen::kRun;
    canvas_.Begin(running_.fit, canvas_.quarter());
    if (!runner_) return;
    if (!paired) {
        if (link_) link_->Close();
        Run([&] { runner_->LinkEvent("cancelled", ""); });
    } else {
        const char* role = link_->role() == peer_link::PeerLink::Role::kHost ? "host" : "guest";
        Run([&] { runner_->LinkEvent("paired", role); });
    }
    if (runner_->HasError()) {
        ShowError(runner_->Error());
        return;
    }
    RunDraw(true);
}

void AppsApp::PollLink() {
    if (!link_) return;
    link_->Poll(host_.AppsMillis());
    peer_link::PeerLink::Event e;
    while (link_->TakeEvent(&e)) {
        if (screen_ == Screen::kPair) {
            if (e.kind == peer_link::PeerLink::Event::Kind::kPaired) {
                EndPair(true);
                continue;
            }
            if (e.kind == peer_link::PeerLink::Event::Kind::kLost) {
                pair_status_ = "Không thấy máy kia. Thử lại?";
                if (pair_mode_ == 2) typed_.clear();
                DrawPair(false);
            }
            continue;
        }
        if (!runner_ || screen_ != Screen::kRun) continue;
        const char* name = "message";
        switch (e.kind) {
        case peer_link::PeerLink::Event::Kind::kPaired: name = "paired"; break;
        case peer_link::PeerLink::Event::Kind::kLost: name = "lost"; break;
        case peer_link::PeerLink::Event::Kind::kClosed: name = "closed"; break;
        default: break;
        }
        if (e.kind == peer_link::PeerLink::Event::Kind::kPaired) {
            e.data = link_->role() == peer_link::PeerLink::Role::kHost ? "host" : "guest";
        }
        Run([&] { runner_->LinkEvent(name, e.data); });
        Settle();
        if (!runner_) return;
    }
}

// ---- The store ------------------------------------------------------------------------------------

void AppsApp::OpenStore() {
    screen_ = Screen::kStore;
    store_page_ = 0;
    store_error_.clear();
    catalog_ = app_store::Catalog{};
    // Wi-Fi first: joined now, or the host's network list (and back here once joined).
    if (!host_.AppsOnline([this] { OpenStore(); }, [this] { ShowList(); })) return;
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    Header("Cửa hàng", true);
    TextCenter(UiSize::kBody, "Đang tải danh mục…", kW / 2, kH / 2, kInk2);
    metalio_panel_refresh(METALIO_REFRESH_FAST);
    const app_store::Fetch fetch = [this](const std::string& url, std::string* body, std::string* error) {
        return host_.AppsFetch(url, body, error);
    };
    if (!app_store::Load(fetch, &catalog_, &store_error_)) catalog_.apps.clear();
    ShowStore();
}

void AppsApp::LeaveStore() {
    catalog_ = app_store::Catalog{};
    host_.AppsOffline();
    apps_ = lua_apps::Scan();
    ShowList();
}

void AppsApp::ShowStore() {
    screen_ = Screen::kStore;
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    const int n = static_cast<int>(catalog_.apps.size());
    int y = Header("Cửa hàng", true, n ? std::to_string(n) + " ứng dụng" : "") + 8;
    store_rows_.clear();
    if (n == 0) {
        TextCenter(UiSize::kLargeBold, "Không tải được danh mục", kW / 2, y + 160);
        int ty = y + 220;
        for (const std::string& line : Wrap(UiSize::kBody, store_error_, kW - 2 * kPad, 4)) {
            TextCenter(UiSize::kBody, line, kW / 2, ty, kInk2);
            ty += LineHeight(UiSize::kBody) + 4;
        }
        install_btn_ = {kPad, ty + 40, kW - 2 * kPad, 88};
        Button(install_btn_, "Thử lại", true);
        metalio_panel_refresh(METALIO_REFRESH_FULL);
        return;
    }
    const int pages = (n + kRowsPerPage - 1) / kRowsPerPage;
    store_page_ = std::clamp(store_page_, 0, pages - 1);
    for (int i = store_page_ * kRowsPerPage; i < std::min(n, (store_page_ + 1) * kRowsPerPage); ++i) {
        const app_store::Entry& e = catalog_.apps[i];
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        const char* state = e.Update() ? "Cập nhật" : (e.shared ? "Thẻ Xteink" : (e.installed ? "Đã cài" : "Cài"));
        const int sw = Width(UiSize::kBodyBold, state) + 36;
        const Rect pill{box.Right() - sw, box.CenterY() - 26, sw, 52};
        if (!e.installed || e.Update()) {
            RoundFill(pill, 26, kBlack);
            TextMiddle(UiSize::kBodyBold, state, pill, true, kWhite, kBlack);
        } else {
            TextMiddle(UiSize::kBody, state, pill, true, kInk2);
        }
        const int right = pill.x - 16;
        Text(UiSize::kLargeBold, e.name, box.x, box.y + 52, kBlack, kWhite, right - box.x);
        std::string note = e.description;
        if (e.link) note = "2 máy · " + note;
        Text(UiSize::kSmall, note, box.x, box.y + 92, kInk2, kWhite, right - box.x);
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        store_rows_.push_back({box, i});
        y += kRowH;
    }
    if (pages > 1) PageFooter(store_page_, pages, false);
    else TextCenter(UiSize::kCaption, "Từ " + catalog_.source, kW / 2, kH - 40, kInk3);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void AppsApp::ShowStoreItem() {
    screen_ = Screen::kStoreItem;
    const app_store::Entry& e = catalog_.apps[store_sel_];
    metalio_panel_clear();
    StatusBar();
    int y = Header(e.name, true) + 30;
    std::string by = e.author;
    if (!e.version.empty()) by += (by.empty() ? "Phiên bản " : " · phiên bản ") + e.version;
    Text(UiSize::kBody, by, kPad, y + Ascender(UiSize::kBody), kInk2);
    y += 50;
    for (const std::string& line : Wrap(UiSize::kBody, e.description, kW - 2 * kPad, 10)) {
        Text(UiSize::kBody, line, kPad, y + Ascender(UiSize::kBody));
        y += LineHeight(UiSize::kBody) + 4;
    }
    y += 20;
    std::string state;
    if (e.shared) state = "Có trên thẻ Xteink (.crosspoint/apps): mở từ danh sách Ứng dụng.";
    else if (e.Update()) state = "Đã cài bản " + e.installed_version + ", có bản " + e.version + ".";
    else if (e.installed) state = "Đã cài bản mới nhất.";
    else state = std::to_string(e.files.size()) + " tệp, tải về .inkdesk/apps/" + e.id + ".";
    if (e.link) state += " Chơi được trên hai máy.";
    for (const std::string& line : Wrap(UiSize::kSmall, state, kW - 2 * kPad, 4)) {
        Text(UiSize::kSmall, line, kPad, y + Ascender(UiSize::kSmall), kInk2);
        y += LineHeight(UiSize::kSmall) + 2;
    }
    if (!store_note_.empty()) {
        y += 10;
        for (const std::string& line : Wrap(UiSize::kBodyBold, store_note_, kW - 2 * kPad, 4)) {
            Text(UiSize::kBodyBold, line, kPad, y + Ascender(UiSize::kBodyBold));
            y += LineHeight(UiSize::kBodyBold) + 2;
        }
    }
    install_btn_ = remove_btn_ = {};
    int by_ = kH - 260;
    if (!e.shared) {
        install_btn_ = {kPad, by_, kW - 2 * kPad, 96};
        Button(install_btn_, e.Update() ? "Cập nhật" : (e.installed ? "Mở" : "Cài đặt"), true);
    }
    if (e.installed && !e.shared) {
        remove_btn_ = {kPad, by_ + 120, kW - 2 * kPad, 88};
        Button(remove_btn_, remove_armed_ ? "Chạm lần nữa để gỡ" : "Gỡ ứng dụng", false);
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void AppsApp::StoreProgress(const std::string& title, int done, int total, const std::string& file) {
    metalio_panel_set_rotation(0);
    metalio_panel_clear();
    StatusBar();
    Header(title, false);
    const int y = kH / 2 - 80;
    TextCenter(UiSize::kBody, done < total ? "Đang tải " + std::to_string(done + 1) + "/" + std::to_string(total) : "Đang cài…",
               kW / 2, y, kInk2);
    ProgressBar({kPad + 40, y + 40, kW - 2 * kPad - 80, 24}, total ? done * 1000 / total : 1000, true);
    if (!file.empty()) TextCenter(UiSize::kSmall, file, kW / 2, y + 120, kInk3);
    metalio_panel_refresh(METALIO_REFRESH_FAST);
}

void AppsApp::StoreTouch(int x, int y, Gesture g) {
    if (g == Gesture::kEdgeBack || (g == Gesture::kTap && BackButton().Hit(x, y, 12))) {
        Back();
        return;
    }
    if (screen_ == Screen::kStore) {
        const int n = static_cast<int>(catalog_.apps.size());
        if (n == 0) {
            if (g == Gesture::kTap && install_btn_.Hit(x, y)) OpenStore();
            return;
        }
        if (g == Gesture::kSwipeLeft || g == Gesture::kSwipeRight) {
            const int pages = (n + kRowsPerPage - 1) / kRowsPerPage;
            const int to = std::clamp(store_page_ + (g == Gesture::kSwipeLeft ? 1 : -1), 0, pages - 1);
            if (to != store_page_) {
                store_page_ = to;
                ShowStore();
            }
            return;
        }
        if (g != Gesture::kTap) return;
        for (const auto& [r, i] : store_rows_) {
            if (r.Hit(x, y)) {
                store_sel_ = i;
                remove_armed_ = false;
                store_note_.clear();
                ShowStoreItem();
                return;
            }
        }
        return;
    }
    if (g != Gesture::kTap || store_sel_ < 0) return;
    app_store::Entry& e = catalog_.apps[store_sel_];
    if (install_btn_.Hit(x, y)) {
        remove_armed_ = false;
        if (e.installed && !e.Update()) { // up to date: open it
            apps_ = lua_apps::Scan();
            host_.AppsOffline();
            OpenApp(e.id);
            return;
        }
        std::string error;
        const app_store::Fetch fetch = [this](const std::string& url, std::string* body, std::string* err) {
            return host_.AppsFetch(url, body, err);
        };
        const bool ok = app_store::Install(e, catalog_.base, fetch,
                                           [&](int done, int total, const std::string& file) {
                                               StoreProgress(e.name, done, total, file);
                                           },
                                           &error);
        store_note_ = ok ? "Đã cài " + e.name + " " + e.version + "." : "Không cài được: " + error;
        app_store::Mark(&catalog_);
        ShowStoreItem();
    } else if (remove_btn_.Hit(x, y)) {
        if (!remove_armed_) {
            remove_armed_ = true;
            ShowStoreItem();
            return;
        }
        remove_armed_ = false;
        std::string error;
        const bool ok = app_store::Remove(e.id, false, &error);
        store_note_ = ok ? "Đã gỡ " + e.name + " (dữ liệu đã lưu vẫn giữ)." : "Không gỡ được: " + error;
        app_store::Mark(&catalog_);
        ShowStoreItem();
    }
}

// ---- Input and time ---------------------------------------------------------------------------------

void AppsApp::Redraw() {
    switch (screen_) {
    case Screen::kList: ShowList(); break;
    case Screen::kInfo: ShowInfo(); break;
    case Screen::kGuide: DrawGuidePage(); break;
    case Screen::kError: ShowError(error_); break;
    case Screen::kPair: DrawPair(false); break;
    case Screen::kStore: ShowStore(); break;
    case Screen::kStoreItem: ShowStoreItem(); break;
    case Screen::kRun:
        canvas_.Begin(running_.fit, canvas_.quarter());
        RunDraw(true);
        break;
    }
}

void AppsApp::Touch(int x, int y, Gesture g) {
    switch (screen_) {
    case Screen::kList: {
        if (g == Gesture::kSwipeLeft || g == Gesture::kSwipeRight) {
            const int pages = std::max(1, static_cast<int>((apps_.size() + kRowsPerPage - 1) / kRowsPerPage));
            const int to = std::clamp(page_ + (g == Gesture::kSwipeLeft ? 1 : -1), 0, pages - 1);
            if (to != page_) {
                page_ = to;
                ShowList();
            }
            return;
        }
        if (g == Gesture::kEdgeBack) {
            host_.AppsExit();
            return;
        }
        if ((g == Gesture::kTap) && BackButton().Hit(x, y, 12)) {
            host_.AppsExit();
            return;
        }
        if (g == Gesture::kTap && store_btn_.Hit(x, y, 8)) {
            OpenStore();
            return;
        }
        if (g == Gesture::kTap) {
            for (const auto& [r, i] : guide_buttons_) {
                if (r.Hit(x, y, 10)) {
                    selected_ = i;
                    ShowGuide(Screen::kList);
                    return;
                }
            }
        }
        for (const auto& [r, i] : rows_) {
            if (!r.Hit(x, y)) continue;
            selected_ = i;
            if (g == Gesture::kLongPress) ShowInfo();
            else if (g == Gesture::kTap) Start(apps_[i]);
            return;
        }
        return;
    }
    case Screen::kInfo:
        if (g == Gesture::kEdgeBack || (g == Gesture::kTap && BackButton().Hit(x, y, 12))) {
            ShowList();
        } else if (g == Gesture::kTap && open_btn_.Hit(x, y)) {
            Start(apps_[selected_]);
        } else if (g == Gesture::kTap && guide_btn_.Hit(x, y)) {
            ShowGuide(Screen::kInfo);
        } else if (g == Gesture::kTap && fit_seg_.Hit(x, y)) {
            const int i = HitSegment(fit_seg_, 3, x, y);
            if (i >= 0) {
                apps_[selected_].fit = static_cast<LuaCanvas::Fit>(i);
                lua_apps::SaveFit(apps_[selected_].id, apps_[selected_].fit);
                ShowInfo();
            }
        }
        return;
    case Screen::kGuide: {
        int to = guide_page_;
        if (g == Gesture::kEdgeBack || (g == Gesture::kTap && BackButton().Hit(x, y, 12))) {
            Back();
            return;
        }
        if (g == Gesture::kSwipeLeft || (g == Gesture::kTap && x > kW / 2)) ++to;
        else if (g == Gesture::kSwipeRight || (g == Gesture::kTap && x <= kW / 2)) --to;
        to = std::clamp(to, 0, static_cast<int>(guide_pages_.size()) - 1);
        if (to != guide_page_) {
            guide_page_ = to;
            DrawGuidePage();
        }
        return;
    }
    case Screen::kError:
        if (g != Gesture::kTap) return;
        if (retry_btn_.Hit(x, y)) Start(running_);
        else if (close_btn_.Hit(x, y) || BackButton().Hit(x, y, 12)) ShowList();
        return;
    case Screen::kPair:
        if (g == Gesture::kTap) {
            if (BackButton().Hit(x, y, 12)) Back();
            else PairTouch(x, y);
        }
        return;
    case Screen::kStore:
    case Screen::kStoreItem:
        StoreTouch(x, y, g);
        return;
    case Screen::kRun: {
        if (!runner_) return;
        int ax = 0, ay = 0;
        const bool inside = canvas_.ToApp(x, y, &ax, &ay);
        switch (g) {
        case Gesture::kTap:
            if (!inside) return;
            Run([&] { runner_->Tap(ax, ay); });
            break;
        case Gesture::kLongPress:
            if (!inside) return;
            Run([&] { runner_->LongPress(ax, ay); });
            break;
        case Gesture::kSwipeLeft: Run([&] { runner_->Swipe("left"); }); break;
        case Gesture::kSwipeRight:
        case Gesture::kEdgeBack: Run([&] { runner_->Swipe("right"); }); break;
        case Gesture::kSwipeUp: Run([&] { runner_->Swipe("up"); }); break;
        case Gesture::kSwipeDown: Run([&] { runner_->Swipe("down"); }); break;
        default: return;
        }
        Settle();
        return;
    }
    }
}

void AppsApp::Key(const char* name) {
    if (screen_ == Screen::kGuide) {
        const int to = std::clamp(guide_page_ + (std::string(name) == "down" || std::string(name) == "right" ? 1 : -1), 0,
                                  static_cast<int>(guide_pages_.size()) - 1);
        if (to != guide_page_) {
            guide_page_ = to;
            DrawGuidePage();
        }
        return;
    }
    if (screen_ == Screen::kList) {
        const int pages = std::max(1, static_cast<int>((apps_.size() + kRowsPerPage - 1) / kRowsPerPage));
        const int to = std::clamp(page_ + (std::string(name) == "down" || std::string(name) == "right" ? 1 : -1), 0, pages - 1);
        if (to != page_) {
            page_ = to;
            ShowList();
        }
        return;
    }
    if (screen_ == Screen::kStore) {
        StoreTouch(0, 0, std::string(name) == "down" || std::string(name) == "right" ? Gesture::kSwipeLeft : Gesture::kSwipeRight);
        return;
    }
    if (screen_ != Screen::kRun || !runner_) return;
    Run([&] { runner_->Button(name); });
    Settle();
}

void AppsApp::Back() {
    switch (screen_) {
    case Screen::kList: host_.AppsExit(); return;
    case Screen::kInfo: ShowList(); return;
    case Screen::kGuide:
        if (guide_back_ == Screen::kRun) {
            screen_ = Screen::kRun;
            canvas_.Begin(running_.fit, canvas_.quarter());
            RunDraw(true);
        } else if (guide_back_ == Screen::kInfo) {
            ShowInfo();
        } else {
            ShowList();
        }
        return;
    case Screen::kError: ShowList(); return;
    case Screen::kStore: LeaveStore(); return;
    case Screen::kStoreItem: ShowStore(); return;
    case Screen::kPair:
        if (pair_mode_ != 0) {
            if (link_) link_->Close();
            pair_mode_ = 0;
            typed_.clear();
            DrawPair(false);
        } else {
            EndPair(false);
        }
        return;
    case Screen::kRun:
        if (!runner_) return;
        Run([&] { runner_->Button("back"); });
        Settle();
        return;
    }
}

void AppsApp::ForceQuit() {
    if (screen_ == Screen::kRun || screen_ == Screen::kPair || (screen_ == Screen::kGuide && guide_back_ == Screen::kRun)) {
        Stop(true);
    } else {
        Back();
    }
}

void AppsApp::Tick() {
    PollLink();
    if (screen_ == Screen::kPair && link_) {
        // The pairing screen follows the link (a lost search, a found host).
        if (link_->state() != shown_state_) shown_state_ = link_->state();
        return;
    }
    if (screen_ != Screen::kRun || !runner_) return;
    const uint32_t now = host_.AppsMillis();
    if (runner_->HasUpdate() && now - last_update_ >= kUpdateMs) {
        last_update_ = now;
        Run([&] { runner_->Update(); });
        Settle();
    }
    if (runner_ && screen_ == Screen::kRun && pending_draw_) RunDraw(false);
    if (runner_ && screen_ == Screen::kRun && polish_due_ && !pending_draw_ &&
        host_.AppsMillis() - last_present_ >= kPolishMs) {
        polish_due_ = false;
        metalio_panel_refresh(METALIO_REFRESH_GRAY); // every pixel through GL16
    }
}

void AppsApp::Suspend() {
    metalio_panel_set_rotation(0); // the resting screen is drawn upright; Redraw turns the app back
    FastSession(false);
    polish_due_ = false;
    if (link_ && link_->state() != peer_link::PeerLink::State::kOff) {
        link_->Close();
        link_->Poll(host_.AppsMillis());
        if (runner_ && screen_ == Screen::kRun) {
            Run([&] { runner_->LinkEvent("lost", ""); });
        }
    }
    if (screen_ == Screen::kPair) {
        pair_mode_ = 0;
        typed_.clear();
    }
}
