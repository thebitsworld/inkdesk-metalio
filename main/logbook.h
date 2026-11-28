#pragma once

// The recent log kept in memory (PSRAM, the last 128 KB), so it can be
// saved to the card from the device when something went wrong, without the
// serial cable (Tenor Reader's "Gửi nhật ký"). Every log line still goes to
// the serial port as before.

#include <string>

namespace logbook {

/** Start keeping the log (call once, early). */
void Start();

/**
 * Write what is kept to "<card>/inkdesk-nhat-ky-<date>-<time>.txt" with a
 * header (version, why the last reset, battery, memory). Returns the file's
 * name, or "" if it could not be written.
 */
std::string SaveToCard();

} // namespace logbook
