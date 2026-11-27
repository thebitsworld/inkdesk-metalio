#pragma once

// HTTP(S) requests for KOSync and OPDS (esp_http_client, the certificate
// bundle for HTTPS, redirects followed). Blocking: call from the main task
// while a "busy" screen is up. Wi-Fi must be connected.

#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using HttpHeaders = std::vector<std::pair<std::string, std::string>>;

struct HttpResponse {
    int status = 0;      // 0: no answer (network, TLS or memory)
    std::string body;    // at most the request's `max_body` bytes
    std::string url;     // after redirects
    std::string error;   // why status is 0
    bool Ok() const { return status >= 200 && status < 300; }
};

/** A request with an optional body; the answer's body is kept up to `max_body` bytes. */
HttpResponse HttpRequest(const char* method, const std::string& url, const HttpHeaders& headers,
                         const std::string& body = {}, size_t max_body = 512 * 1024);

/**
 * GET `url` into the file `path` (written to `path`.part, renamed when
 * complete). `progress(done, total)` runs every few blocks (total 0 when
 * unknown). False, with the reason in `error`, on any failure.
 */
bool HttpDownload(const std::string& url, const HttpHeaders& headers, const std::string& path,
                  const std::function<void(size_t, size_t)>& progress, std::string* error);
