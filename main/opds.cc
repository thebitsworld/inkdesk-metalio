#include "opds.h"

#include "net_util.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace {

void AppendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

// XML entities (and the few HTML ones summaries use) decoded.
std::string Unescape(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '&') {
            out += s[i];
            continue;
        }
        const size_t semi = s.find(';', i);
        if (semi == std::string::npos || semi - i > 10) {
            out += '&';
            continue;
        }
        const std::string name = s.substr(i + 1, semi - i - 1);
        if (name == "amp") out += '&';
        else if (name == "lt") out += '<';
        else if (name == "gt") out += '>';
        else if (name == "quot") out += '"';
        else if (name == "apos") out += '\'';
        else if (name == "nbsp") out += ' ';
        else if (!name.empty() && name[0] == '#') {
            const unsigned cp = name.size() > 1 && (name[1] == 'x' || name[1] == 'X')
                                    ? static_cast<unsigned>(strtoul(name.c_str() + 2, nullptr, 16))
                                    : static_cast<unsigned>(strtoul(name.c_str() + 1, nullptr, 10));
            // Beyond Unicode or a lone surrogate ("&#99999999;") would come out as broken UTF-8.
            if (cp > 0 && cp <= 0x10FFFF && (cp < 0xD800 || cp > 0xDFFF)) AppendUtf8(out, cp);
        } else {
            out += s.substr(i, semi - i + 1);
        }
        i = semi;
    }
    return out;
}

// Text without tags, whitespace runs made single spaces, trimmed; block
// tags of an HTML summary become line breaks.
std::string PlainText(const std::string& raw) {
    std::string s = raw;
    // An HTML summary arrives escaped (type="html"): unescape it first so its tags go too.
    if (s.find("&lt;") != std::string::npos) s = Unescape(s);
    std::string out;
    bool space = false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '<') {
            const size_t gt = s.find('>', i);
            if (gt == std::string::npos) break;
            const std::string tag = s.substr(i + 1, std::min<size_t>(gt - i - 1, 4));
            if (tag.compare(0, 2, "br") == 0 || tag.compare(0, 2, "/p") == 0 || tag.compare(0, 3, "/li") == 0 ||
                tag.compare(0, 4, "/div") == 0) {
                while (!out.empty() && out.back() == ' ') out.pop_back();
                if (!out.empty() && out.back() != '\n') out += '\n';
                space = false;
            } // inline tags (b, i, a, span) join the text without a space
            i = gt;
            continue;
        }
        if (isspace(static_cast<unsigned char>(s[i]))) {
            space = !out.empty() && out.back() != '\n';
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += s[i];
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '\n')) out.pop_back();
    return Unescape(out);
}

// Local name of a tag ("atom:entry" -> "entry"); `*closing` set for "</...".
std::string LocalName(const char* p, size_t len, bool* closing) {
    size_t i = 0;
    *closing = len > 0 && p[0] == '/';
    if (*closing) ++i;
    const size_t start = i;
    while (i < len && !isspace(static_cast<unsigned char>(p[i])) && p[i] != '/' && p[i] != '>') ++i;
    std::string name(p + start, i - start);
    const size_t colon = name.find(':');
    return colon == std::string::npos ? name : name.substr(colon + 1);
}

std::string AttrOf(const std::string& tag, const char* name) {
    const size_t n = strlen(name);
    for (size_t p = tag.find(name); p != std::string::npos; p = tag.find(name, p + 1)) {
        if (p > 0 && !isspace(static_cast<unsigned char>(tag[p - 1]))) continue;
        size_t q = p + n;
        while (q < tag.size() && isspace(static_cast<unsigned char>(tag[q]))) ++q;
        if (q >= tag.size() || tag[q] != '=') continue;
        ++q;
        while (q < tag.size() && isspace(static_cast<unsigned char>(tag[q]))) ++q;
        if (q >= tag.size() || (tag[q] != '"' && tag[q] != '\'')) continue;
        const char quote = tag[q];
        const size_t end = tag.find(quote, q + 1);
        if (end == std::string::npos) return {};
        return Unescape(tag.substr(q + 1, end - q - 1));
    }
    return {};
}

struct Link {
    std::string href, rel, type;
};

bool IsAtom(const std::string& type) { return type.find("atom+xml") != std::string::npos; }

bool Contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

} // namespace

