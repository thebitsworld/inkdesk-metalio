#pragma once

// OPDS catalogues (online libraries: Project Gutenberg, a Calibre content
// server, ...): Atom feeds whose entries are either more feeds (navigation)
// or books with download links (acquisition). Only parsing here (no ESP-IDF
// calls: the host tests run it); app_main fetches with http.h.
//
// The catalogues the reader offers are listed in /sd/opds.txt, one per line:
//   Name | URL [| user | password]
// (written with Project Gutenberg when missing; edit it on a PC or add a URL
// on the reader).

#include <string>
#include <vector>

struct OpdsEntry {
    std::string title, author, summary;
    std::string nav;      // a feed to open (resolved URL), or empty
    std::string download; // the book file (resolved URL), or empty
    std::string format;   // "EPUB" or "TXT" for `download`
};

struct OpdsFeed {
    std::string title;
    std::vector<OpdsEntry> entries;
    std::string next;   // the next page of this feed, or empty
    std::string search; // a search URL template ({searchTerms}) or an OpenSearch description URL
    bool search_is_template = false;
};

/** Parse an OPDS (Atom) feed found at `base`; false if it is not one. */
bool ParseOpds(const std::string& xml, const std::string& base, OpdsFeed* out);

/** The Atom URL template ({searchTerms}) of an OpenSearch description, resolved; empty if none. */
std::string OpenSearchTemplate(const std::string& xml, const std::string& base);

/** A search template with the words filled in (and other {params} dropped). */
std::string FillSearch(const std::string& tmpl, const std::string& terms);

struct OpdsCatalog {
    std::string name, url, user, password;
};

/** Parse the catalogue list file's text (lines "Name | URL [| user | password]"; '#' comments). */
std::vector<OpdsCatalog> ParseCatalogs(const std::string& text);
/** The catalogue list file's text for `catalogs`. */
std::string FormatCatalogs(const std::vector<OpdsCatalog>& catalogs);
/** What /sd/opds.txt starts with. */
std::vector<OpdsCatalog> DefaultCatalogs();
