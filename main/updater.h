#pragma once

// Firmware updates without the cable (as Tenor Reader does it): the new
// image is written to the OTA slot not running, checked (an ESP image for
// this chip, project "inkdesk") and booted once. It stays only when the
// device came up properly on it: the first screen drawn, the card read,
// touch working and 15 s of running (MarkGoodWhenReady); a reset before
// that and the bootloader goes back to the image before it
// (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE). Refused under 30% battery
// without the charger. The image comes from "/sd/inkdesk-update.bin"
// (copied over USB or Wi-Fi) or is downloaded to that file from an
// address typed on the device.

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace updater {

/** The running firmware's version ("v0.3-12-gabc1234") and build date. */
std::string RunningVersion();
std::string BuildDate();

/** The update file on the card and its size; false when there is none. */
const char* CardFile();
bool CardFileSize(size_t* bytes);

/** Enough battery to write the image (30%, or charging); else why not. */
bool BatteryOk(std::string* why);

/**
 * Write the image in `path` to the other slot and make it the next boot.
 * `progress(done, total)` runs every few blocks. The file is removed once
 * installed. False with the reason in `error`.
 */
bool InstallFile(const std::string& path, const std::function<void(size_t, size_t)>& progress, std::string* error,
                 bool remove_after = true);
/** Firmware files (.bin) on the card: the root, /update, /firmware; full paths. */
std::vector<std::string> FindImages();

/** This boot runs an image waiting to be accepted. */
bool PendingVerify();
/** Accept it (cancel the rollback). */
void MarkGood();
/** The version the last boot went back from (a rolled-back image), or "". */
std::string RolledBackVersion();

/** The download address (NVS "update"/"url"). */
std::string Url();
void SetUrl(const std::string& url);

} // namespace updater
