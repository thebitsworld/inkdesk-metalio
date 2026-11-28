# desk

Desk mode's pure code from the owner's X4 Pro firmware
([xteink-pokemon-game](https://github.com/thebitsworld/xteink-pokemon-game),
`lib/Desk`, MIT; commit in `SOURCE_COMMIT`), copied unchanged:

- `Lunar`: Vietnamese lunar calendar (Ho Ngoc Duc's algorithm), can chi,
  giờ hoàng đạo, the next lunar or public holiday.
- `DeskWeather`, `OpenMeteo`: Open-Meteo forecast, air quality and
  geocoding URLs and answers, skies from WMO codes, rain hints.
- `AgentStats`: the PC agent's `GET /v1/stats` answer
  (`tools/desk-agent` in that repository, port 8765, mDNS `_xdesk._tcp`).
- `Pomodoro`: the focus / break timer.

`ArduinoJson.h` is not ArduinoJson: it is the small part of its reading
interface these files use, over our own parser (`json_lite.cc`), since
ESP-IDF 6.1 has no JSON library built in.

Host test: `bash tools/host-render/test_desk.sh`.
