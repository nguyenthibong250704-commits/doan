#include "web_view.hpp"
#include "app.hpp"
#include "sdcard.hpp"
#include "rfid.hpp"
#include <algorithm>
#include <dirent.h>
#include <functional>
#include "dl_image_jpeg.hpp"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "frame_hub.hpp"
#include "app_config.hpp"
#include "sdkconfig.h"
#include "status.hpp"
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

static const char *TAG = "web";

// web/index.html is linked into the firmware (EMBED_TXTFILES in CMakeLists.txt).
extern const char index_html_start[] asm("_binary_index_html_start");

// ----------------------------------------------------------------- helpers
static std::string url_decode(const std::string &s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) &&
            isxdigit((unsigned char)s[i + 2])) {
            o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        } else if (s[i] == '+') {
            o += ' ';
        } else {
            o += s[i];
        }
    }
    return o;
}

static std::string query_param(httpd_req_t *req, const char *key)
{
    char q[256];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK) {
        return "";
    }
    char v[192];
    if (httpd_query_key_value(q, key, v, sizeof(v)) != ESP_OK) {
        return "";
    }
    return url_decode(v);
}

static esp_err_t send_json(httpd_req_t *req, const std::string &body)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, body.c_str(), HTTPD_RESP_USE_STRLEN);
}

static esp_err_t send_error(httpd_req_t *req, const char *msg)
{
    return send_json(req, std::string("{\"ok\":false,\"error\":\"") + msg + "\"}");
}

// ---------------------------------------------------------------- handlers
static esp_err_t h_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t h_status(httpd_req_t *req)
{
    return send_json(req, status_json((int)g_store.people().size(), g_store.count()));
}

static esp_err_t h_people(httpd_req_t *req)
{
    std::string o = "{\"people\":[";
    bool first = true;
    for (auto &p : g_store.people()) {
        o += (first ? "" : ",");
        o += "{\"n\":\"" + p.first + "\",\"c\":" + std::to_string(p.second) + ",\"uid\":\"" + rfid_uid_for(p.first) + "\"}";
        first = false;
    }
    o += "],\"total\":" + std::to_string(g_store.count()) + ",\"max\":" + std::to_string(CONFIG_ATT_MAX_FEATS) + "}";
    return send_json(req, o);
}

// Body = one JPEG (the page already shrank it). Decoded, face found, embedding stored.
static esp_err_t h_enroll_image(httpd_req_t *req)
{
    std::string name = FaceStore::sanitize(query_param(req, "name"));
    if (name.empty()) {
        return send_error(req, "thiếu tên người");
    }
    const size_t max_len = (size_t)CONFIG_ATT_UPLOAD_MAX_KB * 1024;
    size_t len = req->content_len;
    if (len == 0 || len > max_len) {
        return send_error(req, "ảnh rỗng hoặc quá lớn");
    }
    uint8_t *buf = (uint8_t *)heap_caps_malloc(len, MALLOC_CAP_SPIRAM);
    if (!buf) {
        return send_error(req, "hết bộ nhớ");
    }
    size_t got = 0;
    int idle = 0;
    while (got < len) {
        int r = httpd_req_recv(req, (char *)buf + got, len - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT && ++idle < 10) {
            continue;
        }
        if (r <= 0) {
            heap_caps_free(buf);
            return ESP_FAIL;
        }
        got += r;
    }

    dl::image::jpeg_img_t jpg = {.data = buf, .data_len = len};
    dl::image::img_t img = dl::image::sw_decode_jpeg(jpg, dl::image::DL_IMAGE_PIX_TYPE_RGB888);
    heap_caps_free(buf);
    if (!img.data) {
        return send_error(req, "không giải mã được JPEG");
    }
    FaceObservation obs;
    bool ok = g_engine->observe(img, obs);
    heap_caps_free(img.data);
    if (!ok) {
        return send_error(req, obs.num_faces > 0 ? "không lấy được 5 điểm landmark" : "không thấy khuôn mặt");
    }
    if (!g_store.add(name, obs.feat.data())) {
        return send_error(req, "dataset đã đầy hoặc ghi flash lỗi");
    }
    char o[96];
    snprintf(o, sizeof(o), "{\"ok\":true,\"score\":%.3f,\"faces\":%d}", obs.det_score, obs.num_faces);
    return send_json(req, o);
}

static esp_err_t h_enroll_camera(httpd_req_t *req)
{
    std::string name = FaceStore::sanitize(query_param(req, "name"));
    std::string n = query_param(req, "n");
    int samples = n.empty() ? app_cfg::ENROLL_SAMPLES : atoi(n.c_str());
    if (name.empty() || samples < 1 || samples > 20) {
        return send_error(req, "tên trống hoặc số mẫu không hợp lệ");
    }
    if (!app_request_enroll(name.c_str(), samples)) {
        return send_error(req, "thiết bị đang bận");
    }
    return send_json(req, "{\"ok\":true,\"name\":\"" + name + "\"}");
}

