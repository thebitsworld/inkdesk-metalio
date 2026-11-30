#include "settings.h"

#include <algorithm>

#include <nvs.h>

namespace {

constexpr const char* kNamespace = "settings";

struct Spec {
    const char* key;   // NVS key
    const char* label; // row label
    int fallback;      // default index
    int count;
    const char* const* texts;
};

// Black depth: the vendor's three levels (1200/1600/2000 mV, default 1200).
constexpr const char* kDepthTexts[] = {"Vừa (1200 mV)", "Đậm (1600 mV)", "Rất đậm (2000 mV)"};
constexpr int kDepthMv[] = {1200, 1600, 2000};
constexpr const char* kStandbyTexts[] = {"2 phút", "5 phút", "10 phút", "30 phút"};
constexpr int kStandbyMin[] = {2, 5, 10, 30};
// Power off: the vendor's choices (default 30 minutes).
constexpr const char* kOffTexts[] = {"30 phút", "1 giờ", "3 giờ", "24 giờ"};
constexpr int kOffMin[] = {30, 60, 180, 1440};
constexpr const char* kColorTexts[] = {"Ấm", "Lạnh", "Ấm và lạnh"};
constexpr FrontlightCct kColors[] = {FrontlightCct::kWarm, FrontlightCct::kCool, FrontlightCct::kBoth};
constexpr const char* kLevelTexts[] = {"10%", "20%", "40%", "60%", "80%", "100%"};
constexpr uint8_t kLevels[] = {10, 20, 40, 60, 80, 100};
constexpr const char* kCleanTexts[] = {"Mỗi 4 trang", "Mỗi 8 trang", "Mỗi 16 trang", "Không"};
constexpr int kClean[] = {4, 8, 16, 0};
// Reading footer (CrossInk's status bar, simplified). The clock shows once
// the time is set ("Ngày giờ" on the settings screen).
constexpr const char* kFooterLeftTexts[] = {"% sách và pin", "% sách", "Pin", "Giờ và pin", "Không"};
constexpr const char* kFooterRightTexts[] = {"Tên chương", "Tên sách", "Trang còn lại", "Không"};
constexpr const char* kFooterBarTexts[] = {"Cả sách", "Chương", "Không"};
constexpr const char* kSleepTexts[] = {"Bìa sách", "Trang đang đọc", "Như khi tắt máy"};
// The power-off screen (OffScreen), as the X4's sleep screens.
constexpr const char* kOffScreenTexts[] = {"Chữ “Máy đã tắt”", "Ảnh đã chọn", "Ảnh ngẫu nhiên",
                                           "Bìa sách đang đọc", "Thống kê đọc", "Nền tối", "Để trắng"};
// Keys (dpReader lets each key have a short and a long action; here the
// two volume keys turn pages and, held, chapters).
constexpr const char* kKeyDirTexts[] = {"Xuống: trang sau", "Lên: trang sau"};
constexpr const char* kKeyHoldTexts[] = {"Giữ: sang chương", "Giữ: không làm gì"};
// Light schedule (dpReader has one per channel; one on and one off hour here).
constexpr const char* kLightOnTexts[] = {"Không", "17:00", "18:00", "19:00", "20:00"};
constexpr int kLightOnHours[] = {-1, 17, 18, 19, 20};
constexpr const char* kLightOffTexts[] = {"Không", "21:00", "22:00", "23:00", "0:00"};
constexpr int kLightOffHours[] = {-1, 21, 22, 23, 0};
// Spacing (CrossInk: word spacing 50-200 %, letter spacing -2..+2 px).
constexpr const char* kWordSpacingTexts[] = {"Hẹp", "Vừa", "Rộng", "Rất rộng"};
constexpr int kWordSpacings[] = {75, 100, 130, 160};
constexpr const char* kLetterSpacingTexts[] = {"Sát (−1)", "Vừa (0)", "Thưa (+1)", "Rất thưa (+2)"};
constexpr int kLetterSpacings[] = {-1, 0, 1, 2};
// Reading layout. Defaults keep the look before these settings existed
// (Bitter 14, 40 px margins, justified, indented).
constexpr const char* kSizeTexts[] = {"12", "14", "16", "18", "20"};
constexpr int kSizes[] = {12, 14, 16, 18, 20};
constexpr const char* kSpacingTexts[] = {"1,0", "1,1", "1,2", "1,35", "1,5", "1,7"};
constexpr int kSpacings[] = {100, 110, 120, 135, 150, 170};
constexpr const char* kMarginTexts[] = {"12", "24", "40", "56", "72"};
constexpr int kMargins[] = {12, 24, 40, 56, 72};
constexpr const char* kAlignTexts[] = {"Đều", "Trái"};
constexpr const char* kIndentTexts[] = {"Có", "Không"};
constexpr const char* kGapTexts[] = {"Không", "Nhỏ", "Vừa", "Lớn"};
constexpr int kGaps[] = {0, 10, 20, 32};
constexpr const char* kFamilyTexts[] = {"Bitter", "Lexend"}; // serif, sans
constexpr int kWarmthOf[] = {100, 0, 50}; // kColorTexts: warm, cool, both
constexpr const char* kGoalTexts[] = {"Không", "15 phút", "30 phút", "45 phút", "60 phút"};
constexpr int kGoalSeconds[] = {0, 15 * 60, 30 * 60, 45 * 60, 60 * 60};
constexpr const char* kLibraryTexts[] = {"Bìa sách", "Danh sách"};
// Desk (the X4 Pro's choices).
constexpr const char* kDeskWhenTexts[] = {"Không", "Khi đang sạc", "Mọi lúc nghỉ"};
constexpr const char* kDeskOrientTexts[] = {"Tự động", "Dọc", "Ngang"};
constexpr const char* kDeskWeatherTexts[] = {"30 phút", "1 giờ", "2 giờ"};
constexpr int kDeskWeatherMin[] = {30, 60, 120};
constexpr const char* kDeskQuietTexts[] = {"Không", "23:00 – 6:00", "22:00 – 7:00"};
constexpr const char* kToneTexts[] = {"−5", "−4", "−3", "−2", "−1", "0", "+1", "+2", "+3", "+4", "+5"};
constexpr const char* kSmoothTexts[] = {"Bật", "Tắt"};
constexpr const char* kVolumeTexts[] = {"0%", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
constexpr const char* kGameScreenTexts[] = {"Ổn định", "Nhanh (thử nghiệm)"};
constexpr const char* kGameGrayTexts[] = {"Đậm", "Vừa", "Sáng", "Rất sáng"};
constexpr const char* kGameCleanTexts[] = {"Khi hình đứng yên", "Mỗi 20 giây", "Mỗi 45 giây", "Chỉ khi bấm"};
constexpr const char* kOnOffTexts[] = {"Tắt", "Bật"};
constexpr const char* kGameSwingTexts[] = {"Nhanh", "Cân bằng", "Rõ nét"};
constexpr const char* kGameStyleTexts[] = {"4 mức xám", "Đen trắng chấm"};
// Standby wake keys (CloudZao v2.0.85 lets each key wake; the power key always does).
constexpr const char* kWakeKeysTexts[] = {"Chỉ nút nguồn", "Nguồn và âm lượng", "Nguồn, âm lượng và BOOT"};
// Wi-Fi transmit power cap in 0.25 dBm: v2.0.85 uses 48 (12 dBm) for this
// board; the S31 radio takes at most 80 (20 dBm), seen on the device.
constexpr const char* kWifiTxTexts[] = {"8 dBm", "11 dBm", "12 dBm (mặc định)", "15 dBm", "18 dBm", "20 dBm (tối đa)"};
constexpr int kWifiTxQuarterDbm[] = {32, 44, 48, 60, 72, 80};

#define SPEC(key, label, def, arr) {key, label, def, static_cast<int>(sizeof(arr) / sizeof(arr[0])), arr}
const Spec kSpecs[] = {
    SPEC("depth", "Độ đậm của chữ", 0, kDepthTexts),
    SPEC("standby", "Tự nghỉ sau", 1, kStandbyTexts),
    SPEC("poweroff", "Tự tắt khi nghỉ quá", 0, kOffTexts),
    SPEC("lightcol", "Màu đèn nền", 0, kColorTexts),
    SPEC("lightlvl", "Độ sáng đèn nền", 2, kLevelTexts),
    SPEC("clean", "Làm sạch màn hình", 1, kCleanTexts),
    SPEC("footleft", "Chân trang bên trái", 0, kFooterLeftTexts),
    SPEC("footright", "Chân trang bên phải", 0, kFooterRightTexts),
    SPEC("footbar", "Vạch tiến độ", 0, kFooterBarTexts),
    SPEC("sleep", "Khi nghỉ hiện", 0, kSleepTexts),
    SPEC("keydir", "Phím âm lượng", 0, kKeyDirTexts),
    SPEC("keyhold", "Giữ phím âm lượng", 0, kKeyHoldTexts),
    SPEC("lighton", "Tự bật đèn lúc", 0, kLightOnTexts),
    SPEC("lightoff", "Tự tắt đèn lúc", 0, kLightOffTexts),
    SPEC("wordsp", "Khoảng cách từ", 1, kWordSpacingTexts),
    SPEC("lettersp", "Khoảng cách chữ", 1, kLetterSpacingTexts),
    SPEC("fontsize", "Cỡ chữ", 1, kSizeTexts),
    SPEC("spacing", "Giãn dòng", 2, kSpacingTexts),
    SPEC("margin", "Lề", 2, kMarginTexts),
    SPEC("align", "Căn lề", 0, kAlignTexts),
    SPEC("indent", "Thụt đầu dòng", 0, kIndentTexts),
    SPEC("paragap", "Cách đoạn", 1, kGapTexts),
    SPEC("family", "Kiểu chữ", 0, kFamilyTexts),
    SPEC("goal", "Mục tiêu mỗi ngày", 2, kGoalTexts),
    SPEC("libview", "Thư viện", 0, kLibraryTexts),
    SPEC("deskwhen", "Hiện Desk khi nghỉ", 1, kDeskWhenTexts),
    SPEC("deskor", "Chiều màn hình", 0, kDeskOrientTexts),
    SPEC("deskwx", "Thời tiết khi chạy pin", 1, kDeskWeatherTexts),
    SPEC("deskquiet", "Giờ yên tĩnh", 1, kDeskQuietTexts),
    SPEC("textdark", "Độ đậm chữ", 5, kToneTexts),
    SPEC("textcontr", "Tương phản chữ", 5, kToneTexts),
    SPEC("textsmooth", "Làm mịn chữ", 0, kSmoothTexts),
    SPEC("volume", "Âm lượng loa", 7, kVolumeTexts),
    SPEC("gamescreen", "Màn hình game", 0, kGameScreenTexts),
    SPEC("gamegrays", "Mức xám game", 1, kGameGrayTexts),
    SPEC("gameclean", "Làm sạch hình game", 0, kGameCleanTexts),
    SPEC("gamefps", "Hiện số hình/giây", 0, kOnOffTexts),
    SPEC("gameswing", "Độ rõ hình game", 2, kGameSwingTexts),
    SPEC("gamestyle", "Kiểu hình game", 1, kGameStyleTexts),
    SPEC("offscreen", "Khi tắt máy hiện", 0, kOffScreenTexts),
    SPEC("wakekeys", "Đánh thức bằng", 0, kWakeKeysTexts),
    SPEC("wifitx", "Công suất phát Wi-Fi", 2, kWifiTxTexts),
};
#undef SPEC
static_assert(sizeof(kSpecs) / sizeof(kSpecs[0]) == static_cast<int>(Setting::kCount), "one spec per setting");

const Spec& SpecOf(Setting s) {
    return kSpecs[static_cast<int>(s)];
}

} // namespace

Settings& Settings::Get() {
    static Settings instance;
    return instance;
}

Settings::Settings() {
    for (int i = 0; i < static_cast<int>(Setting::kCount); ++i) index_[i] = kSpecs[i].fallback;
}

void Settings::Load() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) return; // nothing saved yet
    for (int i = 0; i < static_cast<int>(Setting::kCount); ++i) {
        uint8_t v = 0;
        if (nvs_get_u8(h, kSpecs[i].key, &v) == ESP_OK && v < kSpecs[i].count) index_[i] = v;
    }
    uint8_t v = 0;
    if (nvs_get_u8(h, "lightpct", &v) == ESP_OK && v <= 100) light_level_ = v;
    if (nvs_get_u8(h, "warmth", &v) == ESP_OK && v <= 100) light_warmth_ = v;
    if (nvs_get_u8(h, "lightwas", &v) == ESP_OK) light_was_on_ = v != 0;
    size_t len = 0;
    if (nvs_get_str(h, "fontname", nullptr, &len) == ESP_OK && len > 0) {
        std::string name(len, '\0');
        if (nvs_get_str(h, "fontname", name.data(), &len) == ESP_OK) font_name_ = name.c_str();
    }
    len = 0;
    if (nvs_get_str(h, "sleepimg", nullptr, &len) == ESP_OK && len > 0) {
        std::string name(len, '\0');
        if (nvs_get_str(h, "sleepimg", name.data(), &len) == ESP_OK) sleep_image_ = name.c_str();
    }
    len = 0;
    if (nvs_get_str(h, "sleepdir", nullptr, &len) == ESP_OK && len > 1) {
        std::string dir(len, '\0');
        if (nvs_get_str(h, "sleepdir", dir.data(), &len) == ESP_OK && dir[0] == '/') sleep_dir_ = dir.c_str();
    }
    nvs_close(h);
}

