#include "gesture.h"

#include <cstdlib>

Gesture ClassifyGesture(int x0, int y0, int x1, int y1, int64_t held_us, const GestureRules& r) {
    const int dx = x1 - x0, dy = y1 - y0;
    const int ax = std::abs(dx), ay = std::abs(dy);
    if (ax <= r.tap_slop && ay <= r.tap_slop) return held_us >= r.long_us ? Gesture::kLongPress : Gesture::kTap;
    // Edges first: a pull from the top is also a swipe down, a back swipe a swipe right.
    if (y0 < r.top_edge && dy >= r.pull_min && ay > ax) return Gesture::kPullDown;
    if (x0 < r.left_edge && dx >= r.back_min && ax > ay) return Gesture::kEdgeBack;
    // A swipe goes mostly one way: the main axis at least 1.5 times the other.
    if (ax >= r.swipe_min && ax * 2 >= ay * 3) return dx < 0 ? Gesture::kSwipeLeft : Gesture::kSwipeRight;
    if (ay >= r.swipe_min && ay * 2 >= ax * 3) return dy < 0 ? Gesture::kSwipeUp : Gesture::kSwipeDown;
    return Gesture::kNone;
}

const char* GestureName(Gesture g) {
    switch (g) {
    case Gesture::kNone: return "none";
    case Gesture::kTap: return "tap";
    case Gesture::kLongPress: return "long-press";
    case Gesture::kSwipeLeft: return "swipe-left";
    case Gesture::kSwipeRight: return "swipe-right";
    case Gesture::kSwipeUp: return "swipe-up";
    case Gesture::kSwipeDown: return "swipe-down";
    case Gesture::kPullDown: return "pull-down";
    case Gesture::kEdgeBack: return "edge-back";
    }
    return "?";
}
