#include "net_util.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

// Position just after `"key"` and the colon, or npos.
size_t ValueAt(const std::string& json, const char* key) {
    const std::string quoted = std::string("\"") + key + "\"";
    for (size_t at = json.find(quoted); at != std::string::npos; at = json.find(quoted, at + 1)) {
        size_t p = at + quoted.size();
        while (p < json.size() && isspace(static_cast<unsigned char>(json[p]))) ++p;
        if (p < json.size() && json[p] == ':') {
            ++p;
            while (p < json.size() && isspace(static_cast<unsigned char>(json[p]))) ++p;
            return p;
        }
    }
    return std::string::npos;
}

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

} // namespace

std::string JsonString(const std::string& json, const char* key) {
    size_t p = ValueAt(json, key);
    if (p == std::string::npos || p >= json.size() || json[p] != '"') return {};
    std::string out;
    for (++p; p < json.size() && json[p] != '"'; ++p) {
        if (json[p] != '\\' || p + 1 >= json.size()) {
            out += json[p];
            continue;
        }
        const char e = json[++p];
        switch (e) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u':
            if (p + 4 < json.size()) {
                unsigned cp = static_cast<unsigned>(strtoul(json.substr(p + 1, 4).c_str(), nullptr, 16));
                p += 4;
                // A surrogate pair.
                if (cp >= 0xD800 && cp < 0xDC00 && p + 6 < json.size() && json[p + 1] == '\\' && json[p + 2] == 'u') {
                    const unsigned lo = static_cast<unsigned>(strtoul(json.substr(p + 3, 4).c_str(), nullptr, 16));
                    if (lo >= 0xDC00 && lo < 0xE000) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                        p += 6;
                    }
                }
                AppendUtf8(out, cp);
            }
            break;
        default: out += e; break; // \" \\ \/
        }
    }
    return out;
}

double JsonNumber(const std::string& json, const char* key, double fallback) {
    const size_t p = ValueAt(json, key);
    if (p == std::string::npos || p >= json.size()) return fallback;
    const char* begin = json.c_str() + p;
    if (*begin == '"') ++begin; // some servers quote numbers
    char* end = nullptr;
    const double v = strtod(begin, &end);
    return end == begin ? fallback : v;
}

std::string JsonQuote(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c < 0x20) {
            char buf[8];
            snprintf(buf, sizeof(buf), "\\u%04x", c);
            out += buf;
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + "\"";
}

std::string UrlOrigin(const std::string& url) {
    const size_t scheme = url.find("://");
    if (scheme == std::string::npos) return {};
    // The host ends at the path, the query or the fragment ("http://h?x=1" is "http://h").
    const size_t path = url.find_first_of("/?#", scheme + 3);
    return path == std::string::npos ? url : url.substr(0, path);
}

std::string ResolveUrl(const std::string& base, const std::string& href) {
    if (href.empty()) return base;
    if (href.find("://") != std::string::npos && href.find("://") < href.find_first_of("/?#")) return href;
    if (href.compare(0, 2, "//") == 0) return base.substr(0, base.find("://") + 1) + href;
    const std::string origin = UrlOrigin(base);
    if (href[0] == '/') return origin + href;
    // Relative: against the base's folder (without its query).
    std::string dir = base.substr(0, base.find_first_of("?#"));
    const size_t slash = dir.rfind('/');
    if (slash != std::string::npos && slash >= origin.size()) dir.resize(slash + 1);
    else dir = origin + "/";
    if (href[0] == '?') return base.substr(0, base.find_first_of("?#")) + href;
    std::string rel = href;
    while (rel.compare(0, 2, "./") == 0) rel.erase(0, 2);
    while (rel.compare(0, 3, "../") == 0) {
        rel.erase(0, 3);
        if (dir.size() > origin.size() + 1) {
            dir.pop_back();
            dir.resize(dir.rfind('/') + 1);
        }
    }
    return dir + rel;
}

std::string UrlEncode(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else if (c == ' ') {
            out += "%20";
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

std::string Base64(const std::string& s) {
    static const char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < s.size(); i += 3) {
        const uint32_t v = static_cast<uint8_t>(s[i]) << 16 | static_cast<uint8_t>(s[i + 1]) << 8 | static_cast<uint8_t>(s[i + 2]);
        out += kTable[v >> 18];
        out += kTable[(v >> 12) & 63];
        out += kTable[(v >> 6) & 63];
        out += kTable[v & 63];
    }
    if (i < s.size()) {
        uint32_t v = static_cast<uint8_t>(s[i]) << 16;
        if (i + 1 < s.size()) v |= static_cast<uint8_t>(s[i + 1]) << 8;
        out += kTable[v >> 18];
        out += kTable[(v >> 12) & 63];
        out += i + 1 < s.size() ? kTable[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

namespace {

bool IsIpv4(const std::string& s) {
    int parts = 0;
    size_t i = 0;
    while (true) {
        size_t digits = 0;
        unsigned v = 0;
        while (i < s.size() && isdigit(static_cast<unsigned char>(s[i])) && digits < 4) {
            v = v * 10 + (s[i] - '0');
            ++i;
            ++digits;
        }
        if (digits == 0 || digits > 3 || v > 255) return false;
        if (++parts == 4) return i == s.size();
        if (i >= s.size() || s[i] != '.') return false;
        ++i;
    }
}

} // namespace

bool HostAllowed(const std::string& host, const std::string& own_hostname) {
    std::string h;
    for (char c : host) h += static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (h.empty()) return false;
    if (h[0] == '[') { // an IPv6 literal, "[::1]:80"
        const size_t close = h.find(']');
        if (close == std::string::npos || close == 1) return false;
        for (size_t i = 1; i < close; ++i) {
            if (!isxdigit(static_cast<unsigned char>(h[i])) && h[i] != ':' && h[i] != '.') return false;
        }
        h.erase(0, close + 1);
        if (h.empty()) return true;
        if (h[0] != ':' || h.size() == 1) return false;
        return h.find_first_not_of("0123456789", 1) == std::string::npos;
    }
    const size_t colon = h.find(':');
    if (colon != std::string::npos) {
        const std::string port = h.substr(colon + 1);
        if (port.empty() || port.find_first_not_of("0123456789") != std::string::npos) return false;
        h.resize(colon);
    }
    if (!h.empty() && h.back() == '.') h.pop_back(); // "name." is the same name
    if (h.empty()) return false;
    if (IsIpv4(h) || h == "localhost") return true;
    std::string own;
    for (char c : own_hostname) own += static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (own.empty() || h.compare(0, own.size(), own) != 0) return false;
    const std::string rest = h.substr(own.size());
    // Suffixes no one can register publicly: a name under them cannot be an attacker's.
    for (const char* local : {"", ".local", ".lan", ".home", ".home.arpa", ".localdomain"}) {
        if (rest == local) return true;
    }
    return false;
}
