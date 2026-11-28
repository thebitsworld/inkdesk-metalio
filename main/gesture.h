#pragma once

// What a finished touch was, from where the finger went down, where it was
// let go and how long it stayed (design A+):
//   tap, long press (held still), swipe left/right/up/down,
//   pull down from the top edge (the quick panel, on every screen),
//   swipe in from the left edge (back, outside a book).
// The reading page keeps its own rules (reader taps and edge light drags)
// and only uses PullDown from here.

#include <cstdint>

enum class Gesture {
    kNone,      // moved, but not far or straight enough to mean anything
    kTap,
    kLongPress,
    kSwipeLeft, // finger moved to the left: the next page of a list
    kSwipeRight,
    kSwipeUp,
    kSwipeDown,
    kPullDown,  // started at the top edge and came down: the quick panel
    kEdgeBack,  // started at the left edge and went right: back
};

struct GestureRules {
    int tap_slop = 28;     // px a tap or long press may wander
    int swipe_min = 80;    // px for a swipe
    int top_edge = 64;     // px from the top where a pull down starts
    int pull_min = 120;    // px down for a pull
    int left_edge = 36;    // px from the left where a back swipe starts
    int back_min = 120;    // px right for a back swipe
    int64_t long_us = 600 * 1000;
};

/** The gesture of a touch from (x0, y0) to (x1, y1) held for `held_us`. */
Gesture ClassifyGesture(int x0, int y0, int x1, int y1, int64_t held_us, const GestureRules& rules = {});

/** Name for the log ("tap", "swipe-left", ...). */
const char* GestureName(Gesture g);
