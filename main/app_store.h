#pragma once

// The app store of Thêm › Ứng dụng: the catalog of the `apps/` folder on
// GitHub (apps/catalog.json, as the Xteink readers' App Store reads it), and
// installing, updating and removing an app in /.inkdesk/apps. An app is
// downloaded into a hidden folder beside it and swapped in only when every
// file arrived, so a dropped connection never leaves half an app; what the
// app saved (/.inkdesk/apps-data/<id>) stays through updates.
//
// No network here: the caller gives the two functions that fetch a URL
// (the device: esp_http_client over Wi-Fi; the simulator and the host test:
// the repository's own apps/ folder).

#include <functional>
#include <string>
#include <vector>

namespace app_store {

struct Entry {
    std::string id, name, version, author, description;
    std::vector<std::string> files; // paths inside the app's folder
    bool link = false;              // two-reader play
    // Filled by Mark(): what is on the card.
    bool installed = false;
    bool shared = false;            // only in /.crosspoint/apps (left alone)
    std::string installed_version;
    bool Update() const;            // installed here, older than the catalog's
};

struct Catalog {
    std::string base;               // https://raw.githubusercontent.com/<repo>/<branch>/apps
    std::string source;             // "thebitsworld/inkdesk-metalio", for the screen
    std::vector<Entry> apps;
};

/** Fetch `url` into `body`; false with a reason in `error`. */
using Fetch = std::function<bool(const std::string& url, std::string* body, std::string* error)>;

/** The catalogs tried in turn: inkdesk's, then xteink-pokemon-game's. */
std::vector<std::string> CatalogUrls();

/** Parse a catalog (entries with a bad id or file path are left out). */
bool Parse(const std::string& json, Catalog* out, std::string* error);
/** The first catalog of CatalogUrls() that answers, marked against the card. */
bool Load(const Fetch& fetch, Catalog* out, std::string* error);
/** Fill installed / installed_version / shared from the card. */
void Mark(Catalog* catalog);

/** -1, 0, 1 as a < b, by dotted numbers ("1.10.0" > "1.9.2"). */
int CompareVersions(const std::string& a, const std::string& b);

/** Install or update `e` from `base`; `progress(done, total, file)` before each file. */
bool Install(const Entry& e, const std::string& base, const Fetch& fetch,
             const std::function<void(int, int, const std::string&)>& progress, std::string* error);
/** Remove an installed app (its saved data too when `data`). */
bool Remove(const std::string& id, bool data, std::string* error);

/** A safe path inside an app's folder: no "..", no leading "/", no "\\", no hidden parts. */
bool SafeFile(const std::string& path);
bool SafeId(const std::string& id);
/** rm -r. */
bool RemoveTree(const std::string& path);

} // namespace app_store
