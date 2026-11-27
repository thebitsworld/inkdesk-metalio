#pragma once

// Hooks from the BSP into the application. The BSP defines weak defaults
// (metalio_bsp_hooks.c); the application overrides them with strong symbols.

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Battery protection is about to cut power (BATFET shutdown).
 * Draw a notice on the panel and return true once it is shown.
 * Default: draws nothing, returns false.
 */
bool metalio_bsp_show_low_battery_notice(bool low_voltage);

/**
 * Called after BATFET shutdown was requested, in case the device is still
 * powered (for example on USB). Default: does nothing.
 */
void metalio_bsp_request_power_off(void);

#ifdef __cplusplus
}
#endif
