#include "book_server.h"

#include "ai_config.h"
#include "file_ops.h"
#include "metalio_bsp.h"
#include "net_util.h"
#include "wifi.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sys/stat.h>

#include <esp_attr.h>
#include <esp_http_server.h>
#include <esp_log.h>

#define TAG "FileServer"

namespace {

std::mutex g_mu;
std::vector<std::string> g_received;
uint64_t* g_bytes = nullptr;
std::string g_protected; // full path of the open book
std::string g_hostname;  // the device's DHCP name, an allowed Host
std::string g_ai_code;   // the pairing code of the "Trợ lý AI" page ("" while it is closed)
std::vector<std::string> g_ai_received; // vendors whose key arrived

std::string UrlDecode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            char hex[3] = {s[i + 1], s[i + 2], 0};
            out += static_cast<char>(strtol(hex, nullptr, 16));
            i += 2;
        } else {
            out += s[i] == '+' ? ' ' : s[i];
        }
    }
    return out;
}

// A query value, decoded ("" if missing). One with a NUL in it ("%00") is
// refused: the checks see the whole string but the card only what is
// before the NUL ("/%00" would pass as a folder and delete the card's root).
std::string Query(httpd_req_t* req, const char* key) {
    const size_t len = httpd_req_get_url_query_len(req);
    if (len == 0 || len > 2048) return {};
    std::string q(len + 1, '\0');
    if (httpd_req_get_url_query_str(req, q.data(), q.size()) != ESP_OK) return {};
    std::string v(len + 1, '\0');
    if (httpd_query_key_value(q.c_str(), key, v.data(), v.size()) != ESP_OK) return {};
    v.resize(strlen(v.c_str()));
    std::string decoded = UrlDecode(v);
    if (decoded.find('\0') != std::string::npos) return {};
    return decoded;
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) continue;
        out += c;
    }
    return out;
}

esp_err_t Fail(httpd_req_t* req, httpd_err_code_t code, const char* why) { return httpd_resp_send_err(req, code, why); }

// A change to the card (upload, delete, rename, new folder) comes from our
// own page, which sends "X-Inkdesk: 1". Any other web page the phone has open
// could otherwise post to the device's address (a form or fetch needs no
// permission for a plain POST) and delete the books; a custom header makes
// the browser ask first (CORS), which this server never grants.
bool FromOurPage(httpd_req_t* req) {
    char v[4] = {};
    return httpd_req_get_hdr_value_str(req, "X-Inkdesk", v, sizeof(v)) == ESP_OK && strcmp(v, "1") == 0;
}

// DNS rebinding: a page on some web site whose name its owner later points at
// the device's address would be "same origin" with this server and could
// read and change the card from the phone's browser (the X-Inkdesk header
// is no help then). Its requests carry that site's name as Host: only the
// device's addresses and names are served (net_util HostAllowed), on every
// path, reading ones too.
esp_err_t Guarded(httpd_req_t* req) {
    std::string own;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        own = g_hostname;
    }
    std::string host;
    const size_t len = httpd_req_get_hdr_value_len(req, "Host");
    if (len > 0 && len < 256) {
        host.assign(len + 1, '\0');
        if (httpd_req_get_hdr_value_str(req, "Host", host.data(), host.size()) != ESP_OK) host.clear();
        host.resize(strlen(host.c_str()));
    }
    if (!HostAllowed(host, own)) {
        ESP_LOGW(TAG, "refused Host \"%s\"", host.c_str());
        return Fail(req, HTTPD_403_FORBIDDEN, "forbidden");
    }
    return reinterpret_cast<esp_err_t (*)(httpd_req_t*)>(req->user_ctx)(req);
}

// The card's names ignore case ("Books/A.epub" is "books/a.epub"): compared lower-cased.
std::string Lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

constexpr const char kNameTaken[] = "Không lưu được tệp (trùng tên thư mục?)";