bool ParseOpds(const std::string& xml, const std::string& base, OpdsFeed* out) {
    *out = OpdsFeed();
    bool feed = false;
    int entry_depth = 0;
    OpdsEntry entry;
    std::vector<Link> links;
    int author_depth = 0;
    std::string text_of; // element whose text is collected: title, name, summary, content
    size_t text_from = 0;
    auto finish_entry = [&]() {
        // The book file: an EPUB acquisition link first, else plain text.
        for (const char* want : {"epub", "text/plain"}) {
            for (const Link& l : links) {
                if (!entry.download.empty()) break;
                if (Contains(l.rel, "acquisition") && Contains(l.type, want) && !Contains(l.rel, "buy") &&
                    !Contains(l.rel, "borrow") && !Contains(l.rel, "subscribe")) {
                    entry.download = ResolveUrl(base, l.href);
                    entry.format = strcmp(want, "epub") == 0 ? "EPUB" : "TXT";
                }
            }
        }
        // A feed to open: a navigation link (subsection, or any Atom link that is not about the entry itself).
        for (const Link& l : links) {
            if (!entry.nav.empty()) break;
            if (IsAtom(l.type) && !Contains(l.rel, "acquisition") && l.rel != "self" && l.rel != "alternate" &&
                !Contains(l.rel, "image") && !Contains(l.rel, "thumbnail")) {
                entry.nav = ResolveUrl(base, l.href);
            }
        }
        if (entry.nav.empty()) {
            for (const Link& l : links) {
                if (entry.nav.empty() && IsAtom(l.type) && l.rel == "alternate") entry.nav = ResolveUrl(base, l.href);
            }
        }
        if (!entry.title.empty() && (!entry.download.empty() || !entry.nav.empty())) out->entries.push_back(entry);
        entry = OpdsEntry();
        links.clear();
    };
    for (size_t p = xml.find('<'); p != std::string::npos; p = xml.find('<', p + 1)) {
        if (xml.compare(p, 4, "<!--") == 0) {
            const size_t end = xml.find("-->", p);
            if (end == std::string::npos) break;
            p = end;
            continue;
        }
        if (xml.compare(p, 9, "<![CDATA[") == 0) { // keep CDATA text in place for PlainText
            const size_t end = xml.find("]]>", p);
            if (end == std::string::npos) break;
            p = end;
            continue;
        }
        const size_t gt = xml.find('>', p);
        if (gt == std::string::npos) break;
        if (xml[p + 1] == '?' || xml[p + 1] == '!') {
            p = gt;
            continue;
        }
        bool closing = false;
        const std::string tag = xml.substr(p + 1, gt - p - 1);
        const std::string name = LocalName(tag.data(), tag.size(), &closing);
        const bool empty = !tag.empty() && tag.back() == '/';
        if (!text_of.empty()) {
            // Inside a text element: only its own end tag counts (HTML content may hold any tags).
            if (closing && name == text_of) {
                std::string raw = xml.substr(text_from, p - text_from);
                // CDATA sections: their content as is.
                for (size_t c = raw.find("<![CDATA["); c != std::string::npos; c = raw.find("<![CDATA[")) {
                    const size_t e = raw.find("]]>", c);
                    if (e == std::string::npos) break;
                    raw = raw.substr(0, c) + raw.substr(c + 9, e - c - 9) + raw.substr(e + 3);
                }
                const std::string value = PlainText(raw);
                if (entry_depth > 0) {
                    if (name == "title") entry.title = value;
                    else if (name == "name" && entry.author.empty()) entry.author = value;
                    else if ((name == "summary" || name == "content") && entry.summary.empty()) entry.summary = value;
                } else if (name == "title" && out->title.empty()) {
                    out->title = value;
                }
                text_of.clear();
            }
            p = gt;
            continue;
        }
        if (name == "feed") feed = true;
        if (name == "entry") {
            if (closing) {
                if (entry_depth > 0 && --entry_depth == 0) finish_entry();
            } else if (!empty) {
                ++entry_depth;
            }
        } else if (name == "author") {
            author_depth += closing ? -1 : (empty ? 0 : 1);
        } else if (name == "link" && !closing) {
            Link l{AttrOf(tag, "href"), AttrOf(tag, "rel"), AttrOf(tag, "type")};
            if (entry_depth > 0) {
                links.push_back(std::move(l));
            } else if (l.rel == "next" && out->next.empty()) {
                out->next = ResolveUrl(base, l.href);
            } else if (l.rel == "search") {
                // A template link (Atom) wins over an OpenSearch description.
                if (IsAtom(l.type) && Contains(l.href, "{searchTerms}")) {
                    out->search = ResolveUrl(base, l.href);
                    out->search_is_template = true;
                } else if (!out->search_is_template && out->search.empty()) {
                    out->search = ResolveUrl(base, l.href);
                }
            }
        } else if (!closing && !empty &&
                   (name == "title" || (name == "name" && author_depth > 0) || name == "summary" || name == "content")) {
            if (name == "title" || entry_depth > 0) {
                text_of = name;
                text_from = gt + 1;
            }
        }
        p = gt;
    }
    return feed;
}

