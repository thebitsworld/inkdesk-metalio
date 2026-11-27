#pragma once

// Shared between metalio_sd.cc and metalio_usb_disk.cc only.

#include <sdmmc_cmd.h>

/** Unmount /sd and initialise the card for raw block access (USB mass storage). */
sdmmc_card_t* metalio_sd_take_raw_card();

/** Release a card from metalio_sd_take_raw_card (call metalio_sd_mount afterwards). */
void metalio_sd_release_raw_card(sdmmc_card_t* card);

/**
 * Standby (metalio_standby.cc): unmount, hand the CNNT SDIO pads back to
 * GPIO and drive and hold every SD pin low. metalio_sd_mount releases the
 * holds again.
 */
void metalio_sd_park();
