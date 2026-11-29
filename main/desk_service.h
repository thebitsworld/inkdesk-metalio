#pragma once

// Desk's data, as on the X4 Pro (components/desk): the place (a city typed
// in Settings › Desk, else found from the public IP), Open-Meteo's forecast
// and air quality (plain HTTP, no key), the PC agent's numbers
// (desk_agent.py from xteink-pokemon-game, GET http://<address>/v1/stats),
// and the Pomodoro timer. The last forecast is kept on the card so a
// restart still has it. NVS namespace "desk": city, agent, place.
//
// Fetching runs in a task of its own (StartFetch), joining the saved Wi-Fi
// if needed, so the screen stays usable; it only fills a result, which the
// main loop applies (TakeResult). FetchNow does the same in place (standby).

#include <atomic>
#include <cstdint>
#include <string>

#include "AgentStats.h"
#include "DeskWeather.h"
#include "Pomodoro.h"

class DeskService {
public:
    struct Result {
        bool weather = false, pc = false; // what was asked
        // The settings it was asked with, copied on the main task: the fetch
        // task never reads them while Settings › Desk changes them, and a
        // result for a city or agent changed meanwhile is not applied.
        std::string city, agent;
        bool had_place = false;
        double at_lat = 0, at_lon = 0;
        bool joined = false;              // Wi-Fi was joined for it (leave it after)
        bool wifi_failed = false;
        bool weather_ok = false, pc_ok = false;
        desk::WeatherReport w;
        desk::AgentStats stats;
        bool located = false; // a new place (lat, lon, name)
        double lat = 0, lon = 0;
        std::string place, body, error;
        int aqi = -1, pm25 = -1;
    };

    static DeskService& Get();
    void Load();

    /** City for the weather; "" finds the place from the IP address. */
    const std::string& City() const { return city_; }
    void SetCity(const std::string& city);
    /** The PC agent: "192.168.1.20" (port 8765) or "host:port"; "" none. */
    const std::string& Agent() const { return agent_; }
    void SetAgent(const std::string& agent);

    /** Name of the place the weather is for ("Hà Nội"). */
    const std::string& Place() const { return place_; }
    const desk::WeatherReport& Weather() const { return weather_; }
    /** A forecast younger than three hours. */
    bool HasWeather() const;
    /** Time for a new forecast: older than `minutes` (or none). */
    bool WeatherDue(int minutes) const;

    const desk::AgentStats& Pc() const { return pc_; }
    /** Numbers younger than ten minutes. */
    bool HasPc() const;
    /** PC numbers from elsewhere (the host preview). */
    void SetPc(const desk::AgentStats& s) { pc_ = s; }

    /** Fetch in the background; false if a fetch is still running. */
    bool StartFetch(bool weather, bool pc);
    bool Busy() const { return running_.load(); }
    /** The background fetch finished: its result, applied here. False while running or none. */
    bool TakeResult(Result* out);
    /** Fetch here and now (joins Wi-Fi if needed), applied. */
    Result FetchNow(bool weather, bool pc);

    desk::Pomodoro& Pomodoro() { return pomodoro_; }
    /** Seconds on a clock that keeps counting in light sleep (for the Pomodoro). */
    static uint32_t Seconds();
    /** Unix time, 0 while the clock is not set. */
    static uint32_t Now();

private:
    Result Job(bool weather, bool pc) const; // what to fetch, with the settings (the main task)
    void Fetch(Result* r) const; // any task: reads and writes only `r`
    void Apply(const Result& r); // the main task
    void Save();
    static void Task(void* arg);

    std::string city_, agent_, place_;
    double lat_ = 0, lon_ = 0;
    bool located_ = false;
    desk::WeatherReport weather_;
    desk::AgentStats pc_;
    desk::Pomodoro pomodoro_;
    std::atomic<bool> running_{false}, finished_{false};
    Result job_;
};
