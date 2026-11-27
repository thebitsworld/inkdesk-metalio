#include "epub_text.h"

#include "InflateReader.h"
#include "Utf8.h"
#include "htmlEntities.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include <esp_log.h>
#include <esp_timer.h>

#define TAG "Epub"

namespace {

constexpr size_t kMaxEntryBytes = 16 * 1024 * 1024; // one chapter or OPF
constexpr size_t kMaxTextBytes = 24 * 1024 * 1024;  // whole book as text

uint16_t Le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t Le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }

// ---- ZIP (stored and deflate entries, no ZIP64) ------------------------------

class Zip {
public:
    ~Zip() {
        if (f_) fclose(f_);
    }

    bool Open(const std::string& path) {
        f_ = fopen(path.c_str(), "rb");
        if (!f_) return false;
        fseek(f_, 0, SEEK_END);
        const long size = ftell(f_);
        if (size < 22) return false;
        // End of central directory: the last 22 bytes plus up to 64 KB of comment.
        const long tail = size < 65557 ? size : 65557;
        std::vector<uint8_t> buf(static_cast<size_t>(tail));
        fseek(f_, size - tail, SEEK_SET);
        if (fread(buf.data(), 1, buf.size(), f_) != buf.size()) return false;
        long eocd = -1;
        for (long i = tail - 22; i >= 0; --i) {
            if (Le32(&buf[i]) == 0x06054b50) {
                eocd = i;
                break;
            }
        }
        if (eocd < 0) return false;
        const uint32_t cd_size = Le32(&buf[eocd + 12]);
        const uint32_t cd_offset = Le32(&buf[eocd + 16]);
        if (cd_offset == 0xFFFFFFFF || static_cast<long>(cd_offset) + cd_size > size) return false; // ZIP64
        std::vector<uint8_t> cd(cd_size);
        fseek(f_, cd_offset, SEEK_SET);
        if (fread(cd.data(), 1, cd.size(), f_) != cd.size()) return false;
        for (size_t p = 0; p + 46 <= cd.size() && Le32(&cd[p]) == 0x02014b50;) {
            const uint16_t name_len = Le16(&cd[p + 28]);
            const uint16_t extra_len = Le16(&cd[p + 30]);
            const uint16_t comment_len = Le16(&cd[p + 32]);
            if (p + 46 + name_len > cd.size()) break;
            Entry e;
            e.method = Le16(&cd[p + 10]);
            e.csize = Le32(&cd[p + 20]);
            e.usize = Le32(&cd[p + 24]);
            e.local = Le32(&cd[p + 42]);
            entries_[std::string(reinterpret_cast<const char*>(&cd[p + 46]), name_len)] = e;
            p += 46 + name_len + extra_len + comment_len;
        }
        return !entries_.empty();
    }

    bool Read(const std::string& name, std::string& out) const {
        const auto it = entries_.find(name);
        if (it == entries_.end()) return false;
        const Entry& e = it->second;
        if (e.usize > kMaxEntryBytes || e.csize > kMaxEntryBytes) return false;
        uint8_t local[30];
        fseek(f_, e.local, SEEK_SET);
        if (fread(local, 1, sizeof(local), f_) != sizeof(local) || Le32(local) != 0x04034b50) return false;
        fseek(f_, e.local + 30 + Le16(&local[26]) + Le16(&local[28]), SEEK_SET);
        std::string data(e.csize, '\0');
        if (fread(data.data(), 1, data.size(), f_) != data.size()) return false;
        if (e.method == 0) {
            out = std::move(data);
            return true;
        }
        if (e.method != 8) return false;
        out.assign(e.usize, '\0');
        if (e.usize == 0) return true;
        InflateReader inflate;
        inflate.init();
        inflate.setSource(reinterpret_cast<const uint8_t*>(data.data()), data.size());
        return inflate.read(reinterpret_cast<uint8_t*>(out.data()), out.size());
    }

private:
    struct Entry {
        uint16_t method = 0;
        uint32_t csize = 0, usize = 0, local = 0;
    };
    FILE* f_ = nullptr;
    std::unordered_map<std::string, Entry> entries_;
};

// ---- Paths --------------------------------------------------------------------

std::string DirOf(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? "" : path.substr(0, slash + 1);
}

std::string PercentDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

// Resolve an href against a directory inside the archive ("a/b/" + "../c.xhtml#x" -> "a/c.xhtml").
std::string ResolveHref(const std::string& dir, std::string href) {
    const size_t hash = href.find('#');
    if (hash != std::string::npos) href.resize(hash);
    href = PercentDecode(href);
    std::vector<std::string> parts;
    const std::string full = href.empty() || href[0] != '/' ? dir + href : href.substr(1);
    size_t start = 0;
    while (start <= full.size()) {
        size_t end = full.find('/', start);
        if (end == std::string::npos) end = full.size();
        const std::string part = full.substr(start, end - start);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        start = end + 1;
    }
    std::string out;
    for (const std::string& p : parts) out += (out.empty() ? "" : "/") + p;
    return out;
}

