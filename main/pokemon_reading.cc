#include "pokemon_reading.h"

#include "PokemonDevice.h"

void PokemonReading::Poll(bool reading, int turns, unsigned percent, uint32_t now_ms) {
    pokemon::PokemonService& game = pokemon::devicePokemonService();
    if (!reading) {
        if (was_reading_) game.flushOnExit(now_ms);
        was_reading_ = false;
        return;
    }
    if (!was_reading_) {
        seen_turns_ = turns;
        game.beginReadingSession(); // false without a save (no starter yet): then turns count for nothing
        game.setBookProgressPercent(static_cast<uint8_t>(percent));
    }
    was_reading_ = true;
    for (; seen_turns_ < turns; ++seen_turns_) {
        game.setBookProgressPercent(static_cast<uint8_t>(percent));
        game.onSuccessfulPageTurn(now_ms);
    }
    game.checkpointIfDue(now_ms);
}

void PokemonReading::Suspend(uint32_t now_ms) {
    if (!was_reading_) return;
    pokemon::devicePokemonService().flushOnExit(now_ms);
    was_reading_ = false;
}
