#include "http.h"

#include "net_util.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <strings.h>

#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <lwip/netdb.h>

#define TAG "Http"

namespace {

constexpr int kMaxRedirects = 6;

struct ClientDeleter {
    void operator()(esp_http_client* c) const { esp_http_client_cleanup(c); }
};
using Client = std::unique_ptr<esp_http_client, ClientDeleter>;

esp_http_client_method_t Method(const char* m) {
    if (strcmp(m, "POST") == 0) return HTTP_METHOD_POST;
    if (strcmp(m, "PUT") == 0) return HTTP_METHOD_PUT;
    if (strcmp(m, "DELETE") == 0) return HTTP_METHOD_DELETE;
    return HTTP_METHOD_GET;
}

// The answer's Location header, into the std::string given as user_data
// (esp_http_client keeps its own copy private).
esp_err_t OnEvent(esp_http_client_event_t* e) {
    if (e->event_id == HTTP_EVENT_ON_HEADER && e->user_data != nullptr && e->header_key != nullptr &&
        e->header_value != nullptr && strcasecmp(e->header_key, "Location") == 0) {
        *static_cast<std::string*>(e->user_data) = e->header_value;
    }
    return ESP_OK;
}

// Open the request and read the headers, following redirects. The status
// (or 0) is returned; the client is left ready for esp_http_client_read.
// `url` is the request's address, then the one answering after redirects;
// `location` is the client's user_data (NewClient). Redirects are resolved
// here, not by esp_http_client_set_redirection: since ESP-IDF 6 it refuses
// a relative Location ("/file.epub") on HTTPS. Credentials are not sent to
// another host, nor HTTPS left for HTTP.
int Open(esp_http_client* c, std::string* url, const char* method, const HttpHeaders& headers,
         const std::string& body, std::string* location, std::string* error) {
    esp_http_client_set_method(c, Method(method));
    for (const auto& [name, value] : headers) esp_http_client_set_header(c, name.c_str(), value.c_str());
    std::string send = body;
    for (int hop = 0; hop <= kMaxRedirects; ++hop) {
        location->clear();
        const esp_err_t err = esp_http_client_open(c, static_cast<int>(send.size()));
        if (err != ESP_OK) {
            *error = esp_err_to_name(err);
            return 0;
        }
        if (!send.empty() && esp_http_client_write(c, send.data(), static_cast<int>(send.size())) < 0) {
            *error = "write failed";
            esp_http_client_close(c);
            return 0;
        }
        if (esp_http_client_fetch_headers(c) < 0) {
            *error = "no answer";
            esp_http_client_close(c);
            return 0;
        }
        const int status = esp_http_client_get_status_code(c);
        if (status != 301 && status != 302 && status != 303 && status != 307 && status != 308) return status;
        esp_http_client_flush_response(c, nullptr);
        if (location->empty()) return status;
        const std::string to = ResolveUrl(*url, *location);
        if (strncasecmp(url->c_str(), "https://", 8) == 0 && strncasecmp(to.c_str(), "https://", 8) != 0) {
            ESP_LOGW(TAG, "redirect from HTTPS to %s refused", to.c_str());
            return status;
        }
        if (strcasecmp(UrlOrigin(to).c_str(), UrlOrigin(*url).c_str()) != 0) {
            for (const char* secret : {"Authorization", "x-auth-user", "x-auth-key"}) esp_http_client_delete_header(c, secret);
        }
        esp_http_client_close(c);
        if (esp_http_client_set_url(c, to.c_str()) != ESP_OK) {
            *error = "bad redirect";
            return 0;
        }
        *url = to;
        if (status == 303) {
            esp_http_client_set_method(c, HTTP_METHOD_GET);
            send.clear();
        }
    }
    *error = "too many redirects";
    return 0;
}

// Look the host of `url` up (IPv4) and log how it went: DNS failures were
// hard to tell from the HTTP client's own error.
void ProbeDns(const std::string& url) {
    const size_t start = url.find("://");
    if (start == std::string::npos) return;
    std::string host = url.substr(start + 3);
    host = host.substr(0, host.find_first_of("/:?"));
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const int64_t t0 = esp_timer_get_time();
    const int err = getaddrinfo(host.c_str(), nullptr, &hints, &res);
    const int ms = static_cast<int>((esp_timer_get_time() - t0) / 1000);
    if (err == 0 && res != nullptr) {
        const auto* in = reinterpret_cast<const sockaddr_in*>(res->ai_addr);
        char ip[16];
        inet_ntoa_r(in->sin_addr, ip, sizeof(ip));
        ESP_LOGI(TAG, "DNS %s -> %s in %d ms", host.c_str(), ip, ms);
    } else {
        ESP_LOGW(TAG, "DNS %s failed (%d) after %d ms", host.c_str(), err, ms);
    }
    if (res) freeaddrinfo(res);
}

Client NewClient(const std::string& url, std::string* location) {
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.timeout_ms = 20000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 2048;
    cfg.user_agent = "inkdesk";
    cfg.disable_auto_redirect = true; // followed in Open (streamed reads)
    cfg.keep_alive_enable = false;
    cfg.addr_type = HTTP_ADDR_TYPE_INET; // IPv4 lookups only (the reader has no IPv6 route)
    cfg.event_handler = OnEvent;
    cfg.user_data = location; // outlives the client: declared before it
    return Client(esp_http_client_init(&cfg));
}

} // namespace

