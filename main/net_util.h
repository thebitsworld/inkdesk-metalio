#pragma once

// Small text helpers for the network features (KOSync, OPDS): no ESP-IDF
// calls, so the host tests run them.

#include <string>

/** The string value of "key" in a flat JSON object (escapes decoded); empty if absent. */
std::string JsonString(const std::string& json, const char* key);
/** The number value of "key" in a flat JSON object; `fallback` if absent. */
double JsonNumber(const std::string& json, const char* key, double fallback = 0);
/** A JSON string literal (quotes included) for `s`. */
std::string JsonQuote(const std::string& s);

/** `href` resolved against the page it was found on (absolute, host-relative or relative). */
std::string ResolveUrl(const std::string& base, const std::string& href);
/** Percent-encoding of a query value (UTF-8 bytes kept as %XX). */
std::string UrlEncode(const std::string& s);
/** Base64 (for HTTP Basic authorization). */
std::string Base64(const std::string& s);
/** The scheme and host part of a URL ("https://host:port"), or empty. */
std::string UrlOrigin(const std::string& url);
