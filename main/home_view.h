#pragma once

// "Hôm nay" tab (design A+): the clock, the solar and lunar date with the
// next lunar milestone, the weather (when Desk has fetched it), the book
// to go on with, today's tasks, a saved word, and the last 7 days of
// reading. Tasks come from "<notes>/Việc cần làm.md" (a Markdown task
// list, "- [ ] ..." / "- [x] ...", editable on a PC); a tap ticks one.
// The word is one line of "<notes>/Từ vựng.md" (words saved from the
// dictionary), a different one each day.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "DeskWeather.h"
#include "ui.h"

class HomeView {
public:
    struct Data {
        bool weather_valid = false;
        desk::WeatherReport weather;
        std::string place;
        std::string book_path, book_title, chapter;
        int progress = -1;     // per mille
        uint32_t today_sec = 0, goal_sec = 0;
        int streak = 0;
        uint32_t week_sec[7] = {}; // six days ago .. today
        std::function<void(int x, int y, int w, int h)> draw_cover;
        // The Pokémon companion in place of the word card (pokemon_app.h, PokemonApp::Home).
        bool pokemon = false;
        uint16_t pokemon_species = 0;
        std::string pokemon_name, pokemon_notice;
        int pokemon_level = 0, pokemon_hp = 0, pokemon_max_hp = 0;
    };
    enum class Item { kNone, kContinue, kTask, kStats, kWeather, kWord, kPokemon };

    void Show(const Data& d);
    /** What a tap hits; for kTask, Task() is its index. */
    Item Hit(int x, int y);
    int Task() const { return task_; }
    /** Tick or untick a task (saved to the file), and redraw its card. */
    void ToggleTask(int index);

    struct TaskLine {
        bool done;
        std::string text;
        int line; // line in the file
    };
    static std::vector<TaskLine> LoadTasks();

private:
    void DrawTasks(const ui::Rect& card);

    std::vector<TaskLine> tasks_;
    ui::Rect continue_, tasks_card_, stats_, weather_, word_;
    bool word_is_pokemon_ = false;
    std::vector<ui::Rect> task_rows_;
    int task_ = -1;
};
