#pragma once

// Feeds the game from the reader: a session begins when a book comes on
// screen, every page turn counts (the game credits minutes only while pages
// really turn), and the session is saved when the book goes away. The
// device (app_main.cc, TrackReading) and the simulator call Poll() on every
// tick with the reader's state.

#include <cstdint>

class PokemonReading {
public:
    /**
     * `reading`: a book is on screen. `turns` is the reader's page-turn
     * counter, `percent` how far into the book the page ends (0..100),
     * `now_ms` a millisecond clock (the simulator may run it fast).
     */
    void Poll(bool reading, int turns, unsigned percent, uint32_t now_ms);
    /** Standby or shutdown: save what was credited. */
    void Suspend(uint32_t now_ms);

private:
    bool was_reading_ = false;
    int seen_turns_ = 0;
};
