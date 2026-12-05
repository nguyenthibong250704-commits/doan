#include "wifi.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "app_config.hpp"
#include <cstdio>
#include <cstring>

static const char *TAG = "wifi";
static char g_ip[20] = "";
static volatile bool g_online = false;

const char *wifi_ip_str()
{
    return g_ip;
}

bool wifi_is_online()
{
    return g_online;
}

static void on_event(void *, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        g_online = false;
        ESP_LOGW(TAG, "disconnected, retrying...");
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        auto *e = (ip_event_got_ip_t *)data;
        snprintf(g_ip, sizeof(g_ip), IPSTR, IP2STR(&e->ip_info.ip));
        g_online = true;
        ESP_LOGI(TAG, "Open in your browser:  http://" IPSTR "/", IP2STR(&e->ip_info.ip));
    }
}

void wifi_start()
{
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        r = nvs_flash_init();
    }
    ESP_ERROR_CHECK(r);
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));

    wifi_config_t cfg = {};
    if (strlen(app_cfg::WIFI_SSID) > 0) {
        esp_netif_create_default_wifi_sta();
        ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_event, nullptr));
        ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_event, nullptr));
        strncpy((char *)cfg.sta.ssid, app_cfg::WIFI_SSID, sizeof(cfg.sta.ssid) - 1);
        strncpy((char *)cfg.sta.password, app_cfg::WIFI_PASSWORD, sizeof(cfg.sta.password) - 1);
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &cfg));
        ESP_LOGI(TAG, "connecting to '%s' ...", app_cfg::WIFI_SSID);
    } else {
        esp_netif_create_default_wifi_ap();
        strncpy((char *)cfg.ap.ssid, app_cfg::AP_SSID, sizeof(cfg.ap.ssid) - 1);
        cfg.ap.ssid_len = strlen(app_cfg::AP_SSID);
        cfg.ap.channel = 1;
        cfg.ap.max_connection = 4;
        if (strlen(app_cfg::AP_PASSWORD) >= 8) {
            strncpy((char *)cfg.ap.password, app_cfg::AP_PASSWORD, sizeof(cfg.ap.password) - 1);
            cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
        } else {
            cfg.ap.authmode = WIFI_AUTH_OPEN;
        }
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &cfg));
        snprintf(g_ip, sizeof(g_ip), "192.168.4.1");
        ESP_LOGI(TAG, "access point '%s' started (no Internet). Join it, then open  http://192.168.4.1/", app_cfg::AP_SSID);
    }
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE); // lower latency for the live view
}