// No entry of that name, or a regular file (one an upload may replace).
bool NothingOrFile(const std::string& abs) {
    struct stat st = {};
    return stat(abs.c_str(), &st) != 0 || S_ISREG(st.st_mode);
}

bool IsProtected(const std::string& abs) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_protected.empty()) return false;
    const std::string a = Lower(abs), p = Lower(g_protected);
    return a == p || p.compare(0, a.size() + 1, a + "/") == 0;
}

const char kPage[] = R"HTML(<!doctype html><html lang="vi"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>inkdesk · tệp</title>
<style>body{font-family:system-ui,sans-serif;max-width:760px;margin:16px auto;padding:0 14px;color:#111}
h1{font-size:20px;margin:8px 0}#path{font-size:15px;margin:8px 0;word-break:break-all}#path a{color:#111}
.bar{display:flex;gap:8px;flex-wrap:wrap;margin:10px 0}button,label.b{font-size:15px;padding:7px 14px;border:2px solid #111;
background:#fff;border-radius:18px;cursor:pointer}label.b{display:inline-block}.p{background:#111;color:#fff}
table{width:100%;border-collapse:collapse}td{padding:9px 4px;border-bottom:1px solid #ccc;font-size:15px}
td.s{color:#666;white-space:nowrap;text-align:right}td.a{white-space:nowrap;text-align:right}td.a button{font-size:13px;padding:3px 9px;margin-left:4px}
.d{cursor:pointer;font-weight:600}#log{white-space:pre-line;color:#333;font-size:14px}progress{width:100%}</style></head>
<body><h1>inkdesk · Quản lý tệp</h1><div id="path"></div>
<div class="bar"><label class="b p">Tải tệp lên<input type="file" id="f" multiple hidden onchange="up()"></label>
<button onclick="mk()">Thư mục mới</button><button onclick="ls(cur)">Làm mới</button></div>
<progress id="pg" value="0" max="1" hidden></progress><p id="log"></p><table id="t"></table>
<script>let cur='/';const q=s=>encodeURIComponent(s);const j=(a,b)=>a=='/'?'/'+b:a+'/'+b;
function kb(n){return n>=1048576?(n/1048576).toFixed(1)+' MB':Math.ceil(n/1024)+' KB'}
async function ls(p){const r=await fetch('/api/list?path='+q(p));if(!r.ok){log('Không mở được '+p);return}
const o=await r.json();cur=o.path;let h='<a href="#" onclick="ls(\'/\')">Thẻ nhớ</a>',acc='';
for(const x of cur.split('/').filter(Boolean)){acc+='/'+x;h+=' / <a href="#" onclick="ls(\''+acc.replace(/'/g,"\\'")+'\')">'+x+'</a>'}
document.getElementById('path').innerHTML=h;const t=document.getElementById('t');t.innerHTML='';
if(cur!='/'){const tr=t.insertRow();tr.innerHTML='<td class="d" colspan=3>‹ Lên trên</td>';tr.onclick=()=>ls(cur.replace(/\/[^/]*$/,'')||'/')}
for(const e of o.entries){const tr=t.insertRow(),p=j(cur,e.name);const n=tr.insertCell();n.textContent=(e.dir?'▸ ':'')+e.name;
if(e.dir){n.className='d';n.onclick=()=>ls(p)}tr.insertCell().className='s';tr.cells[1].textContent=e.dir?'':kb(e.size);
const a=tr.insertCell();a.className='a';if(!e.dir)a.appendChild(btn('Tải về',()=>location='/api/download?path='+q(p)));
a.appendChild(btn('Đổi tên',()=>rn(p,e.name)));a.appendChild(btn('Xoá',()=>del(p,e.name,e.dir)))}}
function btn(t,f){const b=document.createElement('button');b.textContent=t;b.onclick=ev=>{ev.stopPropagation();f()};return b}
function log(s){document.getElementById('log').textContent=s}
async function post(u){const r=await fetch(u,{method:'POST',headers:{'X-Inkdesk':'1'}});if(!r.ok)log(await r.text());ls(cur)}
function del(p,n,d){if(confirm('Xoá '+(d?'thư mục ':'')+n+(d?' và mọi thứ trong đó':'')+'?'))post('/api/delete?path='+q(p))}
function rn(p,n){const v=prompt('Tên mới',n);if(v&&v!=n)post('/api/rename?path='+q(p)+'&name='+q(v))}
function mk(){const v=prompt('Tên thư mục mới');if(v)post('/api/mkdir?path='+q(cur)+'&name='+q(v))}
function send(f){return new Promise(ok=>{const x=new XMLHttpRequest(),pg=document.getElementById('pg');
x.open('PUT','/api/upload?path='+q(cur)+'&name='+q(f.name));x.setRequestHeader('X-Inkdesk','1');pg.hidden=false;
x.upload.onprogress=e=>{pg.max=e.total;pg.value=e.loaded};x.onloadend=()=>ok(x.status==200);x.send(f)})}
async function up(){const fs=document.getElementById('f').files;let s='';
for(const f of fs){log(s+'Đang gửi '+f.name+'…');s+=(await send(f)?'Xong: ':'Lỗi: ')+f.name+'\n'}
log(s);document.getElementById('pg').hidden=true;document.getElementById('f').value='';ls(cur)}
ls('/');</script></body></html>)HTML";

esp_err_t GetPage(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, kPage, HTTPD_RESP_USE_STRLEN);
}

// "Trợ lý AI": paste a key from a phone (the device's QR code opens
// /ai?c=<code>). The key travels in the POST body only, never in a URL, and
// is neither logged nor written to the card.
const char kAiPage[] = R"HTML(<!doctype html><html lang="vi"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>inkdesk · Trợ lý AI</title>
<style>body{font-family:system-ui,sans-serif;max-width:560px;margin:16px auto;padding:0 14px;color:#111}
h1{font-size:20px}label{display:block;margin:14px 0 4px;font-weight:600}select,input{width:100%;box-sizing:border-box;
font-size:16px;padding:9px;border:2px solid #111;border-radius:10px}button{margin-top:18px;font-size:16px;padding:10px 20px;
border:0;border-radius:20px;background:#111;color:#fff}#log{margin-top:14px;font-size:15px}small{color:#555}</style></head>
<body><h1>inkdesk · Trợ lý AI</h1><p><small>Dán key của bạn. Key chỉ lưu trong máy đọc sách (không ghi ra thẻ nhớ); màn hình chỉ hiện 4 ký tự cuối.</small></p>
<label>Hãng</label><select id="v"><option value="gemini">Gemini (Google AI Studio)</option>
<option value="openai">ChatGPT (OpenAI)</option><option value="claude">Claude (Anthropic)</option></select>
<label>Key</label><input id="k" type="password" autocomplete="off" autocapitalize="off" spellcheck="false" placeholder="Dán key vào đây">
<label>Mô hình <small>(để trống: mặc định, bản nhanh và rẻ)</small></label><input id="m" autocapitalize="off" spellcheck="false">
<button onclick="go()">Lưu vào máy</button><p id="log"></p>
<script>const c=new URLSearchParams(location.search).get('c')||'';
async function go(){const k=document.getElementById('k').value.trim();if(!k){log('Chưa dán key');return}
const b='c='+encodeURIComponent(c)+'&v='+document.getElementById('v').value+'&k='+encodeURIComponent(k)+'&m='+encodeURIComponent(document.getElementById('m').value.trim());
const r=await fetch('/api/ai',{method:'POST',headers:{'X-Inkdesk':'1','Content-Type':'application/x-www-form-urlencoded'},body:b});
log(await r.text());if(r.ok)document.getElementById('k').value=''}
function log(s){document.getElementById('log').textContent=s}</script></body></html>)HTML";

esp_err_t GetAiPage(httpd_req_t* req) {
    {
        std::lock_guard<std::mutex> lock(g_mu);
        if (g_ai_code.empty()) return Fail(req, HTTPD_404_NOT_FOUND, "Mở Cài đặt › Trợ lý AI › Dán key trên máy trước");
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, kAiPage, HTTPD_RESP_USE_STRLEN);
}

// A form field of an urlencoded body, decoded.
std::string FormField(const std::string& body, const char* key) {
    const std::string k = std::string(key) + "=";
    size_t at = 0;
    while (at < body.size()) {
        size_t end = body.find('&', at);
        if (end == std::string::npos) end = body.size();
        if (body.compare(at, k.size(), k) == 0) return UrlDecode(body.substr(at + k.size(), end - at - k.size()));
        at = end + 1;
    }
    return {};
}

esp_err_t PostAi(httpd_req_t* req) {
    if (!FromOurPage(req)) return Fail(req, HTTPD_403_FORBIDDEN, "forbidden");
    if (req->content_len == 0 || req->content_len > 2048) return Fail(req, HTTPD_400_BAD_REQUEST, "bad request");
    std::string body(req->content_len, ' ');
    size_t got = 0;
    while (got < body.size()) {
        const int n = httpd_req_recv(req, body.data() + got, body.size() - got);
        if (n <= 0) return Fail(req, HTTPD_400_BAD_REQUEST, "bad request");
        got += static_cast<size_t>(n);
    }
    std::string code;
    {
        std::lock_guard<std::mutex> lock(g_mu);
        code = g_ai_code;
    }
    const std::string sent = FormField(body, "c");
    // Compared in full whatever the first difference (no timing hint).
    bool same = !code.empty() && sent.size() == code.size();
    for (size_t i = 0; same && i < code.size(); ++i) same &= sent[i] == code[i];
    unsigned diff = 0;
    for (size_t i = 0; i < std::min(sent.size(), code.size()); ++i) diff |= static_cast<unsigned char>(sent[i] ^ code[i]);
    if (!same || diff != 0) return Fail(req, HTTPD_403_FORBIDDEN, "Mã không đúng: quét lại mã QR trên máy");
    AiVendor v;
    if (!AiVendorFromId(FormField(body, "v"), &v) || v == AiVendor::kXiaozhi) return Fail(req, HTTPD_400_BAD_REQUEST, "Hãng lạ");
    AiConfig& cfg = AiConfig::Get();
    if (!cfg.SetKey(v, FormField(body, "k"))) return Fail(req, HTTPD_400_BAD_REQUEST, "Key không hợp lệ (dán đủ, không có dấu cách)");
    const std::string model = FormField(body, "m");
    if (!model.empty()) cfg.SetModel(v, model);
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_ai_received.push_back(AiVendorName(v));
    }
    return httpd_resp_sendstr(req, (std::string("Đã lưu key ") + AiVendorName(v) + " (" + cfg.KeyTail(v) + ")").c_str());
}

esp_err_t GetList(httpd_req_t* req) {
    std::string card = Query(req, "path");
    if (card.empty()) card = "/";
    std::string abs;
    struct stat st = {};
    if (!fileops::ToAbsolute(card, &abs) || stat(abs.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
        return Fail(req, HTTPD_404_NOT_FOUND, "no such folder");
    }
    std::string json = "{\"path\":\"" + JsonEscape(fileops::ToCardPath(abs)) + "\",\"entries\":[";
    bool first = true;
    for (const fileops::Entry& e : fileops::List(abs)) {
        if (!first) json += ',';
        first = false;
        json += "{\"name\":\"" + JsonEscape(e.name) + "\",\"dir\":" + (e.dir ? "true" : "false") +
                ",\"size\":" + std::to_string(static_cast<unsigned long long>(e.size)) + "}";
    }
    json += "]}";
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json.c_str(), json.size());
}

esp_err_t PutUpload(httpd_req_t* req) {
    if (!FromOurPage(req)) return Fail(req, HTTPD_403_FORBIDDEN, "forbidden");
    std::string dir;
    const std::string name = fileops::SafeName(Query(req, "name"));
    std::string card = Query(req, "path");
    if (card.empty()) card = "/";
    if (name.empty() || !fileops::ToAbsolute(card, &dir)) return Fail(req, HTTPD_400_BAD_REQUEST, "bad name or folder");
    const std::string path = dir + "/" + name, tmp = path + ".part";
    if (IsProtected(path)) return Fail(req, HTTPD_400_BAD_REQUEST, "Sách đang mở trên máy, đóng sách rồi thử lại");
    if (!NothingOrFile(path)) return Fail(req, HTTPD_400_BAD_REQUEST, kNameTaken);
    FILE* f = fopen(tmp.c_str(), "wb");
    if (f == nullptr) return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, "card");
    // In PSRAM (EXT_RAM_BSS_ATTR): 24 KB of internal RAM were held by these
    // two buffers even when no book was being sent (30 November 2026).
    EXT_RAM_BSS_ATTR static char buf[16 * 1024];
    size_t left = req->content_len, total = 0;
    bool ok = true;
    int timeouts = 0; // in a row: a phone gone mid-upload never closes the socket, and the server would wait forever
    while (left > 0) {
        const int got = httpd_req_recv(req, buf, std::min(left, sizeof(buf)));
        if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3) continue;
        if (got <= 0 || fwrite(buf, 1, got, f) != static_cast<size_t>(got)) {
            ok = false;
            break;
        }
        timeouts = 0;
        left -= got;
        total += got;
    }
    ok = fclose(f) == 0 && ok;
    if (!ok) {
        remove(tmp.c_str());
        return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, "write");
    }
    // Only a file is replaced: remove() on FAT also deletes an empty folder,
    // which the upload would then take the place of. Asked again here: a
    // folder may have been made while the body came in.
    struct stat st = {};
    const bool exists = stat(path.c_str(), &st) == 0;
    if ((exists && !S_ISREG(st.st_mode)) || (exists && remove(path.c_str()) != 0) || rename(tmp.c_str(), path.c_str()) != 0) {
        remove(tmp.c_str());
        return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, kNameTaken);
    }
    {
        std::lock_guard<std::mutex> lock(g_mu);
        g_received.push_back(fileops::ToCardPath(path));
        if (g_bytes) *g_bytes += total;
    }
    ESP_LOGI(TAG, "received %s (%u bytes)", path.c_str(), static_cast<unsigned>(total));
    return httpd_resp_sendstr(req, "ok");
}

