#include "wall_clock.hpp"
#include "app_config.hpp"

#include <cstdlib>
#include <ctime>

#include "esp_log.h"
#include "esp_netif_sntp.h"

static const char *TAG = "clock";

void clock_start()
{
    setenv("TZ", app_cfg::TIMEZONE, 1);
    tzset();
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(app_cfg::NTP_SERVER);
    esp_err_t e = esp_netif_sntp_init(&cfg);
    ESP_LOGI(TAG, "SNTP %s (%s)", app_cfg::NTP_SERVER, esp_err_to_name(e));
}

bool clock_valid()
{
    return time(nullptr) > 1700000000; // later than Nov 2023 = has been set by SNTP
}

std::string clock_fmt(const char *fmt)
{
    if (!clock_valid()) {
        return "";
    }
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char buf[48];
    size_t n = strftime(buf, sizeof(buf), fmt, &tmv);
    return std::string(buf, n);
}
