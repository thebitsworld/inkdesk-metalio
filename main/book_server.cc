#include "book_server.h"

#include "metalio_bsp.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <strings.h>
#include <dirent.h>
#include <mutex>
#include <sys/stat.h>

#include <esp_http_server.h>
#include <esp_log.h>

#define TAG "BookServer"

namespace {

std::mutex g_mu;
std::vector<std::string> g_received;
uint64_t* g_bytes = nullptr;

std::string BooksDir() { return std::string(METALIO_SD_MOUNT) + "/books"; }

std::string UrlDecode(const char* s) {
    std::string out;
    for (; *s; ++s) {
        if (*s == '%' && s[1] && s[2]) {
            char hex[3] = {s[1], s[2], 0};
            out += static_cast<char>(strtol(hex, nullptr, 16));
            s += 2;
        } else {
            out += *s == '+' ? ' ' : *s;
        }
    }
    return out;
}

// A plain file name: no folders, no "..", no characters FAT refuses.
std::string SafeName(const std::string& raw) {
    std::string name = raw.substr(raw.find_last_of("/\\") == std::string::npos ? 0 : raw.find_last_of("/\\") + 1);
    std::string out;
    for (char c : name) {
        if (strchr("<>:\"|?*", c) || static_cast<unsigned char>(c) < 0x20) continue;
        out += c;
    }
    while (!out.empty() && (out[0] == '.' || out[0] == ' ')) out.erase(0, 1);
    return out.substr(0, 200);
}

bool IsBookName(const std::string& name) {
    std::string lower = name;
    for (char& c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    auto ends = [&](const char* e) {
        const size_t n = strlen(e);
        return lower.size() > n && lower.compare(lower.size() - n, n, e) == 0;
    };
    return ends(".epub") || ends(".txt") || ends(".cpfont") || ends(".ttf") || ends(".otf") || ends(".ifo") ||
           ends(".idx") || ends(".dict") || ends(".dz") || ends(".bin");
}

// Fonts and dictionaries go to their own folders; books to /sd/books.
std::string FolderFor(const std::string& name) {
    std::string lower = name;
    for (char& c : lower) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    if (lower.size() > 7 && lower.compare(lower.size() - 7, 7, ".cpfont") == 0) return std::string(METALIO_SD_MOUNT) + "/fonts";
    if (lower.size() > 4 && (lower.compare(lower.size() - 4, 4, ".ttf") == 0 || lower.compare(lower.size() - 4, 4, ".otf") == 0)) {
        return std::string(METALIO_SD_MOUNT) + "/fonts";
    }
    for (const char* e : {".ifo", ".idx", ".dict", ".dz"}) {
        const size_t n = strlen(e);
        if (lower.size() > n && lower.compare(lower.size() - n, n, e) == 0) return std::string(METALIO_SD_MOUNT) + "/dict";
    }
    return BooksDir();
}

const char kPage[] = R"HTML(<!doctype html><html lang="vi"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>inkdesk</title>
<style>body{font-family:system-ui,sans-serif;max-width:640px;margin:24px auto;padding:0 16px;color:#111}
h1{font-size:22px}.box{border:2px dashed #888;border-radius:8px;padding:24px;text-align:center}
button{font-size:16px;padding:8px 16px;margin-top:12px}li{margin:6px 0}
.del{margin-left:8px;font-size:13px;padding:2px 8px}#log{white-space:pre-line;color:#333}</style></head>
<body><h1>Gửi sách vào inkdesk</h1>
<div class="box"><input type="file" id="f" multiple accept=".epub,.txt,.cpfont,.ttf,.otf,.ifo,.idx,.dict,.dz,.bin">
<br><button onclick="send()">Gửi</button><p id="log"></p></div>
<p>Sách .epub, .txt vào thư mục books; phông .cpfont vào fonts; từ điển StarDict vào dict; firmware .bin thành inkdesk-update.bin (Cài đặt › Cập nhật phần mềm).</p>
<h2>Sách trên máy</h2><ul id="books"></ul>
<script>
async function send(){const files=document.getElementById('f').files,log=document.getElementById('log');
for(const f of files){log.textContent+='Đang gửi '+f.name+'…\n';
const r=await fetch('/upload/'+encodeURIComponent(f.name),{method:'PUT',body:f});
log.textContent+=(r.ok?'Xong: ':'Lỗi: ')+f.name+'\n';}list();}
async function del(n){if(!confirm('Xoá '+n+'?'))return;await fetch('/books/'+encodeURIComponent(n),{method:'DELETE'});list();}
async function list(){const r=await fetch('/books');const b=await r.json();const ul=document.getElementById('books');ul.innerHTML='';
for(const x of b){const li=document.createElement('li');li.textContent=x.name+' ('+Math.round(x.size/1024)+' KB)';
const d=document.createElement('button');d.className='del';d.textContent='Xoá';d.onclick=()=>del(x.name);li.appendChild(d);ul.appendChild(li);}}
list();
</script></body></html>)HTML";

esp_err_t GetPage(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, kPage, HTTPD_RESP_USE_STRLEN);
}

esp_err_t GetBooks(httpd_req_t* req) {
    std::string json = "[";
    if (DIR* d = opendir(BooksDir().c_str())) {
        while (dirent* e = readdir(d)) {
            const std::string name = e->d_name;
            if (name.empty() || name[0] == '.') continue;
            struct stat st = {};
            if (stat((BooksDir() + "/" + name).c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
            std::string esc;
            for (char c : name) {
                if (c == '"' || c == '\\') esc += '\\';
                esc += c;
            }
            if (json.size() > 1) json += ',';
            json += "{\"name\":\"" + esc + "\",\"size\":" + std::to_string(static_cast<long long>(st.st_size)) + "}";
        }
        closedir(d);
    }
    json += "]";
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json.c_str(), json.size());
}

esp_err_t DeleteBook(httpd_req_t* req) {
    const std::string name = SafeName(UrlDecode(req->uri + strlen("/books/")));
    if (name.empty() || remove((BooksDir() + "/" + name).c_str()) != 0) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
    }
    ESP_LOGI(TAG, "deleted %s", name.c_str());
    return httpd_resp_sendstr(req, "ok");
}

esp_err_t PutUpload(httpd_req_t* req) {
    const std::string name = SafeName(UrlDecode(req->uri + strlen("/upload/")));
    if (name.empty() || !IsBookName(name)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "not a book");
    const std::string dir = FolderFor(name);
    mkdir(dir.c_str(), 0775);
    // A firmware (.bin) becomes the update file at the card's root (Settings › Cập nhật phần mềm).
    const bool firmware = name.size() > 4 && strcasecmp(name.c_str() + name.size() - 4, ".bin") == 0;
    const std::string path = firmware ? std::string(METALIO_SD_MOUNT) + "/inkdesk-update.bin" : dir + "/" + name;
    const std::string tmp = path + ".part";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "card");
    static char buf[16 * 1024];
    size_t left = req->content_len, total = 0;
    bool ok = true;
    while (left > 0) {
        const int got = httpd_req_recv(req, buf, std::min(left, sizeof(buf)));
        if (got == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (got <= 0 || fwrite(buf, 1, got, f) != static_cast<size_t>(got)) {
            ok = false;
            break;
        }
        left -= got;
        total += got;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(tmp.c_str());
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write");
    }
    remove(path.c_str());
    rename(tmp.c_str(), path.c_str());
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_received.push_back(name);
        if (g_bytes) *g_bytes += total;
    }
    ESP_LOGI(TAG, "received %s (%u bytes)", name.c_str(), static_cast<unsigned>(total));
    return httpd_resp_sendstr(req, "ok");
}

} // namespace

bool BookServer::Start() {
    if (handle_) return true;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_received.clear();
        g_bytes = &bytes_;
        bytes_ = 0;
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.uri_match_fn = httpd_uri_match_wildcard;
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 20;
    httpd_handle_t h = nullptr;
    if (httpd_start(&h, &cfg) != ESP_OK) return false;
    const httpd_uri_t uris[] = {
        {"/", HTTP_GET, GetPage, nullptr},
        {"/books", HTTP_GET, GetBooks, nullptr},
        {"/books/*", HTTP_DELETE, DeleteBook, nullptr},
        {"/upload/*", HTTP_PUT, PutUpload, nullptr},
        {"/upload/*", HTTP_POST, PutUpload, nullptr},
    };
    for (const httpd_uri_t& u : uris) httpd_register_uri_handler(h, &u);
    handle_ = h;
    ESP_LOGI(TAG, "listening");
    return true;
}

void BookServer::Stop() {
    if (!handle_) return;
    httpd_stop(static_cast<httpd_handle_t>(handle_));
    handle_ = nullptr;
    std::lock_guard<std::mutex> lock(g_mu);
    g_bytes = nullptr;
}

std::vector<std::string> BookServer::Received() const {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_received;
}
