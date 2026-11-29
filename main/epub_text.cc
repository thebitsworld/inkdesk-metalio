#include "epub_text.h"

#include "InflateReader.h"
#include "Utf8.h"
#include "htmlEntities.h"
#include "image_gray.h"
#include "text_page.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_timer.h>

#define TAG "Epub"

namespace {

constexpr size_t kMaxEntryBytes = 16 * 1024 * 1024; // one chapter or OPF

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

    /** Uncompressed size of an entry, or 0 if it is missing. */
    size_t Size(const std::string& name) const {
        const auto it = entries_.find(name);
        return it == entries_.end() ? 0 : it->second.usize;
    }

    bool Read(const std::string& name, std::string& out) const {
        const auto it = entries_.find(name);
        if (it == entries_.end()) return false;
        const Entry& e = it->second;
        if (e.usize > kMaxEntryBytes || e.csize > kMaxEntryBytes) return false;
        // The compressed and the inflated data are in memory at once, and a
        // failed allocation aborts: skip an entry that cannot fit.
        const size_t need = static_cast<size_t>(e.csize) + (e.method == 0 ? 0 : e.usize);
        if (need + 64 * 1024 > heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)) return false;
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
        if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return i;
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

// Candidate TOC entries gathered while converting, in text order.
struct Outline {
    std::vector<TocEntry> headings; // h1-h4
    std::vector<TocEntry> titles;   // paragraphs that look like chapter titles
    std::vector<std::pair<size_t, std::string>> note_refs; // mark offset -> "entry#id"
    size_t ascii_letters = 0, other_chars = 0;              // to tell English text
};

// Builds one chapter's text in `out`; `base` is the book offset of out[0].
class TextBuilder {
public:
    TextBuilder(std::string& out, size_t base, Outline& outline) : out_(out), base_(base), outline_(outline) {}

