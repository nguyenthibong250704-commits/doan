#include "link.hpp"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include <cstdio>
#include <cstring>

static const char *TAG = "link";
static const uart_port_t PORT = (uart_port_t)CONFIG_ATT_LINK_UART_NUM;
static link_result_cb_t g_cb = nullptr;

void link_set_result_cb(link_result_cb_t cb)
{
    g_cb = cb;
}

// "R,OK,Nguyen_Van_A,FACE+RFID"  /  "R,DENY,CHUA_NHAN_DIEN_MAT"
static void handle_line(const char *line)
{
    ESP_LOGI(TAG, "from Arduino: %s", line);
    if (line[0] != 'R' || line[1] != ',' || !g_cb) {
        return;
    }
    std::string f[5];
    int k = 0;
    for (const char *p = line; *p && k < 5; p++) {
        if (*p == ',') {
            k++;
        } else {
            f[k] += *p;
        }
    }
    if (f[1] == "OK") {
        g_cb(true, f[2], f[3], f[4]);
    } else if (f[1] == "DENY") {
        g_cb(false, f[2], "", "");
    }
}

static void rx_task(void *)
{
    char line[128];
    int n = 0;
    for (;;) {
        uint8_t c;
        if (uart_read_bytes(PORT, &c, 1, pdMS_TO_TICKS(100)) != 1) {
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            line[n] = 0;
            if (n > 0) {
                handle_line(line);
            }
            n = 0;
        } else if (n < (int)sizeof(line) - 1) {
            line[n++] = (char)c;
        }
    }
}

void link_init()
{
    uart_config_t cfg = {};
    cfg.baud_rate = CONFIG_ATT_LINK_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(PORT, 512, 512, 0, nullptr, 0));
    ESP_ERROR_CHECK(uart_param_config(PORT, &cfg));
    ESP_ERROR_CHECK(uart_set_pin(PORT, CONFIG_ATT_LINK_TX_PIN, CONFIG_ATT_LINK_RX_PIN, UART_PIN_NO_CHANGE,
                                 UART_PIN_NO_CHANGE));
    xTaskCreate(rx_task, "link_rx", 3072, nullptr, 3, nullptr);
    ESP_LOGI(TAG, "UART%d TX=%d RX=%d %d baud", CONFIG_ATT_LINK_UART_NUM, CONFIG_ATT_LINK_TX_PIN,
             CONFIG_ATT_LINK_RX_PIN, CONFIG_ATT_LINK_BAUD);
}

void link_send_face(const std::string &name, int similarity_pct)
{
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "F,%s,%d\n", name.c_str(), similarity_pct);
    if (n > 0) {
        uart_write_bytes(PORT, buf, n);
    }
}
