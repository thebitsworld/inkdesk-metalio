// Host test of the gesture rules (main/gesture.cc).
#include <cstdio>

#include "gesture.h"

static int g_failed = 0;

static void Expect(const char* what, int x0, int y0, int x1, int y1, int64_t ms, Gesture want) {
    const Gesture got = ClassifyGesture(x0, y0, x1, y1, ms * 1000);
    if (got != want) {
        fprintf(stderr, "FAIL %s: got %s, want %s\n", what, GestureName(got), GestureName(want));
        ++g_failed;
    }
}

int main() {
    Expect("tap", 300, 600, 310, 595, 120, Gesture::kTap);
    Expect("tap that wandered a little", 300, 600, 325, 620, 200, Gesture::kTap);
    Expect("long press", 300, 600, 305, 604, 800, Gesture::kLongPress);
    Expect("swipe left", 500, 600, 300, 640, 250, Gesture::kSwipeLeft);
    Expect("swipe right", 200, 600, 420, 560, 250, Gesture::kSwipeRight);
    Expect("swipe up", 300, 900, 320, 600, 250, Gesture::kSwipeUp);
    Expect("swipe down", 300, 400, 280, 700, 250, Gesture::kSwipeDown);
    Expect("pull down from the top", 340, 20, 350, 400, 300, Gesture::kPullDown);
    Expect("swipe down below the top edge", 340, 120, 350, 400, 300, Gesture::kSwipeDown);
    Expect("short pull from the top", 340, 20, 345, 110, 300, Gesture::kSwipeDown);
    Expect("back from the left edge", 10, 600, 300, 620, 250, Gesture::kEdgeBack);
    Expect("swipe right not from the edge", 80, 600, 300, 620, 250, Gesture::kSwipeRight);
    Expect("diagonal", 300, 600, 400, 700, 250, Gesture::kNone);
    Expect("slow long drag still a swipe", 500, 600, 200, 610, 1500, Gesture::kSwipeLeft);
    if (g_failed) {
        fprintf(stderr, "%d gesture checks failed\n", g_failed);
        return 1;
    }
    printf("gesture checks passed\n");
    return 0;
}