void Settings::Cycle(Setting s) {
    const int i = static_cast<int>(s);
    Set(s, (index_[i] + 1) % kSpecs[i].count);
}

void Settings::Set(Setting s, int index) {
    const int i = static_cast<int>(s);
    if (index < 0 || index >= kSpecs[i].count) return;
    index_[i] = index;
    Save(i);
    // A choice on the settings screen replaces what an edge swipe set.
    if (s == Setting::kLightLevel) SetLightLevel(kLevels[index_[i]]);
    if (s == Setting::kLightColor) SetLightWarmth(kWarmthOf[index_[i]]);
}

const char* Settings::ChoiceText(Setting s, int index) const {
    const Spec& spec = SpecOf(s);
    return index >= 0 && index < spec.count ? spec.texts[index] : "";
}

void Settings::SetLightLevel(int percent) {
    light_level_ = std::min(100, std::max(0, percent));
    SaveU8("lightpct", light_level_);
}

int Settings::LightWarmth() const {
    return light_warmth_ >= 0 ? light_warmth_ : kWarmthOf[Index(Setting::kLightColor)];
}

void Settings::SetLightWarmth(int percent) {
    light_warmth_ = std::min(100, std::max(0, percent));
    SaveU8("warmth", light_warmth_);
}

void Settings::SetLightWasOn(bool on) {
    if (on == light_was_on_) return; // a write only when it changes
    light_was_on_ = on;
    SaveU8("lightwas", on ? 1 : 0);
}

