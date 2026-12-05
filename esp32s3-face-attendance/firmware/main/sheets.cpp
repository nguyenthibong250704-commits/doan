#include "task_util.hpp"
#include "sheets.hpp"
#include "app_config.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "wifi.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

static const char *TAG = "sheets";

namespace {
struct Rec {
    char name[32];
    char result[16];
    char detail[40];
    int sim;
    int64_t t_us; // when the event happened (esp_timer clock)
};
QueueHandle_t g_q = nullptr;

// Keep text safe inside our hand-built JSON string.
void copy_clean(char *dst, size_t cap, const std::string &src)
{
    size_t n = 0;
    for (unsigned char c : src) {
        if (c < 0x20 || c == '"' || c == '\\') {
            continue;
        }
        if (n + 1 >= cap) {
            break;
        }
        dst[n++] = (char)c;
    }
    dst[n] = 0;
}

// Returns true when Google accepted the record.
// Apps Script runs doPost() on the first request and then answers with a redirect (302)
// to the result page. We do not follow it: following is unnecessary and a failure there
// would make us send the same record twice.
bool post(const Rec &r)
{
    char body[420];
    const int age_s = (int)((esp_timer_get_time() - r.t_us) / 1000000);
    int n = snprintf(body, sizeof(body),
                     "{\"token\":\"%s\",\"device\":\"%s\",\"name\":\"%s\",\"result\":\"%s\",\"sim\":%d,"
                     "\"detail\":\"%s\",\"age_s\":%d}",
                     app_cfg::SHEETS_TOKEN, app_cfg::DEVICE_NAME, r.name, r.result, r.sim, r.detail, age_s);
    if (n <= 0 || n >= (int)sizeof(body)) {
        ESP_LOGE(TAG, "record too long, dropped");
        return true; // retrying would not help
    }

    esp_http_client_config_t cfg = {};
    cfg.url = app_cfg::SHEETS_URL;
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = 15000;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.disable_auto_redirect = true;
    cfg.buffer_size = 2048; // Google's redirect header (Location) is long
    cfg.buffer_size_tx = 1024;

    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        return false;
    }
    esp_http_client_set_header(c, "Content-Type", "application/json");
    esp_http_client_set_post_field(c, body, n);
    esp_err_t err = esp_http_client_perform(c);
    int status = esp_http_client_get_status_code(c);
    esp_http_client_cleanup(c);

    const bool ok = err == ESP_OK && (status == 200 || status == 301 || status == 302 || status == 303);
    if (ok) {
        ESP_LOGI(TAG, "sent: %s %s (HTTP %d)", r.result, r.name, status);
    } else {
        ESP_LOGW(TAG, "send failed: %s (HTTP %d)", esp_err_to_name(err), status);
    }
    return ok;
}

void sheets_task(void *)
{
    for (;;) {
        Rec r;
        xQueuePeek(g_q, &r, portMAX_DELAY); // keep it queued until it is really sent
        int attempts = 0;
        for (;;) {
            if (!wifi_is_online()) {
                vTaskDelay(pdMS_TO_TICKS(3000)); // wait for the Internet; does not count as an attempt
                continue;
            }
            if (post(r)) {
                break;
            }
            if (++attempts >= 10) {
                ESP_LOGE(TAG, "giving up on record for '%s' after %d attempts", r.name, attempts);
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(std::min(5000 * attempts, 60000)));
        }
        xQueueReceive(g_q, &r, 0);
    }
}
} // namespace

void sheets_start()
{
    if (!app_cfg::SHEETS_ENABLE) {
        ESP_LOGI(TAG, "Google Sheets disabled (app_config.hpp)");
        return;
    }
    if (strlen(app_cfg::WIFI_SSID) == 0) {
        ESP_LOGW(TAG, "WIFI_SSID is empty: the board runs its own access point, which has no Internet. "
                      "Google Sheets will not work until WIFI_SSID is set.");
    }
    g_q = xQueueCreate(24, sizeof(Rec));
    spawn_task_psram(sheets_task, "sheets", 10240, nullptr, 3, tskNO_AFFINITY);
    ESP_LOGI(TAG, "Google Sheets logging on");
}

void sheets_log(const std::string &name, const std::string &result, int sim, const std::string &detail)
{
    if (!g_q) {
        return;
    }
    Rec r = {};
    copy_clean(r.name, sizeof(r.name), name);
    copy_clean(r.result, sizeof(r.result), result);
    copy_clean(r.detail, sizeof(r.detail), detail);
    r.sim = sim;
    r.t_us = esp_timer_get_time();
    if (xQueueSend(g_q, &r, 0) != pdTRUE) {
        ESP_LOGW(TAG, "queue full, record dropped");
    }
}
