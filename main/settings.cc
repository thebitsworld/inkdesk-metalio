#include "settings.h"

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

#define SPEC(key, label, def, arr) {key, label, def, static_cast<int>(sizeof(arr) / sizeof(arr[0])), arr}
const Spec kSpecs[] = {
    SPEC("depth", "Độ đậm của chữ", 0, kDepthTexts),
    SPEC("standby", "Tự nghỉ sau", 1, kStandbyTexts),
    SPEC("poweroff", "Tự tắt khi nghỉ quá", 0, kOffTexts),
    SPEC("lightcol", "Màu đèn nền", 0, kColorTexts),
    SPEC("lightlvl", "Độ sáng đèn nền", 2, kLevelTexts),
    SPEC("clean", "Làm sạch màn hình", 1, kCleanTexts),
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
    nvs_close(h);
}

void Settings::Cycle(Setting s) {
    const int i = static_cast<int>(s);
    index_[i] = (index_[i] + 1) % kSpecs[i].count;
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
    return kLevels[Index(Setting::kLightLevel)];
}

int Settings::CleanEvery() const {
    return kClean[Index(Setting::kCleanEvery)];
}
