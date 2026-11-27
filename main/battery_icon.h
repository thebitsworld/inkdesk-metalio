#pragma once

#include "text_page.h"

/**
 * Battery indicator at (x, baseline): a small battery outline filled to the
 * level, then "85%" ("Sạc 85%" while charging). Draws nothing while the
 * gauge has not answered. Returns the width used in pixels (0 if nothing).
 */
int DrawBattery(TextPage& ui, int x, int baseline);