esp_err_t GetDownload(httpd_req_t* req) {
    std::string abs;
    struct stat st = {};
    if (!fileops::ToAbsolute(Query(req, "path"), &abs) || stat(abs.c_str(), &st) != 0 || S_ISDIR(st.st_mode)) {
        return Fail(req, HTTPD_404_NOT_FOUND, "no such file");
    }
    FILE* f = fopen(abs.c_str(), "rb");
    if (f == nullptr) return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, "card");
    const std::string name = abs.substr(abs.find_last_of('/') + 1);
    std::string encoded;
    for (unsigned char c : name) { // RFC 5987: the UTF-8 name, percent-encoded
        if (isalnum(c) || strchr("-._~", c)) encoded += static_cast<char>(c);
        else {
            char h[4];
            snprintf(h, sizeof(h), "%%%02X", c);
            encoded += h;
        }
    }
    const std::string disposition = "attachment; filename*=UTF-8''" + encoded;
    httpd_resp_set_type(req, "application/octet-stream");
    httpd_resp_set_hdr(req, "Content-Disposition", disposition.c_str());
    EXT_RAM_BSS_ATTR static char buf[8 * 1024]; // PSRAM, as PutUpload's
    size_t n;
    esp_err_t err = ESP_OK;
    while (err == ESP_OK && (n = fread(buf, 1, sizeof(buf), f)) > 0) err = httpd_resp_send_chunk(req, buf, n);
    fclose(f);
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, nullptr, 0);
    return err;
}

