// Host test of the OPDS parser (main/opds.cc) on feeds shaped like
// Project Gutenberg's and a Calibre content server's.
#include <cstdio>
#include <string>

#include "net_util.h"
#include "opds.h"

static int failures = 0;

static void Expect(bool ok, const char* what) {
    if (!ok) {
        fprintf(stderr, "FAIL %s\n", what);
        ++failures;
    }
}

static void ExpectEq(const std::string& got, const std::string& want, const char* what) {
    if (got != want) {
        fprintf(stderr, "FAIL %s: \"%s\" (want \"%s\")\n", what, got.c_str(), want.c_str());
        ++failures;
    }
}

int main() {
    // Gutenberg: a navigation feed (search link, next page, entries that open more feeds).
    const std::string nav = R"(<?xml version="1.0" encoding="utf-8"?>
<feed xmlns="http://www.w3.org/2005/Atom" xmlns:opds="http://opds-spec.org/2010/catalog">
  <id>https://m.gutenberg.org/ebooks/search.opds/?sort_order=downloads</id>
  <title>Project Gutenberg &#8212; Popular</title>
  <link rel="search" type="application/opensearchdescription+xml" href="/catalog/osd-books.xml"/>
  <link rel="next" type="application/atom+xml;profile=opds-catalog" href="/ebooks/search.opds/?sort_order=downloads&amp;start_index=26"/>
  <entry>
    <title>Pride and Prejudice</title>
    <content type="text">Jane Austen</content>
    <id>https://m.gutenberg.org/ebooks/1342.opds</id>
    <link type="application/atom+xml;profile=opds-catalog" rel="subsection" href="/ebooks/1342.opds"/>
    <link type="image/jpeg" rel="http://opds-spec.org/image/thumbnail" href="/cache/epub/1342/pg1342.cover.small.jpg"/>
  </entry>
  <entry>
    <title>Truy&#7879;n Ki&#7873;u</title>
    <content type="text">Nguy&#7877;n Du</content>
    <link type="application/atom+xml;profile=opds-catalog" rel="subsection" href="/ebooks/12345.opds"/>
  </entry>
</feed>)";
    OpdsFeed feed;
    Expect(ParseOpds(nav, "https://m.gutenberg.org/ebooks/search.opds/?sort_order=downloads", &feed), "nav is a feed");
    ExpectEq(feed.title, "Project Gutenberg — Popular", "nav title");
    Expect(feed.entries.size() == 2, "nav entries");
    if (feed.entries.size() == 2) {
        ExpectEq(feed.entries[0].nav, "https://m.gutenberg.org/ebooks/1342.opds", "nav link");
        Expect(feed.entries[0].download.empty(), "nav has no download");
        ExpectEq(feed.entries[1].title, "Truyện Kiều", "entity title");
        ExpectEq(feed.entries[1].summary, "Nguyễn Du", "content as summary");
    }
    ExpectEq(feed.next, "https://m.gutenberg.org/ebooks/search.opds/?sort_order=downloads&start_index=26", "next");
    ExpectEq(feed.search, "https://m.gutenberg.org/catalog/osd-books.xml", "opensearch url");
    Expect(!feed.search_is_template, "opensearch is a description");

    const std::string osd = R"(<?xml version="1.0" encoding="UTF-8"?>
<OpenSearchDescription xmlns="http://a9.com/-/spec/opensearch/1.1/">
  <ShortName>Project Gutenberg</ShortName>
  <Url type="text/html" template="https://m.gutenberg.org/ebooks/search/?query={searchTerms}"/>
  <Url type="application/atom+xml" template="https://m.gutenberg.org/ebooks/search.opds/?query={searchTerms}&amp;start_index={startIndex?}"/>
