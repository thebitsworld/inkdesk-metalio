#include "metalio_bsp_hooks.h"

__attribute__((weak)) bool metalio_bsp_show_low_battery_notice(bool low_voltage) {
    (void)low_voltage;
    return false;
}

__attribute__((weak)) void metalio_bsp_request_power_off(void) {}