static esp_err_t h_delete(httpd_req_t *req)
{
    std::string name=FaceStore::sanitize(query_param(req, "name"));
    int n = g_store.remove_person(name);
    rfid_unbind_person(name);
    return send_json(req, "{\"ok\":true,\"removed\":" + std::to_string(n) + "}");
}

static esp_err_t h_clear(httpd_req_t *req)
{
    g_store.clear();
    rfid_clear_all();
    return send_json(req, "{\"ok\":true}");
}

static esp_err_t h_thr(httpd_req_t *req)
{
    int pct = atoi(query_param(req, "pct").c_str());
    if (pct < 1 || pct > 99) {
        return send_error(req, "ngưỡng phải từ 1 đến 99");
    }
    g_thr = pct / 100.0f;
    return send_json(req, "{\"ok\":true}");
}

// RFID card registration: POST /api/rfid_arm?name=...
static esp_err_t h_rfid_arm(httpd_req_t *req)
{
    std::string name=FaceStore::sanitize(query_param(req,"name"));
    if(name.empty()) return send_error(req,"ten khong hop le");
    if(!rfid_arm(name)) return send_error(req,"khong the bat che do dang ky RFID; kiem tra the SD");
    return send_json(req,"{\"ok\":true,\"name\":\""+name+"\",\"message\":\"Hay dua the vao dau doc\"}");
}
static esp_err_t h_rfid_status(httpd_req_t *req)
 {
//     bool done=false;std::string name,uid,error;bool active=rfid_arm_status(done,name,uid,error);
//     return send_json(req,"{\"ok\":true,\"active\":"+(active&&!done?"true":"false")+",\"done\":"+(done?"true":"false")+",\"name\":\""+name+"\",\"uid\":\""+uid+"\",\"error\":\""+error+"\"}");
    bool done = false;
    std::string name, uid, error;
    bool active = rfid_arm_status(done, name, uid, error);

    std::string body = std::string("{\"ok\":true,\"active\":") + ((active && !done) ? "true" : "false")
                     + ",\"done\":" + (done ? "true" : "false")
                     + ",\"name\":\"" + name
                     + "\",\"uid\":\"" + uid
                     + "\",\"error\":\"" + error + "\"}";
    return send_json(req, body);
 }


static esp_err_t h_rfid_cancel(httpd_req_t *req){rfid_cancel_arm();return send_json(req,"{\"ok\":true}");}

// MJPEG stream on its own server (port 81) so it never blocks the API.
[[maybe_unused]] static esp_err_t h_stream(httpd_req_t *req)
{
    httpd_resp_set_type(req, "multipart/x-mixed-replace;boundary=frame");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    hub_viewer_add(+1);
    std::vector<uint8_t> jpg;
    uint32_t seq = 0;
    esp_err_t res = ESP_OK;
    while (res == ESP_OK) {
        if (!hub_get_jpeg(jpg, seq, 1000)) {
            continue; // no new frame yet; keep waiting while the client stays connected
        }
        char hdr[96];
        int n = snprintf(hdr, sizeof(hdr), "\r\n--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                         (unsigned)jpg.size());
        res = httpd_resp_send_chunk(req, hdr, n);
        if (res == ESP_OK) {
            res = httpd_resp_send_chunk(req, (const char *)jpg.data(), jpg.size());
        }
    }
    hub_viewer_add(-1);
    return res;
}

// ---- microSD: attendance log and photos ------------------------------------
static esp_err_t send_file(httpd_req_t *req, const char *path, const char *ctype, const char *download_name)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "not found");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, ctype);
    if (download_name) {
        std::string h = std::string("attachment; filename=\"") + download_name + "\"";
        httpd_resp_set_hdr(req, "Content-Disposition", h.c_str());
    }
    char *buf = (char *)heap_caps_malloc(4096, MALLOC_CAP_SPIRAM);
    if (!buf) {
        fclose(f);
        return httpd_resp_send_500(req);
    }
    size_t n;
    esp_err_t r = ESP_OK;
    while ((n = fread(buf, 1, 4096, f)) > 0) {
        if (httpd_resp_send_chunk(req, buf, n) != ESP_OK) {
            r = ESP_FAIL;
            break;
        }
    }
    heap_caps_free(buf);
    fclose(f);
    if (r == ESP_OK) {
        httpd_resp_send_chunk(req, nullptr, 0);
    }
    return r;
}

static esp_err_t h_log_csv(httpd_req_t *req)
{
    if (!sd_ok()) {
        return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "no SD card");
    }
    return send_file(req, "/sdcard/attendance.csv", "text/csv; charset=utf-8", "attendance.csv");
}

static esp_err_t h_photo(httpd_req_t *req)
{
    std::string f = query_param(req, "f");
    for (char c : f) {
        if (!isalnum((unsigned char)c) && c != '_' && c != '-' && c != '.') {
            return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
        }
    }
    if (f.empty() || f.find("..") != std::string::npos) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "bad name");
    }
    return send_file(req, ("/sdcard/photos/" + f).c_str(), "image/jpeg", nullptr);
}