esp_err_t PostDelete(httpd_req_t* req) {
    if (!FromOurPage(req)) return Fail(req, HTTPD_403_FORBIDDEN, "forbidden");
    std::string abs;
    if (!fileops::ToAbsolute(Query(req, "path"), &abs) || abs == METALIO_SD_MOUNT) return Fail(req, HTTPD_400_BAD_REQUEST, "bad path");
    if (IsProtected(abs)) return Fail(req, HTTPD_400_BAD_REQUEST, "Sách đang mở trên máy, đóng sách rồi xoá");
    if (!fileops::Remove(abs)) return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Không xoá được");
    return httpd_resp_sendstr(req, "ok");
}

esp_err_t PostRename(httpd_req_t* req) {
    if (!FromOurPage(req)) return Fail(req, HTTPD_403_FORBIDDEN, "forbidden");
    std::string abs;
    if (!fileops::ToAbsolute(Query(req, "path"), &abs) || abs == METALIO_SD_MOUNT) return Fail(req, HTTPD_400_BAD_REQUEST, "bad path");
    if (IsProtected(abs)) return Fail(req, HTTPD_400_BAD_REQUEST, "Sách đang mở trên máy, đóng sách rồi đổi tên");
    if (!fileops::Rename(abs, Query(req, "name"))) return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Không đổi tên được (tên đã có?)");
    return httpd_resp_sendstr(req, "ok");
}