void Settings::SetFontName(const std::string& name) {
    font_name_ = name; // whole: a cut name matches no family on the card
    SaveStr("fontname", font_name_);
}

void Settings::SetSleepImage(const std::string& name) {
    sleep_image_ = name;
    SaveStr("sleepimg", sleep_image_);
}

void Settings::SetSleepDir(const std::string& dir) {
    sleep_dir_ = dir.empty() || dir[0] != '/' ? "/" + dir : dir;
    SaveStr("sleepdir", sleep_dir_);
}

void Settings::SaveStr(const char* key, const std::string& value) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, key, value.c_str());
    nvs_commit(h);
    nvs_close(h);
}

void Settings::SaveU8(const char* key, int value) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, key, static_cast<uint8_t>(value));
    nvs_commit(h);
    nvs_close(h);
}

bool Settings::Step(Setting s, int delta) {
    const int i = static_cast<int>(s);
    const int next = std::min(kSpecs[i].count - 1, std::max(0, index_[i] + delta));
    if (next == index_[i]) return false;
    Set(s, next); // as a choice: the light level replaces what an edge swipe set
    return true;
}

ReaderLayout Settings::Layout() const {
    return {kSizes[Index(Setting::kFontSize)], kSpacings[Index(Setting::kLineSpacing)], kMargins[Index(Setting::kMargin)],
            Index(Setting::kAlign) == 0, Index(Setting::kIndent) == 0, kGaps[Index(Setting::kParagraphGap)],
            Index(Setting::kFontFamily), font_name_, kWordSpacings[Index(Setting::kWordSpacing)],
            kLetterSpacings[Index(Setting::kLetterSpacing)]};
}