// ---- Minimal tag helpers --------------------------------------------------------

// Lower-case local name of a tag body ("opf:item id=..." -> "item"), and whether it closes.
std::string TagName(const char* body, size_t len, bool* closing) {
    size_t i = 0;
    *closing = false;
    if (i < len && body[i] == '/') {
        *closing = true;
        ++i;
    }
    std::string name;
    for (; i < len; ++i) {
        const char c = body[i];
        if (isspace(static_cast<unsigned char>(c)) || c == '/' || c == '>') break;
        if (c == ':') {
            name.clear(); // drop the namespace prefix
            continue;
        }
        name += static_cast<char>(tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

std::string Attr(const std::string& tag, const char* name) {
    const size_t n = strlen(name);
    for (size_t p = tag.find(name); p != std::string::npos; p = tag.find(name, p + 1)) {
        const bool starts = p > 0 && (isspace(static_cast<unsigned char>(tag[p - 1])) || tag[p - 1] == ':');
        size_t q = p + n;
        while (q < tag.size() && isspace(static_cast<unsigned char>(tag[q]))) ++q;
        if (!starts || q >= tag.size() || tag[q] != '=') continue;
        ++q;
        while (q < tag.size() && isspace(static_cast<unsigned char>(tag[q]))) ++q;
        if (q >= tag.size()) return {};
        const char quote = tag[q];
        if (quote != '"' && quote != '\'') return {};
        const size_t end = tag.find(quote, q + 1);
        return end == std::string::npos ? std::string() : tag.substr(q + 1, end - q - 1);
    }
    return {};
}

// Decode "&...;" at s[i]; appends UTF-8 and returns the index after it, or i if not an entity.
size_t DecodeEntity(const std::string& s, size_t i, std::string& out) {
    const size_t semi = s.find(';', i);
    if (semi == std::string::npos || semi - i > 12) return i;
    if (s[i + 1] == '#') {
        uint32_t cp = 0;
        const bool hex = semi > i + 2 && (s[i + 2] == 'x' || s[i + 2] == 'X');
        const std::string digits = s.substr(i + (hex ? 3 : 2), semi - i - (hex ? 3 : 2));
        if (digits.empty()) return i;
        cp = static_cast<uint32_t>(strtoul(digits.c_str(), nullptr, hex ? 16 : 10));
        if (cp == 0 || cp > 0x10FFFF) return i;
        utf8AppendCodepoint(cp, out);
        return semi + 1;
    }
    if (const char* v = lookupHtmlEntity(s.data() + i, semi - i + 1)) {
        out += v;
        return semi + 1;
    }
    return i;
}

std::string DecodeText(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '&') {
            const size_t next = DecodeEntity(s, i, out);
            if (next != i) {
                i = next;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

bool IsBlockTag(const std::string& n) {
    static const char* const kBlocks[] = {"p", "div", "br", "hr", "li", "ul", "ol", "dl", "dt", "dd", "blockquote",
                                          "section", "article", "header", "footer", "aside", "nav", "figure",
                                          "figcaption", "table", "tr", "pre", "h1", "h2", "h3", "h4", "h5", "h6",
                                          "body", "main", "address", "center"};
    for (const char* b : kBlocks) {
        if (n == b) return true;
    }
    return false;
}

// ---- XHTML chapter to paragraphs --------------------------------------------------

class TextBuilder {
public:
    explicit TextBuilder(std::string& out) : out_(out) {}

    void Char(char c) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            pending_space_ = true;
            return;
        }
        if (pending_space_ && !para_.empty()) para_ += ' ';
        pending_space_ = false;
        para_ += c;
    }
    void Str(const std::string& s) {
        for (char c : s) Char(c);
    }
    void Break() {
        if (!para_.empty() && out_.size() < kMaxTextBytes) {
            out_ += para_;
            out_ += '\n';
        }
        para_.clear();
        pending_space_ = false;
    }

private:
    std::string& out_;
    std::string para_;
    bool pending_space_ = false;
};

void XhtmlToText(const std::string& html, std::string& out) {
    TextBuilder tb(out);
    const size_t n = html.size();
    for (size_t i = 0; i < n;) {
        const char c = html[i];
        if (c == '<') {
            if (html.compare(i, 4, "<!--") == 0) {
                const size_t end = html.find("-->", i + 4);
                i = end == std::string::npos ? n : end + 3;
                continue;
            }
            if (html.compare(i, 9, "<![CDATA[") == 0) {
                const size_t end = html.find("]]>", i + 9);
                tb.Str(html.substr(i + 9, (end == std::string::npos ? n : end) - i - 9));
                i = end == std::string::npos ? n : end + 3;
                continue;
            }
            const size_t gt = html.find('>', i + 1);
            if (gt == std::string::npos) break;
            if (html[i + 1] == '!' || html[i + 1] == '?') {
                i = gt + 1;
                continue;
            }
            bool closing = false;
            const std::string name = TagName(html.data() + i + 1, gt - i - 1, &closing);
            const bool self_closing = html[gt - 1] == '/';
            i = gt + 1;
            if (!closing && !self_closing &&
                (name == "head" || name == "script" || name == "style" || name == "svg")) {
                // Skip the whole element (an <svg> usually only wraps a cover image).
                const std::string close = "</";
                size_t end = i;
                while (true) {
                    end = html.find(close, end);
                    if (end == std::string::npos) break;
                    bool cl = false;
                    const size_t egt = html.find('>', end);
                    if (egt == std::string::npos) {
                        end = std::string::npos;
                        break;
                    }
                    if (TagName(html.data() + end + 1, egt - end - 1, &cl) == name) {
                        end = egt + 1;
                        break;
                    }
                    end = egt + 1;
                }
                i = end == std::string::npos ? n : end;
                continue;
            }
            if (IsBlockTag(name)) tb.Break();
            continue;
        }
        if (c == '&') {
            std::string decoded;
            const size_t next = DecodeEntity(html, i, decoded);
            if (next != i) {
                tb.Str(decoded);
                i = next;
                continue;
            }
        }
        tb.Char(c);
        ++i;
    }
    tb.Break();
}

std::string ElementText(const std::string& xml, const char* local_name) {
    // First <prefix:local_name ...>text</...> in the document.
    for (size_t p = xml.find('<'); p != std::string::npos; p = xml.find('<', p + 1)) {
        const size_t gt = xml.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        if (TagName(xml.data() + p + 1, gt - p - 1, &closing) == local_name && !closing) {
            const size_t end = xml.find('<', gt);
            if (end == std::string::npos) break;
            return DecodeText(xml.substr(gt + 1, end - gt - 1));
        }
    }
    return {};
}

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

} // namespace

bool EpubToText(const std::string& path, EpubText& out) {
    const int64_t t0 = esp_timer_get_time();
    Zip zip;
    if (!zip.Open(path)) {
        ESP_LOGW(TAG, "%s: not a readable ZIP", path.c_str());
        return false;
    }
    std::string container;
    if (!zip.Read("META-INF/container.xml", container)) {
        ESP_LOGW(TAG, "%s: no META-INF/container.xml", path.c_str());
        return false;
    }
    std::string opf_path;
    for (size_t p = container.find('<'); p != std::string::npos && opf_path.empty(); p = container.find('<', p + 1)) {
        const size_t gt = container.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = container.substr(p + 1, gt - p - 1);
        if (TagName(tag.data(), tag.size(), &closing) == "rootfile") opf_path = Attr(tag, "full-path");
    }
    std::string opf;
    if (opf_path.empty() || !zip.Read(opf_path, opf)) {
        ESP_LOGW(TAG, "%s: package document missing (%s)", path.c_str(), opf_path.c_str());
        return false;
    }
    const std::string opf_dir = DirOf(opf_path);

    // Manifest (id -> href) and spine (ordered idrefs).
    std::unordered_map<std::string, std::string> manifest;
    std::vector<std::string> spine;
    for (size_t p = opf.find('<'); p != std::string::npos; p = opf.find('<', p + 1)) {
        const size_t gt = opf.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = opf.substr(p + 1, gt - p - 1);
        const std::string name = TagName(tag.data(), tag.size(), &closing);
        if (closing) continue;
        if (name == "item") {
            manifest[Attr(tag, "id")] = Attr(tag, "href");
        } else if (name == "itemref") {
            spine.push_back(Attr(tag, "idref"));
        }
    }
    out.title = Trim(ElementText(opf, "title"));
    out.text.clear();
    out.chapters = 0;
    for (const std::string& idref : spine) {
        const auto it = manifest.find(idref);
        if (it == manifest.end()) continue;
        const std::string entry = ResolveHref(opf_dir, it->second);
        std::string html;
        if (!zip.Read(entry, html)) {
            ESP_LOGW(TAG, "chapter %s unreadable", entry.c_str());
            continue;
        }
        const size_t before = out.text.size();
        XhtmlToText(html, out.text);
        if (out.text.size() > before) {
            out.text += '\n'; // blank line between chapters
            ++out.chapters;
        }
        if (out.text.size() >= kMaxTextBytes) break;
    }
    ESP_LOGI(TAG, "\"%s\": %d chapters of %u, %u bytes of text in %lld ms", out.title.c_str(), out.chapters,
             static_cast<unsigned>(spine.size()), static_cast<unsigned>(out.text.size()),
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    return !out.text.empty();
}