esp_err_t PostMkdir(httpd_req_t* req) {
    if (!FromOurPage(req)) return Fail(req, HTTPD_403_FORBIDDEN, "forbidden");
    std::string abs;
    if (!fileops::ToAbsolute(Query(req, "path"), &abs)) return Fail(req, HTTPD_400_BAD_REQUEST, "bad path");
    if (!fileops::MakeDir(abs, Query(req, "name"))) return Fail(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Không tạo được thư mục");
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
        g_hostname = Wifi::Get().Hostname();
    }
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 20;
    cfg.send_wait_timeout = 20;
    cfg.max_uri_handlers = 12;
    httpd_handle_t h = nullptr;
    if (httpd_start(&h, &cfg) != ESP_OK) return false;
    // Every path through Guarded (the Host check), the handler as its context.
    using Handler = esp_err_t (*)(httpd_req_t*);
    const struct {
        const char* uri;
        httpd_method_t method;
        Handler handler;
    } routes[] = {
        {"/", HTTP_GET, GetPage},
        {"/api/list", HTTP_GET, GetList},
        {"/api/upload", HTTP_PUT, PutUpload},
        {"/api/upload", HTTP_POST, PutUpload},
        {"/api/download", HTTP_GET, GetDownload},
        {"/api/delete", HTTP_POST, PostDelete},
        {"/api/rename", HTTP_POST, PostRename},
        {"/api/mkdir", HTTP_POST, PostMkdir},
        {"/ai", HTTP_GET, GetAiPage},
        {"/api/ai", HTTP_POST, PostAi},
    };
    for (const auto& r : routes) {
        httpd_uri_t u = {};
        u.uri = r.uri;
        u.method = r.method;
        u.handler = Guarded;
        u.user_ctx = reinterpret_cast<void*>(r.handler);
        httpd_register_uri_handler(h, &u);
    }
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

uint64_t BookServer::Bytes() const {
    // Under the lock the uploads add with: 64 bits are two words on this CPU,
    // read apart from a write they could tear.
    std::lock_guard<std::mutex> lock(g_mu);
    return bytes_;
}

std::vector<std::string> BookServer::Received() const {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_received;
}

void BookServer::SetAiPairing(const std::string& code) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_ai_code = code;
    g_ai_received.clear();
}

std::vector<std::string> BookServer::AiReceived() const {
    std::lock_guard<std::mutex> lock(g_mu);
    return g_ai_received;
}

void BookServer::SetProtected(const std::string& abs_path) {
    std::lock_guard<std::mutex> lock(g_mu);
    g_protected = abs_path;
}
