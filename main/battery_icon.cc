#include "battery_icon.h"

#include "metalio_bsp.h"

#include <cstdio>

int DrawBattery(TextPage& ui, int x, int baseline) {
    const metalio_battery_t b = metalio_battery();
    if (b.level < 0) return 0;
    constexpr int kW = 30, kH = 16, kNub = 3;
    const int top = baseline - ui.Ascender() / 2 - kH / 2 - 2;
    // Outline 2 px, nub on the right, fill proportional to the level.
    metalio_panel_fill_rect(x, top, kW, 2, 0);
    metalio_panel_fill_rect(x, top + kH - 2, kW, 2, 0);
    metalio_panel_fill_rect(x, top, 2, kH, 0);
    metalio_panel_fill_rect(x + kW - 2, top, 2, kH, 0);
    metalio_panel_fill_rect(x + kW, top + 4, kNub, kH - 8, 0);
    const int inner = kW - 6;
    const int fill = (inner * (b.level > 100 ? 100 : b.level) + 50) / 100;
    if (fill > 0) metalio_panel_fill_rect(x + 3, top + 3, fill, kH - 6, b.level <= 15 ? 0 : 5);
    char text[24];
    snprintf(text, sizeof(text), b.charging ? "Sạc %d%%" : "%d%%", b.level);
    const int tx = x + kW + kNub + 8;
    return tx - x + ui.DrawLine(text, tx, baseline);
}
