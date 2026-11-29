#include "desk_service.h"

#include "safe_file.h"

#include "OpenMeteo.h"
#include "http.h"
#include "metalio_rtc.h"
#include "txt_book.h" // BookCacheDir
#include "wifi.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs.h>

#define TAG "Desk"

namespace {

constexpr const char* kNamespace = "desk";
constexpr size_t kMaxBody = 16 * 1024;

std::string ForecastFile() { return std::string(BookCacheDir()) + "/desk-forecast.json"; }

// Any length (the size asked first): a place name in Vietnamese (three bytes
// a letter) or a long agent address could pass a fixed buffer and read as "".
std::string ReadNvs(nvs_handle_t h, const char* key) {
    size_t len = 0;
    if (nvs_get_str(h, key, nullptr, &len) != ESP_OK || len == 0) return {};
    std::string buf(len, '\0');
    return nvs_get_str(h, key, buf.data(), &len) == ESP_OK ? std::string(buf.c_str()) : std::string();
}

bool ReadFile(const std::string& path, std::string* out) {
    FILE* f = OpenSafely(path);
    if (f == nullptr) return false;
    char buf[1024];
    size_t n;
    out->clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out->size() < kMaxBody) out->append(buf, n);
    fclose(f);
    return true;
}

} // namespace

DeskService& DeskService::Get() {
    static DeskService d;
    return d;
}

uint32_t DeskService::Seconds() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000); }

uint32_t DeskService::Now() { return MetalioRtc_TimeValid() ? static_cast<uint32_t>(time(nullptr)) : 0; }

void DeskService::Load() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
        city_ = ReadNvs(h, "city");
        agent_ = ReadNvs(h, "agent");
        place_ = ReadNvs(h, "place");
        const std::string lat = ReadNvs(h, "lat"), lon = ReadNvs(h, "lon");
        if (!lat.empty() && !lon.empty()) {
            lat_ = atof(lat.c_str());
            lon_ = atof(lon.c_str());
            located_ = true;
        }
        nvs_close(h);
    }
    // The last forecast (and its time) from the card.
    std::string body;
    if (ReadFile(ForecastFile(), &body)) {
        const size_t nl = body.find('\n'); // "<fetched at> <aqi> <pm25>\n<json>"
        if (nl != std::string::npos) {
            unsigned long at = 0;
            int aqi = -1, pm = -1;
            sscanf(body.c_str(), "%lu %d %d", &at, &aqi, &pm);
            desk::WeatherReport w;
            if (desk::parseForecast(body.c_str() + nl + 1, body.size() - nl - 1, static_cast<uint32_t>(at), w)) {
                w.aqi = static_cast<int16_t>(aqi);
                w.pm25 = static_cast<int16_t>(pm);
                weather_ = w;
            }
        }
    }
}

void DeskService::Save() {
    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "city", city_.c_str());
    nvs_set_str(h, "agent", agent_.c_str());
    nvs_set_str(h, "place", place_.c_str());
    if (located_) {
        char buf[24];
        snprintf(buf, sizeof(buf), "%.4f", lat_);
        nvs_set_str(h, "lat", buf);
        snprintf(buf, sizeof(buf), "%.4f", lon_);
        nvs_set_str(h, "lon", buf);
    } else {
        nvs_erase_key(h, "lat");
        nvs_erase_key(h, "lon");
    }
    nvs_commit(h);
    nvs_close(h);
}

void DeskService::SetCity(const std::string& city) {
    if (city == city_ && located_) return;
    city_ = city.substr(0, 60);
    located_ = false; // found again at the next fetch
    weather_ = {};
    Save();
}

void DeskService::SetAgent(const std::string& agent) {
    agent_ = agent.substr(0, 60);
    pc_ = {};
    Save();
}

bool DeskService::HasWeather() const { return desk::weatherFresh(weather_, Now()); }

bool DeskService::WeatherDue(int minutes) const {
    if (!weather_.valid) return true;
    const uint32_t now = Now();
    return now == 0 || now < weather_.fetchedAt || now - weather_.fetchedAt >= static_cast<uint32_t>(minutes) * 60;
}

bool DeskService::HasPc() const {
    const uint32_t now = Now();
    return pc_.valid && now >= pc_.receivedAt && now - pc_.receivedAt < 10 * 60;
}