</OpenSearchDescription>)";
    const std::string tmpl = OpenSearchTemplate(osd, "https://m.gutenberg.org/catalog/osd-books.xml");
    ExpectEq(tmpl, "https://m.gutenberg.org/ebooks/search.opds/?query={searchTerms}&start_index={startIndex?}", "osd template");
    ExpectEq(FillSearch(tmpl, "nguyễn du"), "https://m.gutenberg.org/ebooks/search.opds/?query=nguy%E1%BB%85n%20du&start_index=0",
             "search filled");

    // Gutenberg: a book's acquisition feed (several formats: EPUB wins).
    const std::string book = R"(<feed xmlns="http://www.w3.org/2005/Atom">
  <title>Pride and Prejudice by Jane Austen</title>
  <entry>
    <title>Pride and Prejudice</title>
    <author><name>Austen, Jane</name><uri>https://m.gutenberg.org/ebooks/author/68</uri></author>
    <summary type="html">&lt;p&gt;A novel of manners.&lt;/p&gt;&lt;p&gt;Second &amp;amp; last.&lt;/p&gt;</summary>
    <link type="application/x-mobipocket-ebook" rel="http://opds-spec.org/acquisition" href="/ebooks/1342.kf8.images"/>
    <link type="application/epub+zip" rel="http://opds-spec.org/acquisition" href="/ebooks/1342.epub3.images" title="EPUB3"/>
    <link type="application/epub+zip" rel="http://opds-spec.org/acquisition" href="/ebooks/1342.epub.noimages"/>
    <link type="text/plain; charset=utf-8" rel="http://opds-spec.org/acquisition" href="/ebooks/1342.txt.utf-8"/>
    <link type="application/atom+xml;profile=opds-catalog" rel="related" href="/ebooks/1342/also/.opds"/>
  </entry>
</feed>)";
    Expect(ParseOpds(book, "https://m.gutenberg.org/ebooks/1342.opds", &feed), "book feed");
    Expect(feed.entries.size() == 1, "book entry");
    if (!feed.entries.empty()) {
        const OpdsEntry& e = feed.entries[0];
        ExpectEq(e.download, "https://m.gutenberg.org/ebooks/1342.epub3.images", "epub link");
        ExpectEq(e.format, "EPUB", "format");
        ExpectEq(e.author, "Austen, Jane", "author");
        ExpectEq(e.summary, "A novel of manners.\nSecond & last.", "html summary");
    }

    // Calibre: atom: prefixes, a TXT-only book, CDATA, a template search link.
    const std::string calibre = R"(<?xml version='1.0' encoding='utf-8'?>
<atom:feed xmlns:atom="http://www.w3.org/2005/Atom">
  <atom:title>calibre Library</atom:title>
  <atom:link rel="search" type="application/atom+xml" href="/opds/search/{searchTerms}"/>
  <atom:entry>
    <atom:title><![CDATA[Số đỏ]]></atom:title>
    <atom:author><atom:name>Vũ Trọng Phụng</atom:name></atom:author>
    <atom:content type="xhtml"><div xmlns="http://www.w3.org/1999/xhtml"><p>Tiểu thuyết <b>trào phúng</b>.</p></div></atom:content>
    <atom:link type="text/plain" rel="http://opds-spec.org/acquisition" href="/get/txt/12/Library"/>
  </atom:entry>
  <atom:entry>
    <atom:title>Bought only</atom:title>
    <atom:link type="application/epub+zip" rel="http://opds-spec.org/acquisition/buy" href="https://shop/1"/>
  </atom:entry>