    // Paragraphs are NFC-composed here, so offsets recorded during the
    // conversion (anchors, TOC) stay valid in the final text.
    void Char(char c) {
        if (static_cast<unsigned char>(c) < 0x20) { // whitespace and control characters
            pending_space_ = true;
            return;
        }
        if (pending_space_ && !para_.empty()) para_ += ' ';
        pending_space_ = false;
        // A style change is written right before the next non-space
        // character, so a mark starts or sits inside a word, never alone
        // between spaces (a zero-width "word" would widen the gap).
        if (c != ' ' && !heading_ && style_ != emitted_style_) {
            AppendStyleMark(para_, style_);
            emitted_style_ = style_;
        }
        if (c != ' ' && pending_note_) { // the note mark goes right before the reference's text
            para_ += kNoteMark;
            pending_note_ = false;
        }
        if (isalpha(static_cast<unsigned char>(c)) && static_cast<unsigned char>(c) < 0x80) {
            ++outline_.ascii_letters;
        } else if (static_cast<unsigned char>(c) >= 0xC0) { // first byte of a non-ASCII character
            ++outline_.other_chars;
        }
        para_ += c;
    }
    /** Style of the text that follows (TextStyle). */
    void SetStyle(int style) { style_ = style; }
    /** The text that follows is a reference to the note at `key` ("entry#id"). */
    void NoteRef(std::string key) {
        if (heading_) return;
        if (pending_note_ && !note_keys_.empty()) note_keys_.pop_back(); // the previous one had no text
        note_keys_.push_back(std::move(key));
        pending_note_ = true;
    }
    void Str(const std::string& s) {
        for (char c : s) Char(c);
    }
    void Break() {
        if (!para_.empty()) {
            const std::string composed = utf8ComposeNfc(para_);
            // Never grow past the capacity reserved up front: a reallocation
            // of a large string can fail (and abort) on the device.
            if (out_.size() + composed.size() + sizeof(kHeadingMark) + 1 <= out_.capacity()) {
                const size_t at = Pos();
                if (heading_) {
                    out_ += kHeadingMark;
                    outline_.headings.push_back({at, 0, composed});
                } else {
                    std::string plain = StripStyleMarks(composed);
                    if (LooksLikeChapterTitle(plain)) outline_.titles.push_back({at, 0, std::move(plain)});
                    // Note marks, in order, take the queued note keys.
                    size_t k = 0;
                    for (size_t m = composed.find(kNoteMark); m != std::string::npos && k < note_keys_.size();
                         m = composed.find(kNoteMark, m + 3)) {
                        outline_.note_refs.push_back({at + m, std::move(note_keys_[k++])});
                    }
                }
                out_ += composed;
                out_ += '\n';
            } else {
                truncated_ = true;
            }
        }
        para_.clear();
        pending_space_ = false;
        heading_ = false;
        emitted_style_ = kStyleRegular; // every paragraph starts regular
        pending_note_ = false;
        note_keys_.clear();
    }
    void StartHeading() {
        Break();
        heading_ = true;
    }
    /** A line of its own (a picture paragraph). */
    void Block(const std::string& line) {
        const bool heading = heading_;
        Break();
        // + 2: the chapter's closing '\n' must still fit (see Break).
        if (out_.size() + line.size() + 2 <= out_.capacity()) {
            out_ += line;
            out_ += '\n';
        } else {
            truncated_ = true;
        }
        heading_ = heading; // a picture inside a heading leaves the heading going
    }
    size_t Pos() const { return base_ + out_.size(); }
    static bool Truncated() { return truncated_; }
    static void ResetTruncated() { truncated_ = false; }

private:
    static inline bool truncated_ = false;
    std::string& out_;
    const size_t base_;
    Outline& outline_;
    std::string para_;
    bool pending_space_ = false;
    bool heading_ = false;
    int style_ = kStyleRegular;         // style of the text being read
    int emitted_style_ = kStyleRegular; // style in effect at the end of para_
    bool pending_note_ = false;         // a note reference starts at the next character
    std::vector<std::string> note_keys_; // note keys of this paragraph's references
};

// ---- Italic / bold from tags, CSS classes and style attributes ------------------

enum : uint8_t { kItalic = 1, kBold = 2 };
using ClassStyles = std::unordered_map<std::string, uint8_t>; // class name -> kItalic | kBold

// Style flags set by CSS declarations ("font-style: italic; font-weight: bold").
uint8_t DeclStyle(const std::string& decls) {
    uint8_t flags = 0;
    std::string d;
    for (char c : decls) d += static_cast<char>(tolower(static_cast<unsigned char>(c)));
    for (size_t p = 0; (p = d.find("font-", p)) != std::string::npos; ++p) {
        const size_t colon = d.find(':', p);
        if (colon == std::string::npos) break;
        std::string prop = d.substr(p, colon - p);
        while (!prop.empty() && isspace(static_cast<unsigned char>(prop.back()))) prop.pop_back();
        size_t v = colon + 1;
        while (v < d.size() && isspace(static_cast<unsigned char>(d[v]))) ++v;
        const size_t vend = d.find_first_of(";}", v);
        const std::string value = d.substr(v, (vend == std::string::npos ? d.size() : vend) - v);
        if (prop == "font-style" && (value.compare(0, 6, "italic") == 0 || value.compare(0, 7, "oblique") == 0)) {
            flags |= kItalic;
        } else if (prop == "font-weight" &&
                   (value.compare(0, 4, "bold") == 0 ||
                    (value.size() >= 3 && value[0] >= '6' && value[0] <= '9' &&
                     isdigit(static_cast<unsigned char>(value[1]))))) {
            flags |= kBold;
        }
    }
    return flags;
}

std::string Trim(const std::string& s);
std::string CleanLabel(const std::string& raw);

// Rules whose selectors are a plain class (".c4", "span.c4"); others are ignored.
void ParseCss(const std::string& css, ClassStyles& out) {
    size_t p = 0;
    while (p < css.size()) {
        if (css.compare(p, 2, "/*") == 0) {
            const size_t e = css.find("*/", p + 2);
            p = e == std::string::npos ? css.size() : e + 2;
            continue;
        }
        const size_t open = css.find('{', p);
        if (open == std::string::npos) break;
        const size_t comment = css.find("/*", p);
        if (comment != std::string::npos && comment < open) { // comment before the selector
            p = comment;
            continue;
        }
        const std::string selectors = css.substr(p, open - p);
        if (selectors.find('@') != std::string::npos) { // @media, @font-face, @page: skip the block
            int depth = 0;
            size_t q = open;
            for (; q < css.size(); ++q) {
                if (css[q] == '{') ++depth;
                if (css[q] == '}' && --depth == 0) break;
            }
            p = q + 1;
            continue;
        }
        const size_t close = css.find('}', open);
        if (close == std::string::npos) break;
        const uint8_t flags = DeclStyle(css.substr(open + 1, close - open - 1));
        if (flags) {
            size_t s = 0;
            while (s <= selectors.size()) {
                size_t e = selectors.find(',', s);
                if (e == std::string::npos) e = selectors.size();
                const std::string sel = Trim(selectors.substr(s, e - s));
                const size_t dot = sel.find('.');
                bool simple = dot != std::string::npos && dot + 1 < sel.size();
                for (size_t i = 0; simple && i < sel.size(); ++i) {
                    const char c = sel[i];
                    if (i != dot) simple = isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_';
                }
                if (simple) out[sel.substr(dot + 1)] |= flags;
                s = e + 1;
            }
        }
        p = close + 1;
    }
}

bool IsVoidTag(const std::string& n) {
    static const char* const kVoid[] = {"br",   "hr",   "img", "image",  "meta",  "link",  "input", "col",
                                        "area", "base", "wbr", "source", "param", "embed", "track"};
    for (const char* v : kVoid) {
        if (n == v) return true;
    }
    return false;
}

// Style flags an opening tag adds: the tag itself, its classes and its style attribute.
uint8_t TagStyle(const std::string& name, const std::string& tag, const ClassStyles& classes) {
    uint8_t flags = 0;
    if (name == "i" || name == "em" || name == "cite" || name == "dfn" || name == "var") flags |= kItalic;
    if (name == "b" || name == "strong") flags |= kBold;
    if (!classes.empty()) {
        const std::string cls = Attr(tag, "class");
        size_t s = 0;
        while (s < cls.size()) {
            while (s < cls.size() && isspace(static_cast<unsigned char>(cls[s]))) ++s;
            size_t e = s;
            while (e < cls.size() && !isspace(static_cast<unsigned char>(cls[e]))) ++e;
            if (e > s) {
                const auto it = classes.find(cls.substr(s, e - s));
                if (it != classes.end()) flags |= it->second;
            }
            s = e;
        }
    }
    const std::string inline_style = Attr(tag, "style");
    if (!inline_style.empty()) flags |= DeclStyle(inline_style);
    return flags;
}

// Open elements and the italic/bold they contribute.
class StyleStack {
public:
    void Open(const std::string& name, uint8_t flags) {
        if (stack_.size() >= 64) return; // pathological nesting: ignore deeper styles
        stack_.push_back({name, flags});
        if (flags & kItalic) ++italic_;
        if (flags & kBold) ++bold_;
    }
    void Close(const std::string& name) {
        for (size_t i = stack_.size(); i-- > 0;) {
            if (stack_[i].name != name) continue;
            while (stack_.size() > i) { // also closes elements left open inside it
                if (stack_.back().flags & kItalic) --italic_;
                if (stack_.back().flags & kBold) --bold_;
                stack_.pop_back();
            }
            return;
        }
    }
    int Style() const { return (italic_ ? kStyleItalic : 0) | (bold_ ? kStyleBold : 0); }
    bool Inside(const char* name) const {
        for (const Element& e : stack_) {
            if (e.name == name) return true;
        }
        return false;
    }

private:
    struct Element {
        std::string name;
        uint8_t flags;
    };
    std::vector<Element> stack_;
    int italic_ = 0, bold_ = 0;
};
static_assert((kStyleItalic | kStyleBold) == kStyleBoldItalic, "style bits");

bool IsHeadingTag(const std::string& n) {
    return n == "h1" || n == "h2" || n == "h3" || n == "h4";
}

using AnchorMap = std::unordered_map<std::string, size_t>;

// Appends one chapter to `out`, whose first byte is at book offset `base`.
// `entry` is the chapter's path in the archive; every id="..." is recorded
// in `anchors` as "entry#id" -> book offset of the paragraph it falls in.
// Picture paragraph for an image path in the archive, or "" to leave it out.
using ImageFn = std::function<std::string(const std::string& archive_path)>;

// A chapter made of pictures only (a cover, a full-page illustration): give
// each picture a page of its own ('!' at the end of its line). The chapter
// buffer has spare capacity for this (one byte per line). The chapter starts
// at book offset `base`; its anchors (`entry`#id) move with the added bytes.
void MarkOwnPagePictures(std::string& chapter, size_t base, const std::string& entry, AnchorMap& anchors) {
    size_t lines = 0;
    for (size_t p = 0; p < chapter.size();) {
        size_t nl = chapter.find('\n', p);
        if (nl == std::string::npos) nl = chapter.size();
        if (nl > p) {
            if (chapter.compare(p, sizeof(kImageMark) - 1, kImageMark) != 0) return; // has text
            ++lines;
        }
        p = nl + 1;
    }
    if (lines == 0 || chapter.size() + lines + 1 > chapter.capacity()) return; // + 1: the closing '\n'
    std::string marked;
    marked.reserve(chapter.capacity());
    std::vector<size_t> flags; // chapter offsets where a '!' went in (the ends of picture lines)
    flags.reserve(lines);
    for (size_t p = 0; p < chapter.size();) {
        size_t nl = chapter.find('\n', p);
        if (nl == std::string::npos) nl = chapter.size();
        marked.append(chapter, p, nl - p);
        if (nl > p) {
            marked += '!';
            flags.push_back(nl);
        }
        if (nl < chapter.size()) marked += '\n';
        p = nl + 1;
    }
    // An anchor at chapter offset q is now after every '!' put in before q.
    const std::string prefix = entry + "#";
    for (auto& [key, offset] : anchors) {
        if (offset < base || offset > base + chapter.size() || key.compare(0, prefix.size(), prefix) != 0) continue;
        offset += static_cast<size_t>(std::lower_bound(flags.begin(), flags.end(), offset - base) - flags.begin());
    }
    chapter.swap(marked);
}

void XhtmlToText(const std::string& html, std::string& out, size_t base, const std::string& entry,
                 AnchorMap& anchors, Outline& outline, const ClassStyles& classes, const ImageFn& image) {
    TextBuilder tb(out, base, outline);
    StyleStack styles;
    const std::string dir = DirOf(entry);
    auto picture = [&](const std::string& tag, const char* attr) {
        if (!image) return;
        const std::string src = Attr(tag, attr);
        if (src.empty() || src.compare(0, 5, "data:") == 0) return;
        const std::string line = image(ResolveHref(dir, src));
        if (!line.empty()) tb.Block(line);
    };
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
            // Block tags end the current paragraph first, so an id on them
            // points at the paragraph that follows.
            if (IsHeadingTag(name) && !closing && !self_closing) {
                tb.StartHeading();
            } else if (IsBlockTag(name)) {
                tb.Break();
            }
            const bool skipped = name == "head" || name == "script" || name == "style" || name == "svg";
            if (!closing) {
                const std::string tag = html.substr(i + 1, gt - i - 1);
                const std::string id = Attr(tag, "id");
                if (!id.empty()) anchors.emplace(entry + "#" + id, tb.Pos());
                if (!self_closing && !skipped && !IsVoidTag(name)) {
                    styles.Open(name, TagStyle(name, tag, classes));
                    tb.SetStyle(styles.Style());
                }
                if (name == "img") picture(tag, "src");
                if (name == "a" && !self_closing) {
                    // A footnote reference: a link to an anchor whose text is a
                    // short marker ("1", "*", "[12]"), in <sup> or marked as a note.
                    const std::string href = Attr(tag, "href");
                    const size_t hash = href.find('#');
                    if (hash != std::string::npos && hash + 1 < href.size()) {
                        std::string kind = Attr(tag, "type") + " " + Attr(tag, "class") + " " + Attr(tag, "role");
                        for (char& ch : kind) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
                        const bool noteish = kind.find("note") != std::string::npos ||
                                             kind.find("footnote") != std::string::npos ||
                                             kind.find("fnref") != std::string::npos;
                        // The marker's text up to the next closing tag, looked for
                        // nearby only (a marker is short): a link far from any
                        // closing tag would make each one scan the rest of the chapter.
                        const size_t near = std::min<size_t>(512, n - gt - 1);
                        const size_t rel = std::string_view(html.data() + gt + 1, near).find("</");
                        const std::string label =
                            rel == std::string_view::npos ? std::string() : CleanLabel(html.substr(gt + 1, rel));
                        if (!label.empty() && label.size() <= 6 && (noteish || styles.Inside("sup"))) {
                            const std::string file =
                                hash == 0 ? entry : ResolveHref(dir, href.substr(0, hash));
                            tb.NoteRef(file + "#" + PercentDecode(href.substr(hash + 1)));
                        }
                    }
                }
            } else {
                styles.Close(name);
                tb.SetStyle(styles.Style());
            }
            i = gt + 1;
            if (!closing && !self_closing && skipped) {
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
                const size_t stop = end == std::string::npos ? n : end;
                if (name == "svg") { // keep the pictures it wraps (usually the cover)
                    for (size_t p = html.find('<', i), pgt = 0; p != std::string::npos && p < stop; p = html.find('<', pgt + 1)) {
                        pgt = html.find('>', p);
                        if (pgt == std::string::npos || pgt > stop) break;
                        bool cl = false;
                        if (TagName(html.data() + p + 1, pgt - p - 1, &cl) == "image" && !cl) {
                            picture(html.substr(p + 1, pgt - p - 1), "href");
                        }
                    }
                }
                i = stop;
                continue;
            }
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
    for (size_t p = xml.find('<'), gt = 0; p != std::string::npos; p = xml.find('<', gt + 1)) {
        gt = xml.find('>', p);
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

// Text of a label: tags stripped, entities decoded, whitespace collapsed, NFC.
std::string CleanLabel(const std::string& raw) {
    std::string text;
    for (size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '<') {
            const size_t gt = raw.find('>', i);
            if (gt == std::string::npos) break;
            i = gt;
            text += ' ';
            continue;
        }
        text += raw[i];
    }
    text = DecodeText(text);
    std::string out;
    bool space = false;
    for (char c : text) {
        if (static_cast<unsigned char>(c) <= 0x20) {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += c;
    }
    return utf8ComposeNfc(out);
}

struct TocLink {
    std::string href; // as written, relative to the TOC document
    std::string label;
    int depth;
};

// EPUB 3 navigation document: <nav epub:type="toc"> <ol><li><a href>label</a>.
std::vector<TocLink> ParseNav(const std::string& doc) {
    std::vector<TocLink> links;
    size_t start = std::string::npos;
    for (size_t p = doc.find('<'), gt = 0; p != std::string::npos; p = doc.find('<', gt + 1)) {
        gt = doc.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = doc.substr(p + 1, gt - p - 1);
        if (TagName(tag.data(), tag.size(), &closing) != "nav" || closing) continue;
        if (start == std::string::npos) start = gt + 1; // first nav as a fallback
        if (Attr(tag, "type").find("toc") != std::string::npos) {
            start = gt + 1;
            break;
        }
    }
    if (start == std::string::npos) return links;
    int depth = 0;
    for (size_t p = doc.find('<', start), gt = 0; p != std::string::npos; p = doc.find('<', std::max(p, gt) + 1)) {
        gt = doc.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = doc.substr(p + 1, gt - p - 1);
        const std::string name = TagName(tag.data(), tag.size(), &closing);
        if (name == "nav" && closing) break;
        if (name == "ol") {
            depth += closing ? -1 : 1;
        } else if (name == "a" && !closing) {
            const size_t end = doc.find("</", gt);
            size_t close = end;
            // Labels may contain inline tags: find the matching </a>.
            while (close != std::string::npos) {
                bool cl = false;
                const size_t cgt = doc.find('>', close);
                if (cgt == std::string::npos) break;
                if (TagName(doc.data() + close + 1, cgt - close - 1, &cl) == "a" && cl) break;
                close = doc.find("</", cgt);
            }
            if (close == std::string::npos) break;
            links.push_back({Attr(tag, "href"), CleanLabel(doc.substr(gt + 1, close - gt - 1)), depth > 0 ? depth - 1 : 0});
            p = close;
        }
    }
    return links;
}

// EPUB 2 NCX: <navPoint><navLabel><text>label</text></navLabel><content src=.../>.
std::vector<TocLink> ParseNcx(const std::string& doc) {
    std::vector<TocLink> links;
    int depth = 0;
    std::string label;
    for (size_t p = doc.find('<'), gt = 0; p != std::string::npos; p = doc.find('<', gt + 1)) {
        gt = doc.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = doc.substr(p + 1, gt - p - 1);
        const std::string name = TagName(tag.data(), tag.size(), &closing);
        if (name == "navmap" && closing) break;
        if (name == "navpoint") {
            if (closing) {
                --depth;
            } else if (tag.back() != '/') {
                ++depth;
            }
        } else if (name == "text" && !closing) {
            const size_t end = doc.find('<', gt);
            if (end == std::string::npos) break;
            label = CleanLabel(doc.substr(gt + 1, end - gt - 1));
        } else if (name == "content" && !closing && depth > 0) {
            links.push_back({Attr(tag, "src"), label, depth - 1});
        }
    }
    return links;
}

} // namespace

bool EpubToText(const std::string& path, FILE* text_out, EpubText& out, FILE* image_out) {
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
    for (size_t p = container.find('<'), gt = 0; p != std::string::npos && opf_path.empty(); p = container.find('<', gt + 1)) {
        gt = container.find('>', p);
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

    // Manifest (id -> href, type, properties) and spine (ordered idrefs).
    struct Item {
        std::string href, type, props;
    };
    std::unordered_map<std::string, Item> manifest;
    std::vector<std::string> spine;
    std::string ncx_id;
    std::string cover_id; // EPUB 2: <meta name="cover" content="id">
    for (size_t p = opf.find('<'), gt = 0; p != std::string::npos; p = opf.find('<', gt + 1)) {
        gt = opf.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = opf.substr(p + 1, gt - p - 1);
        const std::string name = TagName(tag.data(), tag.size(), &closing);
        if (closing) continue;
        if (name == "item") {
            manifest[Attr(tag, "id")] = {Attr(tag, "href"), Attr(tag, "media-type"), Attr(tag, "properties")};
        } else if (name == "itemref") {
            spine.push_back(Attr(tag, "idref"));
        } else if (name == "spine") {
            ncx_id = Attr(tag, "toc");
        } else if (name == "meta" && Attr(tag, "name") == "cover") {
            cover_id = Attr(tag, "content");
        }
    }
    out.title = Trim(ElementText(opf, "title"));
    out.text_size = 0;
    out.chapters = 0;
    out.toc.clear();
    // One chapter buffer, reserved once for the largest chapter. The XHTML is
    // an upper bound for its text (tags and entities only shrink); "+ 4 per
    // KB" covers the heading marks and newlines that replace tags.
    size_t largest_html = 0;
    for (const std::string& idref : spine) {
        const auto it = manifest.find(idref);
        if (it == manifest.end()) continue;
        const size_t size = zip.Size(ResolveHref(opf_dir, it->second.href));
        // Larger entries are never read (Zip::Read); their claimed size would overflow the sums below.
        if (size > largest_html && size <= kMaxEntryBytes) largest_html = size;
    }
    const size_t want = largest_html + largest_html / 256 + 4096;
    const size_t free_block = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    // The chapter's XHTML (compressed and inflated) is in memory at the same time.
    if (want + 2 * largest_html + 512 * 1024 > free_block) {
        ESP_LOGW(TAG, "%s: largest chapter is %u KB, largest free block %u KB", path.c_str(),
                 static_cast<unsigned>(largest_html / 1024), static_cast<unsigned>(free_block / 1024));
        return false;
    }
    // Italic/bold classes from the book's stylesheets (Calibre books style
    // with classes rather than <i>/<b>).
    ClassStyles classes;
    for (const auto& [id, item] : manifest) {
        if (item.type != "text/css") continue;
        std::string css;
        if (zip.Size(ResolveHref(opf_dir, item.href)) <= 512 * 1024 && zip.Read(ResolveHref(opf_dir, item.href), css)) {
            ParseCss(css, classes);
        }
    }
    // Pictures: decoded once each (a book may reuse one), appended to image_out.
    std::unordered_map<std::string, std::string> picture_lines;
    int64_t image_us = 0;
    ImageFn image;
    if (image_out) {
        image = [&](const std::string& archive_path) -> std::string {
            const auto known = picture_lines.find(archive_path);
            if (known != picture_lines.end()) return known->second;
            std::string& line = picture_lines[archive_path]; // "" also remembers a failure
            const size_t size = zip.Size(archive_path);
            if (size == 0 || size > 16 * 1024 * 1024) return line;
            const int64_t t = esp_timer_get_time();
            std::string data;
            if (!zip.Read(archive_path, data)) return line;
            const auto* bytes = reinterpret_cast<const uint8_t*>(data.data());
            int w = 0, h = 0;
            if (ProbeImage(bytes, data.size(), &w, &h) == ImageKind::Unknown) return line; // GIF, SVG...
            if (w > 0 && h > 0 && (w < 48 || h < 48)) return line; // ornaments, bullets
            GrayImage gray;
            const char* error = "";
            if (!DecodeGray(bytes, data.size(), kBookImageMaxW, kBookImageMaxH, &gray, &error)) {
                ESP_LOGW(TAG, "picture %s (%dx%d) skipped: %s", archive_path.c_str(), w, h, error);
                return line;
            }
            std::string().swap(data);
            std::string packed(PackedGray4Size(gray.width(), gray.height()), '\0');
            if (!PackGray4(gray, reinterpret_cast<uint8_t*>(packed.data())) ||
                fwrite(packed.data(), 1, packed.size(), image_out) != packed.size()) {
                ESP_LOGW(TAG, "picture %s not stored", archive_path.c_str());
                return line;
            }
            char mark[48];
            snprintf(mark, sizeof(mark), "%s%dx%d@%u", kImageMark, gray.width(), gray.height(),
                     static_cast<unsigned>(out.image_bytes));
            out.image_bytes += packed.size();
            ++out.images;
            image_us += esp_timer_get_time() - t;
            line = mark;
            return line;
        };
    }
    // The cover the package names (EPUB 3 "cover-image", EPUB 2 meta), for
    // the sleep screen: decoded into the image file, not put in the text,
    // so offsets stay as they were (a spine page using it reuses it).
    out.cover.clear();
    if (image) {
        std::string cover_href;
        for (const auto& [id, item] : manifest) {
            if (item.props.find("cover-image") != std::string::npos) cover_href = item.href;
        }
        if (cover_href.empty() && !cover_id.empty()) {
            const auto it = manifest.find(cover_id);
            if (it != manifest.end() && it->second.type.compare(0, 6, "image/") == 0) cover_href = it->second.href;
        }
        if (!cover_href.empty()) out.cover = image(ResolveHref(opf_dir, cover_href));
    }
    std::string chapter;
    chapter.reserve(want);
    TextBuilder::ResetTruncated();
    AnchorMap anchors;
    Outline outline;
    std::unordered_map<std::string, size_t> file_start;
    size_t& written = out.text_size;
    for (const std::string& idref : spine) {
        const auto it = manifest.find(idref);
        if (it == manifest.end()) continue;
        const std::string entry = ResolveHref(opf_dir, it->second.href);
        file_start.emplace(entry, written);
        out.spine.push_back({written, entry});
        std::string html;
        if (!zip.Read(entry, html)) {
            ESP_LOGW(TAG, "chapter %s unreadable", entry.c_str());
            continue;
        }
        chapter.clear();
        XhtmlToText(html, chapter, written, entry, anchors, outline, classes, image);
        if (chapter.empty()) continue;
        MarkOwnPagePictures(chapter, written, entry, anchors);
        chapter += '\n'; // blank line between chapters (Break leaves room for it)
        ++out.chapters;
        if (fwrite(chapter.data(), 1, chapter.size(), text_out) != chapter.size()) {
            ESP_LOGW(TAG, "%s: cannot write the text (card full?)", path.c_str());
            return false;
        }
        written += chapter.size();
    }
    if (TextBuilder::Truncated()) ESP_LOGW(TAG, "%s: some paragraphs dropped (memory)", path.c_str());

    // Table of contents: EPUB 3 nav, else EPUB 2 NCX.
    std::vector<TocLink> links;
    std::string toc_dir;
    for (const auto& [id, item] : manifest) {
        if (item.props.find("nav") == std::string::npos) continue;
        const std::string entry = ResolveHref(opf_dir, item.href);
        std::string doc;
        if (zip.Read(entry, doc)) {
            links = ParseNav(doc);
            toc_dir = DirOf(entry);
        }
        break;
    }
    if (links.empty()) {
        for (const auto& [id, item] : manifest) {
            if (id != ncx_id && item.type != "application/x-dtbncx+xml") continue;
            const std::string entry = ResolveHref(opf_dir, item.href);
            std::string doc;
            if (zip.Read(entry, doc)) {
                links = ParseNcx(doc);
                toc_dir = DirOf(entry);
            }
            break;
        }
    }
    std::vector<TocEntry> book_toc;
    for (const TocLink& link : links) {
        if (link.label.empty()) continue;
        const size_t hash = link.href.find('#');
        const std::string file = ResolveHref(toc_dir, link.href.substr(0, hash));
        size_t offset = std::string::npos;
        if (hash != std::string::npos) {
            const auto a = anchors.find(file + "#" + PercentDecode(link.href.substr(hash + 1)));
            if (a != anchors.end()) offset = a->second;
        }
        if (offset == std::string::npos) {
            const auto f = file_start.find(file);
            if (f != file_start.end()) offset = f->second;
        }
        if (offset == std::string::npos || offset >= written) continue; // not in the spine
        book_toc.push_back({offset, link.depth, link.label});
    }
    // A front-matter list of chapters repeats every title: keep the last
    // occurrence of each, which is the chapter itself.
    std::vector<TocEntry> titles;
    {
        std::unordered_map<std::string, size_t> last;
        for (size_t i = 0; i < outline.titles.size(); ++i) last[outline.titles[i].label] = i;
        for (size_t i = 0; i < outline.titles.size(); ++i) {
            if (last[outline.titles[i].label] == i) titles.push_back(std::move(outline.titles[i]));
        }
    }
    // Calibre splits often leave a TOC with a single "Start" entry: prefer
    // the first source with at least two entries, else any non-empty one.
    std::vector<TocEntry>* sources[] = {&book_toc, &outline.headings, &titles};
    const char* const names[] = {"book", "headings", "chapter titles"};
    int pick = -1;
    for (int i = 0; i < 3 && pick < 0; ++i) {
        if (sources[i]->size() >= 2) pick = i;
    }
    for (int i = 0; i < 3 && pick < 0; ++i) {
        if (!sources[i]->empty()) pick = i;
    }
    if (pick >= 0) out.toc = std::move(*sources[pick]);
    ESP_LOGI(TAG, "\"%s\": %d chapters of %u, %u bytes of text, %u TOC entries (%s) in %lld ms",
             out.title.c_str(), out.chapters, static_cast<unsigned>(spine.size()), static_cast<unsigned>(written),
             static_cast<unsigned>(out.toc.size()), pick >= 0 ? names[pick] : "none",
             static_cast<long long>((esp_timer_get_time() - t0) / 1000));
    if (image_out) {
        ESP_LOGI(TAG, "%d pictures, %u KB, decoded in %lld ms", out.images, static_cast<unsigned>(out.image_bytes / 1024),
                 static_cast<long long>(image_us / 1000));
    }
    // Footnote references whose target was found in the converted text.
    out.notes.clear();
    for (const auto& [ref, key] : outline.note_refs) {
        const auto a = anchors.find(key);
        if (a != anchors.end() && a->second < written && a->second != ref) out.notes.push_back({ref, a->second});
    }
    // Hyphenate only English books: dc:language says "en" (Calibre writes it
    // by default, also for Vietnamese books) and under 1% non-ASCII letters.
    std::string lang = Trim(ElementText(opf, "language"));
    for (char& ch : lang) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
    out.hyphenate = lang.compare(0, 2, "en") == 0 && outline.other_chars * 100 < outline.ascii_letters;
    ESP_LOGI(TAG, "%u note references of %u, language \"%s\", %u%% non-ASCII: hyphenation %s",
             static_cast<unsigned>(out.notes.size()), static_cast<unsigned>(outline.note_refs.size()), lang.c_str(),
             static_cast<unsigned>(outline.ascii_letters ? outline.other_chars * 100 / outline.ascii_letters : 0),
             out.hyphenate ? "on" : "off");
    return written > 0;
}

bool LooksLikeChapterTitle(const std::string& p) {
    if (p.size() > 160) return false;
    static const char* const kWords[] = {"Chương", "CHƯƠNG", "Chapter", "CHAPTER", "Hồi", "HỒI", "Quyển",
                                         "QUYỂN", "Phần",   "PHẦN",    "Part",    "PART", "Đệ"};
    for (const char* word : kWords) {
        const size_t n = strlen(word);
        if (p.compare(0, n, word) != 0) continue;
        size_t i = n;
        if (i >= p.size() || p[i] != ' ') return false;
        while (i < p.size() && p[i] == ' ') ++i;
        size_t j = i;
        while (j < p.size() && isdigit(static_cast<unsigned char>(p[j]))) ++j;
        if (j == i) { // roman numerals
            while (j < p.size() && strchr("IVXLCDM", p[j]) != nullptr) ++j;
        }
        // The number must stand alone: "Chương 12", "Chương 12: ...", not "Phần lớn".
        return j > i && (j == p.size() || !isalpha(static_cast<unsigned char>(p[j])));
    }
    return false;
}

// ---- KOReader positions -------------------------------------------------------------

namespace {

struct WalkNode {
    std::string name;
    int index = 1;                                 // among the parent's children of this name
    int texts = 0;                                 // text nodes with visible text so far
    bool in_text = false;                          // inside such a text node now
    std::vector<std::pair<std::string, int>> seen; // children by name so far
    int Next(const std::string& n) {
        for (auto& c : seen) {
            if (c.first == n) return ++c.second;
        }
        seen.push_back({n, 1});
        return 1;
    }
};
using WalkStack = std::vector<WalkNode>;

bool IsPictureSrc(std::string src) {
    if (src.empty() || src.compare(0, 5, "data:") == 0) return false;
    src = src.substr(0, src.find_first_of("?#"));
    for (char& c : src) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    auto ends = [&](const char* e) {
        const size_t n = strlen(e);
        return src.size() > n && src.compare(src.size() - n, n, e) == 0;
    };
    return ends(".jpg") || ends(".jpeg") || ends(".png");
}

// Walk a chapter's XHTML with XhtmlToText's paragraph rules: a paragraph
// starts at the first character after a block tag (a space too: the
// conversion keeps such space-only paragraphs), and a picture is a
// paragraph of its own.
// - on_para(n, stack, text) runs when paragraph n (0-based) shows its first
//   visible character, with the elements open there and the number of the
//   text node it is in (1-based among the innermost element's text nodes;
//   0 for a picture). Space-only paragraphs are counted but not reported.
// - on_open(stack, n_next) runs after each element opens; n_next is the
//   paragraph its first text belongs to.
// Either stops the walk by returning true.
template <class OnPara, class OnOpen>
void WalkParagraphs(const std::string& html, OnPara on_para, OnOpen on_open) {
    WalkStack stack(1); // [0]: the document
    int count = 0;
    bool fresh = true;    // the next character starts a paragraph
    bool shown = false;   // the current paragraph has shown a visible character
    auto text = [&](char c) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20) return false;
        if (fresh) {
            fresh = false;
            shown = false;
            ++count;
        }
        if (c == ' ') return false;
        WalkNode& node = stack.back();
        if (!node.in_text) {
            node.in_text = true;
            ++node.texts;
        }
        if (shown) return false;
        shown = true;
        return on_para(count - 1, stack, node.texts);
    };
    auto picture = [&](const std::string& name) {
        WalkNode node;
        node.name = name;
        node.index = stack.back().Next(name);
        stack.push_back(std::move(node));
        const bool stop = on_para(count++, stack, 0);
        stack.pop_back();
        fresh = true;
        return stop;
    };
    const size_t n = html.size();
    for (size_t i = 0; i < n;) {
        const char c = html[i];
        if (c != '<') {
            if (c == '&') {
                std::string decoded;
                const size_t next = DecodeEntity(html, i, decoded);
                if (next != i) {
                    for (char d : decoded) {
                        if (text(d)) return;
                    }
                    i = next;
                    continue;
                }
            }
            if (text(c)) return;
            ++i;
            continue;
        }
        if (html.compare(i, 4, "<!--") == 0) {
            const size_t end = html.find("-->", i + 4);
            i = end == std::string::npos ? n : end + 3;
            continue;
        }
        if (html.compare(i, 9, "<![CDATA[") == 0) {
            const size_t end = html.find("]]>", i + 9);
            for (size_t k = i + 9; k < (end == std::string::npos ? n : end); ++k) {
                if (text(html[k])) return;
            }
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
        if (IsBlockTag(name)) fresh = true;
        const bool skipped = name == "head" || name == "script" || name == "style" || name == "svg";
        const std::string tag = html.substr(i + 1, gt - i - 1);
        i = gt + 1;
        stack.back().in_text = false; // a tag ends the text node it interrupts
        if (closing) {
            for (size_t k = stack.size(); k-- > 1;) {
                if (stack[k].name == name) {
                    stack.resize(k);
                    break;
                }
            }
            stack.back().in_text = false;
            continue;
        }
        if (name == "img" && IsPictureSrc(Attr(tag, "src"))) {
            if (picture(name)) return;
            continue;
        }
        // Elements past a sane depth (tags never closed, a damaged file) are
        // counted but not entered: the stack would grow with every tag.
        constexpr size_t kMaxDepth = 256;
        if (self_closing || IsVoidTag(name) || (stack.size() >= kMaxDepth && !skipped)) {
            stack.back().Next(name);
            continue;
        }
        WalkNode node;
        node.name = name;
        node.index = stack.back().Next(name);
        stack.push_back(std::move(node));
        if (on_open(stack, fresh ? count : std::max(0, count - 1))) return;
        if (!skipped) continue;
        // Skip the element's content as the conversion does; an <svg> keeps its pictures.
        size_t end = i;
        while (true) {
            end = html.find("</", end);
            if (end == std::string::npos) break;
            const size_t egt = html.find('>', end);
            if (egt == std::string::npos) {
                end = std::string::npos;
                break;
            }
            bool cl = false;
            if (TagName(html.data() + end + 1, egt - end - 1, &cl) == name) {
                end = egt + 1;
                break;
            }
            end = egt + 1;
        }
        const size_t stop = end == std::string::npos ? n : end;
        if (name == "svg") {
            for (size_t p = html.find('<', i), pgt = 0; p != std::string::npos && p < stop; p = html.find('<', pgt + 1)) {
                pgt = html.find('>', p);
                if (pgt == std::string::npos || pgt > stop) break;
                bool cl = false;
                const std::string inner = html.substr(p + 1, pgt - p - 1);
                if (TagName(inner.data(), inner.size(), &cl) == "image" && !cl && IsPictureSrc(Attr(inner, "href"))) {
                    if (picture("image")) return;
                }
            }
        }
        stack.pop_back();
        stack.back().in_text = false;
        i = stop;
    }
}

// Index of <body> in the stack, 0 if not open.
size_t BodyOf(const WalkStack& stack) {
    for (size_t k = 1; k < stack.size(); ++k) {
        if (stack[k].name == "body") return k;
    }
    return 0;
}

// "/body/div[1]/p[3]" for the elements of `stack` from <body> down.
std::string PathOf(const WalkStack& stack) {
    const size_t body = BodyOf(stack);
    if (body == 0) return "/body";
    std::string out = "/body";
    for (size_t k = body + 1; k < stack.size(); ++k) out += "/" + stack[k].name + "[" + std::to_string(stack[k].index) + "]";
    return out;
}

bool ReadEntry(const std::string& epub_path, const std::string& entry, std::string& html) {
    Zip zip;
    return zip.Open(epub_path) && zip.Read(entry, html);
}

} // namespace

std::string EpubParagraphPath(const std::string& epub_path, const std::string& entry, int para) {
    std::string html;
    if (!ReadEntry(epub_path, entry, html)) return {};
    // The first paragraph from `para` on with visible text, else (space-only
    // paragraphs at the end) the last one before it.
    std::string path;
    WalkParagraphs(
        html,
        [&](int n, const WalkStack& stack, int text) {
            path = PathOf(stack);
            // KOReader's text node step: "text()" for the first, "text()[k]" after.
            if (text == 1) path += "/text().0";
            else if (text > 1) path += "/text()[" + std::to_string(text) + "].0";
            return n >= para;
        },
        [](const WalkStack&, int) { return false; });
    return path;
}

int EpubParagraphAt(const std::string& epub_path, const std::string& entry, const std::string& path) {
    // The path's elements below <body> (name, index; 1 when not given), and
    // the text node step if any ("text()" is the first, "text()[k]").
    std::vector<std::pair<std::string, int>> want;
    int want_text = 0;
    size_t p = path.find("/body");
    if (p == std::string::npos) return -1;
    p += 5;
    while (p < path.size() && path[p] == '/') {
        const size_t end = path.find('/', p + 1);
        std::string seg = path.substr(p + 1, (end == std::string::npos ? path.size() : end) - p - 1);
        if (seg.empty()) break;
        if (seg.compare(0, 6, "text()") == 0) {
            want_text = seg.size() > 7 && seg[6] == '[' ? atoi(seg.c_str() + 7) : 1;
            break;
        }
        const size_t dot = seg.find('.'); // "p[3].5": an offset after the element
        if (dot != std::string::npos) seg.resize(dot);
        int index = 1;
        const size_t br = seg.find('[');
        if (br != std::string::npos) {
            index = atoi(seg.c_str() + br + 1);
            seg.resize(br);
        }
        want.push_back({seg, index});
        if (end == std::string::npos) break;
        p = end;
    }
    std::string html;
    if (!ReadEntry(epub_path, entry, html)) return -1;
    // How many of the wanted elements the stack matches from <body> down
    // (-1: the stack is off the path).
    auto matched = [&](const WalkStack& stack) {
        const size_t body = BodyOf(stack);
        if (body == 0) return -1;
        const size_t depth = stack.size() - body - 1;
        if (depth > want.size()) return -1;
        for (size_t k = 0; k < depth; ++k) {
            if (stack[body + 1 + k].name != want[k].first || stack[body + 1 + k].index != want[k].second) return -1;
        }
        return static_cast<int>(depth);
    };
    int at_text = -1, at_element = -1, best_depth = -1, best = -1;
    WalkParagraphs(
        html,
        [&](int n, const WalkStack& stack, int text) {
            const bool here = matched(stack) == static_cast<int>(want.size());
            if (here && ((want_text > 0 && text >= want_text) || (want_text == 0 && text == 0))) { // text, or a picture
                at_text = n;
                return true;
            }
            return false;
        },
        [&](const WalkStack& stack, int next) {
            const int depth = matched(stack);
            if (depth < 0) return false;
            if (depth == static_cast<int>(want.size())) {
                if (at_element < 0) at_element = next;
                return want_text == 0; // with a text step, go on to its text node
            }
            if (depth > best_depth) { // the deepest match so far, if the rest differs
                best_depth = depth;
                best = next;
            }
            return false;
        });
    if (at_text >= 0) return at_text;
    if (at_element >= 0) return at_element;
    if (want.empty()) return want_text > 1 ? -1 : 0;
    return best;
}

// ---- The cover alone (library thumbnails) ---------------------------------------

bool EpubCoverData(const std::string& path, std::string* data) {
    Zip zip;
    if (!zip.Open(path)) return false;
    std::string container, opf_path, opf;
    if (!zip.Read("META-INF/container.xml", container)) return false;
    for (size_t p = container.find('<'), gt = 0; p != std::string::npos && opf_path.empty(); p = container.find('<', gt + 1)) {
        gt = container.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = container.substr(p + 1, gt - p - 1);
        if (TagName(tag.data(), tag.size(), &closing) == "rootfile") opf_path = Attr(tag, "full-path");
    }
    if (opf_path.empty() || !zip.Read(opf_path, opf)) return false;
    const std::string opf_dir = DirOf(opf_path);
    struct Item {
        std::string id, href, type, props;
    };
    std::vector<Item> items;
    std::string cover_id, first_idref;
    for (size_t p = opf.find('<'), gt = 0; p != std::string::npos; p = opf.find('<', gt + 1)) {
        gt = opf.find('>', p);
        if (gt == std::string::npos) break;
        bool closing = false;
        const std::string tag = opf.substr(p + 1, gt - p - 1);
        const std::string name = TagName(tag.data(), tag.size(), &closing);
        if (closing) continue;
        if (name == "item") {
            items.push_back({Attr(tag, "id"), Attr(tag, "href"), Attr(tag, "media-type"), Attr(tag, "properties")});
        } else if (name == "meta" && Attr(tag, "name") == "cover") {
            cover_id = Attr(tag, "content");
        } else if (name == "itemref" && first_idref.empty()) {
            first_idref = Attr(tag, "idref");
        }
    }
    auto is_image = [](const Item& it) { return it.type.compare(0, 6, "image/") == 0; };
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        return s;
    };
    std::string href;
    for (const Item& it : items) {
        if (href.empty() && it.props.find("cover-image") != std::string::npos) href = it.href;
    }
    for (const Item& it : items) {
        if (href.empty() && !cover_id.empty() && it.id == cover_id && is_image(it)) href = it.href;
    }
    for (const Item& it : items) {
        if (href.empty() && is_image(it) && (lower(it.id).find("cover") != std::string::npos ||
                                             lower(it.href).find("cover") != std::string::npos)) {
            href = it.href;
        }
    }
    std::string entry = href.empty() ? std::string() : ResolveHref(opf_dir, href);
    if (entry.empty()) { // the first picture of the first spine document
        for (const Item& it : items) {
            if (it.id != first_idref) continue;
            const std::string doc_entry = ResolveHref(opf_dir, it.href);
            std::string html;
            if (!zip.Read(doc_entry, html)) break;
            for (size_t p = html.find('<'), gt = 0; p != std::string::npos && entry.empty(); p = html.find('<', gt + 1)) {
                gt = html.find('>', p);
                if (gt == std::string::npos) break;
                bool closing = false;
                const std::string tag = html.substr(p + 1, gt - p - 1);
                const std::string name = TagName(tag.data(), tag.size(), &closing);
                std::string src;
                if (name == "img") src = Attr(tag, "src");
                else if (name == "image") src = Attr(tag, "href");
                if (!src.empty() && src.compare(0, 5, "data:") != 0) entry = ResolveHref(DirOf(doc_entry), src);
            }
            break;
        }
    }
    if (entry.empty()) return false;
    return zip.Read(entry, *data) && !data->empty();
}
