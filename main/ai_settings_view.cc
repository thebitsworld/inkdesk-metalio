#include "ai_settings_view.h"

#include <cstdio>

#include "ai_config.h"
#include "ai_ui.h"
#include "metalio_bsp.h"
#include "settings.h"

using namespace ui;

namespace {

constexpr int kRowH = 84;
constexpr AiVendor kRowVendor[4] = {AiVendor::kXiaozhi, AiVendor::kGemini, AiVendor::kChatGpt, AiVendor::kClaude};

// Rows of the sheets.
enum Act { kKeyType, kKeyPaste, kModel, kKeyClear, kXzCheck, kXzServer, kXzDefault };

std::string VoiceName(AiVendor v) { return v == AiVendor::kXiaozhi ? "Không (chỉ chữ)" : AiVendorName(v); }

} // namespace

void AiSettingsView::Show() {
    sheet_ = SheetKind::kNone;
    Draw();
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

void AiSettingsView::Draw() {
    AiConfig& cfg = AiConfig::Get();
    metalio_panel_clear();
    StatusBar();
    int y = Header("Trợ lý AI", true, status_);
    y = Section("TRỢ LÝ KHI ĐỌC VÀ KHI NÓI", y + 14);
    provider_ = {kPad, y + 14, kW - 2 * kPad, 72};
    Segmented(provider_, {"Xiaozhi", "Gemini", "ChatGPT", "Claude"}, static_cast<int>(cfg.Provider()));
    y = Section("TÀI KHOẢN VÀ KEY", provider_.Bottom() + 26);
    for (int i = 0; i < 4; ++i) {
        const AiVendor v = kRowVendor[i];
        std::string note, value;
        if (v == AiVendor::kXiaozhi) {
            note = cfg.XiaozhiServer().empty() ? "xiaozhi.me · mô hình và giọng chọn trên web" : cfg.XiaozhiServer();
            value = cfg.XiaozhiActivated() ? "Đã kích hoạt" : "Chưa kích hoạt";
        } else {
            note = cfg.Model(v);
            value = cfg.HasKey(v) ? "Key " + cfg.KeyTail(v) : "Chưa có key";
        }
        rows_[i] = ValueRow(y + i * kRowH, kRowH, AiVendorName(v), note, value);
    }
    y = Section("GIỌNG NÓI", y + 4 * kRowH + 12);
    voice_row_ = ValueRow(y, kRowH, "Giọng cho Claude", "Claude mượn nhận dạng lời và giọng đọc",
                          VoiceName(cfg.ClaudeVoice()));
    y += kRowH;
    Text(UiSize::kBody, "Đọc trả lời bằng giọng", kPad, y + 50);
    aloud_ = Toggle(kW - kPad - 76, y + 22, cfg.ReadAloud());
    HLine(kPad, y + kRowH - 1, kW - 2 * kPad);
    y += kRowH;
    Text(UiSize::kBody, "Âm lượng loa", kPad, y + 50);
    stepper_ = {kW - kPad - 280, y + 10, 280, 64};
    char vol[16];
    snprintf(vol, sizeof(vol), "%d%%", Settings::Get().Index(Setting::kVolume) * 10);
    Stepper(stepper_, vol);
    y += kRowH + 20;
    paste_ = {kPad, y, kW - 2 * kPad, 84};
    RoundFill(paste_, 16, kBlack);
    TextMiddle(UiSize::kBodyBold, "Dán key từ điện thoại (mã QR)", paste_, true, kWhite, kBlack);
    Text(UiSize::kCaption, "Key chỉ lưu trong máy (NVS), không ghi ra thẻ nhớ hay nhật ký.", kPad, paste_.Bottom() + 34,
         kInk2);
}

void AiSettingsView::OpenSheet(SheetKind kind, AiVendor v) {
    AiConfig& cfg = AiConfig::Get();
    sheet_ = kind;
    sheet_vendor_ = v;
    sheet_actions_.clear();
    std::vector<Sheet::Row> rows;
    std::string title, note;
    int chosen = -1;
    bool radio = false;
    switch (kind) {
    case SheetKind::kVendor:
        title = AiVendorName(v);
        note = cfg.HasKey(v) ? "Key " + cfg.KeyTail(v) + " · mô hình " + cfg.Model(v) : "Chưa có key";
        rows.push_back({"Nhập key trên máy", "Bàn phím"});
        sheet_actions_.push_back(kKeyType);
        rows.push_back({"Dán key từ điện thoại", "Qua Wi-Fi, quét mã QR"});
        sheet_actions_.push_back(kKeyPaste);
        rows.push_back({"Mô hình", cfg.Model(v)});
        sheet_actions_.push_back(kModel);
        if (cfg.HasKey(v)) {
            rows.push_back({"Xóa key", "Key " + cfg.KeyTail(v) + " bị xóa khỏi máy"});
            sheet_actions_.push_back(kKeyClear);
        }
        break;
    case SheetKind::kModel: {
        title = std::string("Mô hình ") + AiVendorName(v);
        note = "Mặc định là bản nhanh, rẻ";
        models_ = AiModelChoices(v);
        radio = true;
        for (size_t i = 0; i < models_.size(); ++i) {
            rows.push_back({models_[i], i == 0 ? "mặc định" : ""});
            if (models_[i] == cfg.Model(v)) chosen = static_cast<int>(i);
        }
        rows.push_back({"Tên khác…", chosen < 0 ? cfg.Model(v) : "Gõ tên mô hình"});
        if (chosen < 0) chosen = static_cast<int>(models_.size());
        break;
    }
    case SheetKind::kXiaozhi:
        title = "Xiaozhi";
        note = cfg.XiaozhiActivated() ? "Đã gắn với tài khoản xiaozhi.me" : "Lần đầu: lấy mã 6 số, nhập ở xiaozhi.me";
        rows.push_back({"Kích hoạt và trò chuyện", "Mở màn Trợ lý"});
        sheet_actions_.push_back(kXzCheck);
        rows.push_back({"Địa chỉ server (nâng cao)", cfg.XiaozhiServer().empty() ? kXiaozhiOtaUrl : cfg.XiaozhiServer()});
        sheet_actions_.push_back(kXzServer);
        if (!cfg.XiaozhiServer().empty()) {
            rows.push_back({"Dùng server mặc định", "xiaozhi.me"});
            sheet_actions_.push_back(kXzDefault);
        }
        break;
    case SheetKind::kVoice:
        title = "Giọng cho Claude";
        note = "Chỉ hiện hãng đã có key";
        radio = true;
        voices_.clear();
        for (AiVendor lender : {AiVendor::kGemini, AiVendor::kChatGpt}) {
            if (cfg.HasKey(lender)) voices_.push_back(lender);
        }
        voices_.push_back(AiVendor::kXiaozhi); // none
        for (size_t i = 0; i < voices_.size(); ++i) {
            rows.push_back({VoiceName(voices_[i]), ""});
            if (voices_[i] == cfg.ClaudeVoice()) chosen = static_cast<int>(i);
        }
        break;
    default:
        return;
    }
    sheet_ui_.Draw(title, note, rows, chosen, radio);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

bool AiSettingsView::CloseSheet() {
    if (sheet_ == SheetKind::kNone) return false;
    Show();
    return true;
}

AiSettingsView::Action AiSettingsView::TouchSheet(int x, int y) {
    AiConfig& cfg = AiConfig::Get();
    Action a;
    a.vendor = sheet_vendor_;
    const int i = sheet_ui_.Hit(x, y);
    if (sheet_ui_.Outside(x, y) || i < 0) {
        if (sheet_ui_.Outside(x, y)) Show();
        return a;
    }
    const SheetKind kind = sheet_;
    sheet_ = SheetKind::kNone;
    switch (kind) {
    case SheetKind::kVendor:
        switch (sheet_actions_[i]) {
        case kKeyType: a.event = Event::kTypeKey; return a;
        case kKeyPaste: a.event = Event::kPaste; return a;
        case kModel: OpenSheet(SheetKind::kModel, sheet_vendor_); return a;
        case kKeyClear:
            cfg.ClearKey(sheet_vendor_);
            status_ = std::string("Đã xóa key ") + AiVendorName(sheet_vendor_);
            break;
        default: break;
        }
        break;
    case SheetKind::kModel:
        if (i < static_cast<int>(models_.size())) {
            cfg.SetModel(sheet_vendor_, models_[i]);
        } else {
            a.event = Event::kTypeModel;
            return a;
        }
        break;
    case SheetKind::kXiaozhi:
        switch (sheet_actions_[i]) {
        case kXzCheck: a.event = Event::kAssistant; return a;
        case kXzServer: a.event = Event::kTypeServer; return a;
        case kXzDefault: cfg.SetXiaozhiServer(""); break;
        default: break;
        }
        break;
    case SheetKind::kVoice:
        if (i < static_cast<int>(voices_.size())) cfg.SetClaudeVoice(voices_[i]);
        break;
    default:
        break;
    }
    Show();
    return a;
}

AiSettingsView::Action AiSettingsView::Touch(int x, int y) {
    if (sheet_ != SheetKind::kNone) return TouchSheet(x, y);
    AiConfig& cfg = AiConfig::Get();
    Action a;
    if (BackButton().Hit(x, y, 16)) {
        a.event = Event::kBack;
        return a;
    }
    if (provider_.Hit(x, y, 6)) {
        const int seg = HitSegment(provider_, 4, x, y);
        if (seg >= 0 && seg != static_cast<int>(cfg.Provider())) {
            cfg.SetProvider(static_cast<AiVendor>(seg));
            const AiVendor v = static_cast<AiVendor>(seg);
            status_ = v != AiVendor::kXiaozhi && !cfg.HasKey(v) ? std::string("Cần key ") + AiVendorName(v) : std::string();
            Show();
        }
        return a;
    }
    for (int i = 0; i < 4; ++i) {
        if (rows_[i].Hit(x, y)) {
            OpenSheet(i == 0 ? SheetKind::kXiaozhi : SheetKind::kVendor, kRowVendor[i]);
            return a;
        }
    }
    if (voice_row_.Hit(x, y)) {
        OpenSheet(SheetKind::kVoice, AiVendor::kClaude);
        return a;
    }
    if (aloud_.Hit(x, y, 30) || (y >= aloud_.y - 22 && y < aloud_.y + 62 && x > kPad)) {
        cfg.SetReadAloud(!cfg.ReadAloud());
        Draw();
        metalio_panel_refresh_area(METALIO_REFRESH_GRAY, aloud_.x - 4, aloud_.y - 4, aloud_.w + 8, aloud_.h + 8);
        return a;
    }
    if (const int d = HitStepper(stepper_, x, y); d != 0) {
        if (Settings::Get().Step(Setting::kVolume, d)) {
            metalio_audio_set_volume(Settings::Get().Index(Setting::kVolume) * 10);
            Draw();
            metalio_panel_refresh_area(METALIO_REFRESH_GRAY, stepper_.x, stepper_.y, stepper_.w, stepper_.h);
            a.event = Event::kVolume;
        }
        return a;
    }
    if (paste_.Hit(x, y, 6)) {
        a.event = Event::kPaste;
        a.vendor = cfg.Provider() == AiVendor::kXiaozhi ? AiVendor::kGemini : cfg.Provider();
        return a;
    }
    return a;
}

void AiSettingsView::ShowPaste(const std::string& ssid, const std::string& url, const std::vector<std::string>& received) {
    metalio_panel_clear();
    StatusBar();
    int y = Header("Dán key từ điện thoại", true) + 40;
    const std::vector<std::string> steps = {
        "1. Điện thoại nối cùng mạng Wi-Fi " + (ssid.empty() ? std::string("với máy") : "\"" + ssid + "\"") + ".",
        "2. Quét mã QR này (hoặc mở địa chỉ bên dưới), chọn hãng, dán key, bấm Lưu.",
    };
    for (const std::string& s : steps) {
        for (const std::string& l : Wrap(UiSize::kBody, s, kW - 2 * kPad, 3)) {
            Text(UiSize::kBody, l, kPad, y);
            y += LineHeight(UiSize::kBody);
        }
        y += 8;
    }
    const int qr = 380;
    aiui::DrawQr(url, (kW - qr) / 2, y + 10, qr);
    y += qr + 50;
    TextCenter(UiSize::kSmallBold, url, kW / 2, y, kBlack, kWhite, kW - 2 * kPad);
    y += 50;
    if (received.empty()) {
        TextCenter(UiSize::kSmall, "Đang chờ key…", kW / 2, y, kInk2);
    } else {
        AiConfig& cfg = AiConfig::Get();
        for (const std::string& name : received) {
            AiVendor v = AiVendor::kGemini;
            for (AiVendor c : {AiVendor::kGemini, AiVendor::kChatGpt, AiVendor::kClaude}) {
                if (name == AiVendorName(c)) v = c;
            }
            TextCenter(UiSize::kBody, "Đã nhận key " + name + " " + cfg.KeyTail(v), kW / 2, y);
            y += LineHeight(UiSize::kBody);
        }
    }
    done_ = {kW / 2 - 140, kH - 150, 280, 84};
    RoundFill(done_, 16, kBlack);
    TextMiddle(UiSize::kBodyBold, "Xong", done_, true, kWhite, kBlack);
    TextCenter(UiSize::kCaption, "Trang chỉ nhận key khi màn này đang mở; mã đổi mỗi lần.", kW / 2, kH - 36, kInk2);
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}
