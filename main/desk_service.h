#pragma once

// Desk's data, as on the X4 Pro (components/desk): the place (a city typed
// in Settings › Desk, else found from the public IP), Open-Meteo's forecast
// and air quality (plain HTTP, no key), the PC agent's numbers
// (desk_agent.py from xteink-pokemon-game, GET http://<address>/v1/stats),
// and the Pomodoro timer. Fetching needs Wi-Fi connected (the caller joins
// and leaves). The last forecast is kept on the card so a restart still
// has it. NVS namespace "desk": city, agent, place.

#include <cstdint>
#include <string>

#include "AgentStats.h"
#include "DeskWeather.h"
#include "Pomodoro.h"

class DeskService {
public:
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
    bool FetchWeather(std::string* error);

    const desk::AgentStats& Pc() const { return pc_; }
    /** Numbers younger than ten minutes. */
    bool HasPc() const;
    bool FetchPc(std::string* error);
    /** PC numbers from elsewhere (the host preview). */
    void SetPc(const desk::AgentStats& s) { pc_ = s; }

    desk::Pomodoro& Pomodoro() { return pomodoro_; }
    /** Seconds on a clock that keeps counting in light sleep (for the Pomodoro). */
    static uint32_t Seconds();
    /** Unix time, 0 while the clock is not set. */
    static uint32_t Now();

private:
    bool Locate(std::string* error);
    void Save();

    std::string city_, agent_, place_;
    double lat_ = 0, lon_ = 0;
    bool located_ = false;
    desk::WeatherReport weather_;
    desk::AgentStats pc_;
    desk::Pomodoro pomodoro_;
};