</atom:feed>)";
    Expect(ParseOpds(calibre, "http://192.168.1.10:8080/opds", &feed), "calibre feed");
    Expect(feed.entries.size() == 1, "calibre entries (bought-only dropped)");
    if (!feed.entries.empty()) {
        ExpectEq(feed.entries[0].title, "Số đỏ", "cdata title");
        ExpectEq(feed.entries[0].author, "Vũ Trọng Phụng", "prefixed author");
        ExpectEq(feed.entries[0].download, "http://192.168.1.10:8080/get/txt/12/Library", "txt link");
        ExpectEq(feed.entries[0].format, "TXT", "txt format");
        ExpectEq(feed.entries[0].summary, "Tiểu thuyết trào phúng.", "xhtml content");
    }
    ExpectEq(feed.search, "http://192.168.1.10:8080/opds/search/{searchTerms}", "template search");
    Expect(feed.search_is_template, "template flag");

    // Not a feed: a maintenance page.
    Expect(!ParseOpds("<!DOCTYPE html><html><head><title>Down</title></head></html>", "https://x/", &feed), "html is no feed");

    // The catalogue list file.
    const auto cats = ParseCatalogs("# comment\nProject Gutenberg | https://m.gutenberg.org/ebooks.opds/\n"
                                    "Calibre | http://pc:8080/opds | me | secret\r\nhttps://bare.example.org/opds\nbad line\n");
    Expect(cats.size() == 3, "catalog count");
    if (cats.size() == 3) {
        ExpectEq(cats[1].user + "/" + cats[1].password, "me/secret", "catalog credentials");
        ExpectEq(cats[2].name, "bare.example.org", "bare url name");
    }
    Expect(ParseCatalogs(FormatCatalogs(cats)).size() == 3, "catalog round trip");

    // Character references past Unicode or lone surrogates are dropped, not turned into broken UTF-8.
    const std::string bad_refs = R"(<feed xmlns="http://www.w3.org/2005/Atom"><title>A&#99999999;B&#xD800;C&#x1F600;</title></feed>)";
    Expect(ParseOpds(bad_refs, "https://x/", &feed), "bad refs feed");
    ExpectEq(feed.title, "ABC\xF0\x9F\x98\x80", "bad character references");

    // Redirect targets (http.cc resolves Location with ResolveUrl).
    ExpectEq(ResolveUrl("https://h.org/opds/feed?x=1", "/get/1.epub"), "https://h.org/get/1.epub", "redirect host-relative");
    ExpectEq(ResolveUrl("https://h.org/opds/feed?x=1", "https://cdn.net/1.epub"), "https://cdn.net/1.epub", "redirect absolute");
    ExpectEq(ResolveUrl("https://h.org/opds/feed", "dl/1.epub"), "https://h.org/opds/dl/1.epub", "redirect relative");
    ExpectEq(UrlOrigin("https://h.org:8443/a"), "https://h.org:8443", "origin with port");
    // A base with a query and no path: the host ends at the "?".
    ExpectEq(UrlOrigin("http://pc:8080?lib=1"), "http://pc:8080", "origin before a query");
    ExpectEq(ResolveUrl("http://pc:8080?lib=1", "/opds/new"), "http://pc:8080/opds/new", "host-relative from a query base");
    ExpectEq(ResolveUrl("http://pc:8080?lib=1", "feed.xml"), "http://pc:8080/feed.xml", "relative from a query base");

    // The book server's Host check (DNS rebinding).
    const std::string own = "inkdesk-ab12";
    Expect(HostAllowed("192.168.1.23", own), "host: DHCP address");
    Expect(HostAllowed("192.168.4.1", own), "host: hotspot address");
    Expect(HostAllowed("192.168.4.1:80", own), "host: address with port");
    Expect(HostAllowed("[fe80::1]:80", own), "host: IPv6 literal");
    Expect(HostAllowed("LocalHost:8080", own), "host: localhost");
    Expect(HostAllowed("inkdesk-ab12", own), "host: own name");
    Expect(HostAllowed("INKDESK-AB12.lan", own), "host: own name under .lan");
    Expect(HostAllowed("inkdesk-ab12.local.:80", own), "host: own name .local. with port");
    Expect(HostAllowed("inkdesk-ab12.home.arpa", own), "host: own name under .home.arpa");
    Expect(!HostAllowed("", own), "host: empty");
    Expect(!HostAllowed("evil.com", own), "host: other name");
    Expect(!HostAllowed("evil.com:80", own), "host: other name with port");
    Expect(!HostAllowed("inkdesk-ab12.evil.com", own), "host: own name under a public domain");
    Expect(!HostAllowed("inkdesk-ab123", own), "host: longer name");
    Expect(!HostAllowed("192.168.1.23.evil.com", own), "host: address-like name");
    Expect(!HostAllowed("192.168.1.256", own), "host: octet over 255");
    Expect(!HostAllowed("1.2.3", own), "host: three parts");
    Expect(!HostAllowed("192.168.4.1:8x", own), "host: bad port");
    Expect(!HostAllowed("192.168.4.1:", own), "host: empty port");
    Expect(!HostAllowed("[fe80::1]evil", own), "host: junk after IPv6");
    Expect(!HostAllowed("[evil.com]", own), "host: name in brackets");
    Expect(!HostAllowed("localhost.evil.com", own), "host: localhost under a domain");
    Expect(!HostAllowed("anything", ""), "host: no own name");

    fprintf(stderr, failures ? "OPDS: %d failure(s)\n" : "OPDS OK\n", failures);
    return failures ? 1 : 0;
}