void DeskService::Fetch(Result* r) const {
    const int64_t t0 = esp_timer_get_time();
    Wifi& w = Wifi::Get();
    if (!w.Connected()) {
        if (!w.ConnectSaved()) {
            r->wifi_failed = true;
            r->error = w.SavedSsid().empty() ? "chưa có Wi-Fi đã lưu" : "không nối được " + w.SavedSsid();
            return;
        }
        r->joined = true;
        if (!MetalioRtc_TimeValid()) w.SyncTime();
    }
    if (r->weather) {
        double lat = r->at_lat, lon = r->at_lon;
        if (!r->had_place) {
            desk::Place p;
            if (!r->city.empty()) {
                const HttpResponse g = HttpRequest("GET", desk::geocodingUrl(r->city.c_str()), {}, {}, kMaxBody);
                if (!g.Ok() || !desk::parseGeocoding(g.body.c_str(), g.body.size(), p)) {
                    r->error = g.Ok() ? "không tìm thấy " + r->city : "không tìm được địa điểm (" + g.error + ")";
                }
            } else {
                const HttpResponse g = HttpRequest("GET", desk::kIpLocateUrl, {}, {}, kMaxBody);
                if (!g.Ok() || !desk::parseIpLocate(g.body.c_str(), g.body.size(), p)) r->error = "không đoán được vị trí từ mạng";
            }
            if (p.valid) {
                r->located = true;
                lat = r->lat = p.lat;
                lon = r->lon = p.lon;
                r->place = p.name;
            }
        }
        if (r->had_place || r->located) {
            const HttpResponse f = HttpRequest("GET", desk::forecastUrl(lat, lon), {}, {}, kMaxBody);
            if (f.Ok() && desk::parseForecast(f.body.c_str(), f.body.size(), Now(), r->w)) {
                r->weather_ok = true;
                r->body = f.body;
                const HttpResponse a = HttpRequest("GET", desk::airQualityUrl(lat, lon), {}, {}, kMaxBody);
                if (a.Ok()) desk::parseAirQuality(a.body.c_str(), a.body.size(), r->aqi, r->pm25);
                r->w.aqi = static_cast<int16_t>(r->aqi);
                r->w.pm25 = static_cast<int16_t>(r->pm25);
            } else {
                r->error = f.Ok() ? "câu trả lời lạ"
                                  : "không lấy được thời tiết (" + (f.error.empty() ? std::to_string(f.status) : f.error) + ")";
            }
        }
    }
    if (r->pc) {
        std::string host = r->agent;
        if (host.rfind("http://", 0) == 0) host.erase(0, 7);
        while (!host.empty() && (host.back() == '/' || host.back() == ' ')) host.pop_back();
        if (!host.empty()) {
            if (host.find(':') == std::string::npos) host += ":8765"; // desk_agent.py's port
            const HttpResponse s = HttpRequest("GET", "http://" + host + "/v1/stats", {}, {}, 4096);
            r->pc_ok = s.Ok() && desk::parseAgentStats(s.body.c_str(), s.body.size(), Now(), r->stats);
            if (!r->pc_ok) ESP_LOGW(TAG, "agent %s: no answer", host.c_str());
        }
    }
    ESP_LOGI(TAG, "fetch: weather %s, pc %s, %lld ms", r->weather ? (r->weather_ok ? "ok" : "failed") : "-",
             r->pc ? (r->pc_ok ? "ok" : "failed") : "-", static_cast<long long>((esp_timer_get_time() - t0) / 1000));
}

void DeskService::Apply(const Result& r) {
    const bool same_city = r.city == city_; // else changed while it ran: its place and weather are not for it
    if (r.located && same_city) {
        lat_ = r.lat;
        lon_ = r.lon;
        place_ = r.place;
        located_ = true;
        ESP_LOGI(TAG, "place %s at %.3f, %.3f", place_.c_str(), lat_, lon_);
        Save();
    }
    if (r.weather_ok && same_city) {
        weather_ = r.w;
        if (FILE* f = CreateSafely(ForecastFile(), "wb")) {
            const bool ok = fprintf(f, "%lu %d %d\n", static_cast<unsigned long>(r.w.fetchedAt), r.aqi, r.pm25) > 0 &&
                            fwrite(r.body.data(), 1, r.body.size(), f) == r.body.size();
            CommitFile(f, ForecastFile(), ok);
        }
        ESP_LOGI(TAG, "weather %d°C sky %d aqi %d", r.w.tempC, static_cast<int>(r.w.sky), r.aqi);
    }
    if (r.pc_ok && r.agent == agent_) pc_ = r.stats;
}

DeskService::Result DeskService::Job(bool weather, bool pc) const {
    Result r;
    r.weather = weather;
    r.pc = pc;
    r.city = city_;
    r.agent = agent_;
    r.had_place = located_;
    r.at_lat = lat_;
    r.at_lon = lon_;
    return r;
}

void DeskService::Task(void* arg) {
    auto* self = static_cast<DeskService*>(arg);
    self->Fetch(&self->job_);
    self->finished_ = true;
    self->running_ = false;
    vTaskDelete(nullptr);
}

bool DeskService::StartFetch(bool weather, bool pc) {
    if (running_ || finished_) return false; // the last result not taken yet
    job_ = Job(weather, pc);
    running_ = true;
    if (xTaskCreate(&DeskService::Task, "desk_fetch", 10 * 1024, this, 4, nullptr) != pdPASS) {
        running_ = false;
        ESP_LOGW(TAG, "no memory for the fetch task");
        return false;
    }
    return true;
}

bool DeskService::TakeResult(Result* out) {
    if (!finished_) return false;
    Apply(job_);
    *out = std::move(job_);
    job_ = {};
    finished_ = false;
    return true;
}

DeskService::Result DeskService::FetchNow(bool weather, bool pc) {
    Result r = Job(weather, pc);
    Fetch(&r);
    Apply(r);
    return r;
}