int Settings::LightOnHour() const {
    return kLightOnHours[Index(Setting::kLightOnAt)];
}

int Settings::LightOffHour() const {
    return kLightOffHours[Index(Setting::kLightOffAt)];
}

int Settings::DailyGoalSeconds() const {
    return kGoalSeconds[Index(Setting::kDailyGoal)];
}

void Settings::Save(int i) {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, kSpecs[i].key, static_cast<uint8_t>(index_[i]));
    nvs_commit(h);
    nvs_close(h);
}

int Settings::Choices(Setting s) const {
    return SpecOf(s).count;
}

const char* Settings::Label(Setting s) const {
    return SpecOf(s).label;
}

const char* Settings::ValueText(Setting s) const {
    return SpecOf(s).texts[Index(s)];
}

int Settings::BlackDepthMv() const {
    return kDepthMv[Index(Setting::kBlackDepth)];
}

int64_t Settings::StandbyAfterUs() const {
    return static_cast<int64_t>(kStandbyMin[Index(Setting::kStandbyAfter)]) * 60 * 1000 * 1000;
}

int64_t Settings::PowerOffAfterUs() const {
    return static_cast<int64_t>(kOffMin[Index(Setting::kPowerOffAfter)]) * 60 * 1000 * 1000;
}

FrontlightCct Settings::LightColor() const {
    return kColors[Index(Setting::kLightColor)];
}

uint8_t Settings::LightLevel() const {
    return light_level_ >= 0 ? light_level_ : kLevels[Index(Setting::kLightLevel)];
}

int Settings::CleanEvery() const {
    return kClean[Index(Setting::kCleanEvery)];
}

int Settings::WifiTxPowerQuarterDbm() const {
    return kWifiTxQuarterDbm[Index(Setting::kWifiTxPower)];
}

int Settings::DeskWeatherMinutes() const {
    return kDeskWeatherMin[Index(Setting::kDeskWeather)];
}

bool Settings::DeskQuietAt(int hour) const {
    switch (Index(Setting::kDeskQuiet)) {
    case 1: return hour >= 23 || hour < 6;
    case 2: return hour >= 22 || hour < 7;
    default: return false;
    }
}