std::string OpenSearchTemplate(const std::string& xml, const std::string& base) {
    std::string fallback;
    for (size_t p = xml.find('<'); p != std::string::npos; p = xml.find('<', p + 1)) {
        const size_t gt = xml.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = xml.substr(p + 1, gt - p - 1);
        if (LocalName(tag.data(), tag.size(), &closing) != "Url" || closing) continue;
        const std::string tmpl = AttrOf(tag, "template");
        if (tmpl.empty()) continue;
        if (IsAtom(AttrOf(tag, "type"))) return ResolveUrl(base, tmpl);
        if (fallback.empty()) fallback = ResolveUrl(base, tmpl);
    }
    return fallback;
}

std::string FillSearch(const std::string& tmpl, const std::string& terms) {
    std::string out;
    for (size_t i = 0; i < tmpl.size(); ++i) {
        if (tmpl[i] != '{') {
            out += tmpl[i];
            continue;
        }
        const size_t close = tmpl.find('}', i);
        if (close == std::string::npos) {
            out += tmpl.substr(i);
            break;
        }
        std::string param = tmpl.substr(i + 1, close - i - 1);
        if (!param.empty() && param.back() == '?') param.pop_back();
        if (param == "searchTerms") out += UrlEncode(terms);
        else if (param == "startPage") out += "1";
        else if (param == "startIndex") out += "0";
        else if (param == "count") out += "30";
        // Other optional parameters ({language?}, ...) are left empty.
        i = close;
    }
    return out;
}

std::vector<OpdsCatalog> ParseCatalogs(const std::string& text) {
    std::vector<OpdsCatalog> out;
    size_t p = 0;
    while (p < text.size()) {
        size_t nl = text.find('\n', p);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(p, nl - p);
        p = nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::vector<std::string> parts;
        size_t s = 0;
        while (true) {
            const size_t bar = line.find('|', s);
            std::string part = line.substr(s, bar == std::string::npos ? std::string::npos : bar - s);
            while (!part.empty() && isspace(static_cast<unsigned char>(part.back()))) part.pop_back();
            while (!part.empty() && isspace(static_cast<unsigned char>(part.front()))) part.erase(0, 1);
            parts.push_back(part);
            if (bar == std::string::npos) break;
            s = bar + 1;
        }
        if (parts.empty() || parts[0].empty() || parts[0][0] == '#') continue;
        OpdsCatalog c;
        if (parts.size() == 1) { // a bare URL
            c.url = parts[0];
            c.name = UrlOrigin(c.url).empty() ? c.url : UrlOrigin(c.url).substr(UrlOrigin(c.url).find("://") + 3);
        } else {
            c.name = parts[0];
            c.url = parts[1];
            if (parts.size() > 2) c.user = parts[2];
            if (parts.size() > 3) c.password = parts[3];
        }
        if (c.url.find("://") == std::string::npos) continue;
        out.push_back(std::move(c));
    }
    return out;
}

std::string FormatCatalogs(const std::vector<OpdsCatalog>& catalogs) {
    std::string out =
        "# Thư viện sách trực tuyến (OPDS) cho inkdesk, mỗi dòng một thư viện:\n"
        "#   Tên | địa chỉ OPDS | tên đăng nhập | mật khẩu   (hai mục sau nếu cần)\n"
        "# Ví dụ Calibre trên máy tính: Calibre | http://192.168.1.10:8080/opds\n";
    for (const OpdsCatalog& c : catalogs) {
        out += c.name + " | " + c.url;
        if (!c.user.empty() || !c.password.empty()) out += " | " + c.user + " | " + c.password;
        out += "\n";
    }
    return out;
}

std::vector<OpdsCatalog> DefaultCatalogs() {
    return {{"Project Gutenberg", "https://m.gutenberg.org/ebooks.opds/", "", ""}};
}