static esp_err_t h_photos(httpd_req_t *req)
{
    if (!sd_ok()) {
        httpd_resp_set_type(req, "text/html; charset=utf-8");
        return httpd_resp_sendstr(req, "<meta charset=utf-8><body style='font-family:sans-serif'>Chưa có thẻ nhớ.</body>");
    }
    std::vector<std::string> names;
    if (DIR *d = opendir("/sdcard/photos")) {
        while (dirent *e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() > 4 && n.compare(n.size() - 4, 4, ".jpg") == 0) {
                names.push_back(n);
            }
        }
        closedir(d);
    }
    std::sort(names.begin(), names.end(), std::greater<std::string>()); // newest first (names start with the time)
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr_chunk(req, "<meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
                                  "<title>Ảnh điểm danh</title><body style='font-family:sans-serif;margin:12px'>"
                                  "<a href='/'>&larr; Trang chính</a> &nbsp; <a href='/log.csv'>Tải attendance.csv</a>"
                                  "<h3>Ảnh điểm danh gần đây</h3><div style='display:flex;flex-wrap:wrap;gap:10px'>");
    int shown = 0;
    for (const auto &n : names) {
        if (++shown > 60) {
            break;
        }
        std::string h = "<figure style='margin:0;width:160px'><a href='/photo?f=" + n + "'><img loading=lazy src='/photo?f=" + n +
                        "' width=160 style='border-radius:6px'></a><figcaption style='font-size:12px;word-break:break-all'>" + n +
                        "</figcaption></figure>";
        httpd_resp_sendstr_chunk(req, h.c_str());
    }
    if (names.empty()) {
        httpd_resp_sendstr_chunk(req, "<p>Chưa có ảnh nào.</p>");
    }
    httpd_resp_sendstr_chunk(req, "</div></body>");
    return httpd_resp_sendstr_chunk(req, nullptr);
}

static void reg(httpd_handle_t s, const char *uri, httpd_method_t m, esp_err_t (*fn)(httpd_req_t *))
{
    httpd_uri_t u = {};
    u.uri = uri;
    u.method = m;
    u.handler = fn;
    ESP_ERROR_CHECK(httpd_register_uri_handler(s, &u));
}

void web_start()
{
    // =========================================
    // HTTP SERVER - PORT 80 (WEB/API)
    // =========================================
    httpd_config_t c = HTTPD_DEFAULT_CONFIG();
    c.max_uri_handlers = 20;
    c.stack_size = 8192;
    c.recv_wait_timeout = 10;
    c.lru_purge_enable = true;
    c.max_open_sockets = 4; // 2 web servers share only CONFIG_LWIP_MAX_SOCKETS sockets (see sdkconfig.defaults)

    httpd_handle_t api = nullptr;

    ESP_LOGI(TAG, "free internal RAM before web server: %u bytes (largest block %u)",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));

    esp_err_t err = httpd_start(&api, &c);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "web server (port 80) failed: %s - not enough internal RAM?",
                 esp_err_to_name(err));
        return;
    }

    // Đăng ký các API hiện tại
    reg(api, "/", HTTP_GET, h_root);
    reg(api, "/api/status", HTTP_GET, h_status);
    reg(api, "/api/people", HTTP_GET, h_people);
    reg(api, "/api/enroll_image", HTTP_POST, h_enroll_image);
    reg(api, "/api/enroll_camera", HTTP_POST, h_enroll_camera);
    reg(api, "/api/delete", HTTP_POST, h_delete);
    reg(api, "/api/clear", HTTP_POST, h_clear);
    reg(api, "/api/thr", HTTP_POST, h_thr);
    reg(api, "/api/rfid_arm", HTTP_POST, h_rfid_arm);
    reg(api, "/api/rfid_status", HTTP_GET, h_rfid_status);
    reg(api, "/api/rfid_cancel", HTTP_POST, h_rfid_cancel);
    reg(api, "/photos", HTTP_GET, h_photos);
    reg(api, "/photo", HTTP_GET, h_photo);
    reg(api, "/log.csv", HTTP_GET, h_log_csv);

    ESP_LOGI(TAG, "web page for dataset registration is up on port 80");


    // =========================================
    // MJPEG CAMERA STREAM - PORT 81
    // =========================================
    httpd_config_t sc = HTTPD_DEFAULT_CONFIG();

    sc.server_port = 81;
    sc.ctrl_port = 32769;
    sc.max_uri_handlers = 4;
    sc.stack_size = 8192;
    sc.max_open_sockets = 2;

    httpd_handle_t stream = nullptr;

    esp_err_t stream_err = httpd_start(&stream, &sc);

    if (stream_err == ESP_OK) {
        reg(stream, "/stream", HTTP_GET, h_stream);

        ESP_LOGI(TAG, "Camera stream started on port 81");
    } else {
        ESP_LOGE(TAG, "Camera stream failed: %s",
                 esp_err_to_name(stream_err));
    }
}