HttpResponse HttpRequest(const char* method, const std::string& url, const HttpHeaders& headers,
                         const std::string& body, size_t max_body) {
    HttpResponse r;
    ESP_LOGI(TAG, "%s %s (internal heap %u)", method, url.c_str(),
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
    ProbeDns(url);
    std::string location; // the client's user_data: declared first, destroyed last
    Client c = NewClient(url, &location);
    if (!c) {
        r.error = "no client";
        return r;
    }
    r.url = url;
    r.status = Open(c.get(), &r.url, method, headers, body, &location, &r.error);
    if (r.status == 0) {
        ESP_LOGW(TAG, "%s: %s", url.c_str(), r.error.c_str());
        return r;
    }
    char buf[2048];
    while (true) {
        const int n = esp_http_client_read(c.get(), buf, sizeof(buf));
        if (n < 0) {
            r.error = "read failed";
            break;
        }
        if (n == 0) break;
        if (r.body.size() < max_body) r.body.append(buf, std::min(static_cast<size_t>(n), max_body - r.body.size()));
    }
    esp_http_client_close(c.get());
    ESP_LOGI(TAG, "-> %d, %u bytes", r.status, static_cast<unsigned>(r.body.size()));
    return r;
}

bool HttpDownload(const std::string& url, const HttpHeaders& headers, const std::string& path,
                  const std::function<void(size_t, size_t)>& progress, std::string* error) {
    ESP_LOGI(TAG, "download %s -> %s", url.c_str(), path.c_str());
    std::string location; // the client's user_data: declared first, destroyed last
    Client c = NewClient(url, &location);
    if (!c) {
        *error = "no client";
        return false;
    }
    std::string at = url;
    const int status = Open(c.get(), &at, "GET", headers, {}, &location, error);
    if (status == 0) return false;
    if (status < 200 || status >= 300) {
        *error = "HTTP " + std::to_string(status);
        esp_http_client_close(c.get());
        return false;
    }
    const int64_t total = esp_http_client_get_content_length(c.get());
    const std::string part = path + ".part";
    FILE* f = fopen(part.c_str(), "wb");
    if (f == nullptr) {
        *error = "cannot write the card";
        esp_http_client_close(c.get());
        return false;
    }
    std::unique_ptr<char, decltype(&free)> buf(static_cast<char*>(heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM)), &free);
    bool ok = buf != nullptr;
    if (!ok) *error = "no memory";
    size_t done = 0, shown = 0;
    while (ok) {
        const int n = esp_http_client_read(c.get(), buf.get(), 16 * 1024);
        if (n < 0) {
            *error = "connection lost";
            ok = false;
            break;
        }
        if (n == 0) break;
        if (fwrite(buf.get(), 1, static_cast<size_t>(n), f) != static_cast<size_t>(n)) {
            *error = "card full?";
            ok = false;
            break;
        }
        done += static_cast<size_t>(n);
        if (progress && done - shown >= 64 * 1024) {
            shown = done;
            progress(done, total > 0 ? static_cast<size_t>(total) : 0);
        }
    }
    // Chunked (no length to compare): a connection closed cleanly mid-way reads
    // as the end (0), and half a book or firmware would be kept as whole.
    if (ok && esp_http_client_is_chunked_response(c.get()) && !esp_http_client_is_complete_data_received(c.get())) {
        *error = "incomplete";
        ok = false;
    }
    esp_http_client_close(c.get());
    if (fclose(f) != 0) ok = false;
    if (ok && total > 0 && done != static_cast<size_t>(total)) {
        *error = "incomplete";
        ok = false;
    }
    if (ok && done == 0) {
        *error = "empty";
        ok = false;
    }
    if (!ok) {
        remove(part.c_str());
        ESP_LOGW(TAG, "download failed: %s", error->c_str());
        return false;
    }
    remove(path.c_str());
    if (rename(part.c_str(), path.c_str()) != 0) {
        *error = "rename failed";
        remove(part.c_str());
        return false;
    }
    ESP_LOGI(TAG, "downloaded %u bytes", static_cast<unsigned>(done));
    return true;
}
