#pragma once

// Word suggestions for the note keyboard: Vietnamese syllables that match
// the keys typed for the current word, most common first.
//
// - Marks typed so far must be in the suggestion, missing ones may be added:
//   "mot" offers "một", "mốt"; "moo" offers "một", "mồ"; "mootj" only "một".
// - Shorter input completes: "ngu" offers "người", "nguyên".
// - Keys may be slips: one key swapped for a neighbour on the keyboard, one
//   key too many or one missing ("mor" and "mit" offer "một", "xhin" "chín"),
//   each worth a lot less than an exact match.
// Words come from main/vn_syllables.h (counts from books).

#include <string>

/**
 * Up to `max` suggestions for the Telex keys `keys` of one word (ASCII
 * letters, any case; a capital first key gives a capital first letter).
 * Returns how many were written to `out`.
 */
int SuggestWords(const std::string& keys, std::string* out, int max);
