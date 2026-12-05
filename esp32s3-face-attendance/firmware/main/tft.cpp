#include "tft.hpp"
#include "pins.hpp"
#include "app_config.hpp"
#include "camera.hpp"
#include "frame_hub.hpp"
#include "gfx.hpp"
#include "sdkconfig.h"
#include "task_util.hpp"
#include "status.hpp"
#include "wall_clock.hpp"
#include "wifi.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#if CONFIG_ATT_TFT_DRIVER_ILI9341
#if __has_include("esp_lcd_ili9341.h")
#include "esp_lcd_ili9341.h"
#else
#error "ILI9341 selected but the driver component is missing: run  idf.py add-dependency \"espressif/esp_lcd_ili9341\""
#endif
#endif

static const char *TAG = "tft";

// Kconfig booleans are only defined when enabled, so map them to constants.
#ifdef CONFIG_ATT_TFT_INVERT
#define K_INVERT true
#else
#define K_INVERT false
#endif
#ifdef CONFIG_ATT_TFT_SWAP_XY
#define K_SWAP_XY true
#else
#define K_SWAP_XY false
#endif
#ifdef CONFIG_ATT_TFT_MIRROR_X
#define K_MIRROR_X true
#else
#define K_MIRROR_X false
#endif
#ifdef CONFIG_ATT_TFT_MIRROR_Y
#define K_MIRROR_Y true
#else
#define K_MIRROR_Y false
#endif
#ifdef CONFIG_ATT_CAM_RGB565_BIG_ENDIAN
#define K_CAM_BE true
#else
#define K_CAM_BE false
#endif

#if CONFIG_ATT_TFT_ENABLE

static constexpr int PW = CONFIG_ATT_TFT_WIDTH;   // landscape size of the panel
static constexpr int PH = CONFIG_ATT_TFT_HEIGHT;
static constexpr int BAND_ROWS = 12;

static esp_lcd_panel_handle_t g_panel = nullptr;
static SemaphoreHandle_t g_dma_done = nullptr;

static std::mutex g_res_mu;
static std::string g_res_title, g_res_detail;
static bool g_res_ok = false;
static int64_t g_res_until_us = 0;
static int64_t g_snap_until_us = 0;         // >0: take a photo of the face as soon as one is visible
static std::string g_att_name, g_att_uid, g_att_time; // last confirmed attendance
static int64_t g_att_until_us = 0;                      // >0: name/time/photo are cleared when this moment passes
static constexpr int ATT_HOLD_MS = 10000;                // keep the name on screen this long after the person is gone (0 = forever)

void tft_show_result(bool ok, const std::string &title, const std::string &detail, const std::string &uid)
{
    std::lock_guard<std::mutex> lk(g_res_mu);
    g_res_ok = ok;
    g_res_title = ascii_fold(title);
    g_res_detail = ascii_fold(detail);
    g_res_until_us = esp_timer_get_time() + (int64_t)app_cfg::TFT_RESULT_SHOW_MS * 1000;
    if (ok) {
        g_att_name = detail;
        g_att_uid = uid;
        g_att_time = clock_valid() ? clock_fmt("%H:%M:%S %d/%m") : "--:--:--";
        g_snap_until_us = esp_timer_get_time() + 3000000;
        g_att_until_us = ATT_HOLD_MS > 0 ? esp_timer_get_time() + (int64_t)ATT_HOLD_MS * 1000 : 0;
    }
}

void tft_show_recognized(const std::string &name, int)
{
    std::lock_guard<std::mutex> lk(g_res_mu);
    g_att_name = name;
    g_att_uid = "";
    g_att_time = clock_valid() ? clock_fmt("%H:%M:%S %d/%m") : "--:--:--";
    g_snap_until_us = esp_timer_get_time() + 3000000; // photo as soon as the face is visible
    g_att_until_us = ATT_HOLD_MS > 0 ? esp_timer_get_time() + (int64_t)ATT_HOLD_MS * 1000 : 0;
}

static bool on_trans_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR((SemaphoreHandle_t)ctx, &woken);
    return woken == pdTRUE;
}

static bool lcd_init()
{
    if (pins::TFT_BL >= 0) {
        gpio_config_t bl = {};
        bl.pin_bit_mask = 1ULL << pins::TFT_BL;
        bl.mode = GPIO_MODE_OUTPUT;
        gpio_config(&bl);
        gpio_set_level((gpio_num_t)pins::TFT_BL, 1);
    }

    spi_bus_config_t bus = {};
    bus.mosi_io_num = pins::TFT_MOSI;
    bus.miso_io_num = pins::RFID_MISO;
    bus.sclk_io_num = pins::TFT_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = PW * BAND_ROWS * 2;
    if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) {
        ESP_LOGE(TAG, "SPI bus init failed (pins used by something else?)");
        return false;
    }

    esp_lcd_panel_io_handle_t io = nullptr;
    esp_lcd_panel_io_spi_config_t io_cfg = {};
    io_cfg.cs_gpio_num = pins::TFT_CS;
    io_cfg.dc_gpio_num = pins::TFT_DC;
    io_cfg.spi_mode = 0;
    io_cfg.pclk_hz = 2 * 1000 * 1000;
    io_cfg.trans_queue_depth = 1;
    io_cfg.lcd_cmd_bits = 8;
    io_cfg.lcd_param_bits = 8;
    if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &io_cfg, &io) != ESP_OK) {
        ESP_LOGE(TAG, "panel IO init failed");
        return false;
    }

    g_dma_done = xSemaphoreCreateBinary();
    xSemaphoreGive(g_dma_done);
    esp_lcd_panel_io_callbacks_t cbs = {};
    cbs.on_color_trans_done = on_trans_done;
    esp_lcd_panel_io_register_event_callbacks(io, &cbs, g_dma_done);

    esp_lcd_panel_dev_config_t pc = {};
    pc.reset_gpio_num = pins::TFT_RST;
#if CONFIG_ATT_TFT_BGR
    pc.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_BGR;
#else
    pc.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
#endif
    pc.bits_per_pixel = 16;

#if CONFIG_ATT_TFT_DRIVER_ILI9341
    esp_err_t e = esp_lcd_new_panel_ili9341(io, &pc, &g_panel);
#else
    esp_err_t e = esp_lcd_new_panel_st7789(io, &pc, &g_panel);
#endif
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "panel driver init failed (0x%x)", e);
        return false;
    }
    esp_lcd_panel_reset(g_panel);
    esp_lcd_panel_init(g_panel);
    esp_lcd_panel_invert_color(g_panel, K_INVERT);
    esp_lcd_panel_swap_xy(g_panel, K_SWAP_XY);
    esp_lcd_panel_mirror(g_panel, K_MIRROR_X, K_MIRROR_Y);
    esp_lcd_panel_disp_on_off(g_panel, true);
    return true;
}

// ===================================================================== screen layout
// The whole screen (320x240) is composed in a PSRAM frame buffer, then sent to the panel.
//
//   +--------------------------------------------------+
//   |            HE THONG DIEM DANH   (title)          |
//   +---------------------------+----------------------+
//   |                           |  20:27:39  (clock)   |
//   |   live camera + face box  |  15/12/2026          |
//   |   (176 x 132)             |  THE RFID  [uid]     |
//   |                           |  HO TEN    [name]    |
//   +---------------------------+  THOI GIAN [time]    |
//   | [photo]  live name / %    |  IP                  |
//   +---------------------------+----------------------+
static constexpr int DW = 320, DH = 240;
static_assert(PW >= DW && PH >= DH, "TFT must be at least 320x240 in landscape (menuconfig > TFT)");
static constexpr int X0 = (PW - DW) / 2, Y0 = (PH - DH) / 2;
static constexpr int CAMX = 4, CAMY = 36, CAMW = 176, CAMH = 132;
static constexpr int RPX = 184, RPW = 132; // right panel
static constexpr int SNAP = 64;

static const uint16_t C_BG = rgb565(235, 240, 245), C_NAVY = rgb565(20, 40, 80), C_TEAL = rgb565(64, 200, 200),
                      C_WHITE = rgb565(255, 255, 255), C_BORDER = rgb565(110, 130, 160), C_GRAY = rgb565(100, 110, 130),
                      C_GREEN = rgb565(22, 163, 74), C_AMBER = rgb565(217, 119, 6), C_BLUE = rgb565(37, 99, 235),
                      C_RED = rgb565(220, 38, 38), C_BLACK = rgb565(0, 0, 0);

static uint8_t g_snap[SNAP * SNAP * 2]; // photo taken at the moment of attendance (big-endian RGB565)
static bool g_snap_valid = false;

static std::string pretty(const std::string &s, size_t maxc)
{
    std::string r = ascii_fold(s);
    for (auto &ch : r) {
        if (ch == '_') {
            ch = ' ';
        }
    }
    if (r.size() > maxc) {
        r = r.substr(0, maxc - 2) + "..";
    }
    return r;
}

static void label_box(Canvas &cv, int y, const char *label, const std::string &value, uint16_t vcol)
{
    gfx_text(cv, RPX, y, label, C_GRAY, 1);
    gfx_fill_rect(cv, RPX, y + 16, RPW, 20, C_WHITE);
    gfx_rect(cv, RPX, y + 16, RPW, 20, C_BORDER, 1);
    gfx_text(cv, RPX + 4, y + 18, value, vcol, 1);
}

static void blit_camera(Canvas &cv, const uint8_t *frame, const std::vector<uint16_t> &xmap)
{
    const bool swap = !K_CAM_BE; // fb is big-endian
    for (int dy = 0; dy < CAMH; dy++) {
        const uint8_t *src = frame + (size_t)(dy * CAM_H / CAMH) * CAM_W * 2;
        uint8_t *dst = cv.buf + ((size_t)(CAMY + dy) * DW + CAMX) * 2;
        for (int dx = 0; dx < CAMW; dx++) {
            const uint8_t *p = src + xmap[dx];
            dst[2 * dx] = swap ? p[1] : p[0];
            dst[2 * dx + 1] = swap ? p[0] : p[1];
        }
    }
}

static void capture_snapshot(const uint8_t *frame, const LiveStatus &st)
{
    const int x1 = std::clamp(st.box[0], 0, CAM_W - 1), y1 = std::clamp(st.box[1], 0, CAM_H - 1);
    const int x2 = std::clamp(st.box[2], 0, CAM_W), y2 = std::clamp(st.box[3], 0, CAM_H);
    if (x2 - x1 < 8 || y2 - y1 < 8) {
        return;
    }
    const int side = std::max(x2 - x1, y2 - y1) * 12 / 10;
    const int cx = (x1 + x2) / 2, cy = (y1 + y2) / 2;
    const int sx0 = std::clamp(cx - side / 2, 0, CAM_W - 8), sx1 = std::clamp(cx + side / 2, sx0 + 8, CAM_W);
    const int sy0 = std::clamp(cy - side / 2, 0, CAM_H - 8), sy1 = std::clamp(cy + side / 2, sy0 + 8, CAM_H);
    const int w = sx1 - sx0, h = sy1 - sy0;
    const bool swap = !K_CAM_BE;
    for (int j = 0; j < SNAP; j++) {
        const int sy = sy0 + j * h / SNAP;
        for (int i = 0; i < SNAP; i++) {
            const uint8_t *p = frame + ((size_t)sy * CAM_W + (sx0 + i * w / SNAP)) * 2;
            uint8_t *d = g_snap + ((size_t)j * SNAP + i) * 2;
            d[0] = swap ? p[1] : p[0];
            d[1] = swap ? p[0] : p[1];
        }
    }
    g_snap_valid = true;
}

// ------------------------------------------------------------------ compose the screen
static void compose(Canvas &cv, const uint8_t *frame, const std::vector<uint16_t> &xmap)
{
    LiveStatus st;
    status_get(st);

    // photo of the person at the moment the Arduino confirmed attendance
    {
        std::lock_guard<std::mutex> lk(g_res_mu);
        if (g_att_until_us > 0 && st.face && st.matched) { // person still there: keep the name
            g_att_until_us = esp_timer_get_time() + (int64_t)ATT_HOLD_MS * 1000;
        }
        if (g_snap_until_us > 0) {
            if (esp_timer_get_time() > g_snap_until_us) {
                g_snap_until_us = 0; // gave up: nobody in front of the camera
            } else if (st.face) {
                capture_snapshot(frame, st);
                g_snap_until_us = 0;
            }
        }
    }

    gfx_fill_rect(cv, 0, 0, DW, DH, C_BG);

    // title
    gfx_fill_rect(cv, 0, 0, DW, 32, C_TEAL);
    const std::string title = "HE THONG DIEM DANH";
    gfx_text(cv, (DW - gfx_text_width(title, 2)) / 2, 0, title, C_NAVY, 2);

    // camera frame + face box (the picture itself is already blitted into the buffer)
    gfx_rect(cv, CAMX - 2, CAMY - 2, CAMW + 4, CAMH + 4, C_BORDER, 2);
    blit_camera(cv, frame, xmap);
    if (st.face && st.w > 0) {
        const uint16_t col = st.enroll_active ? C_BLUE : (st.matched ? C_GREEN : C_AMBER);
        auto sx = [](int v) { return CAMX + std::clamp(v, 0, CAM_W - 1) * CAMW / CAM_W; };
        auto sy = [](int v) { return CAMY + std::clamp(v, 0, CAM_H - 1) * CAMH / CAM_H; };
        const int x1 = sx(st.box[0]), y1 = sy(st.box[1]), x2 = sx(st.box[2]), y2 = sy(st.box[3]);
        gfx_rect(cv, x1, y1, std::max(x2 - x1, 2), std::max(y2 - y1, 2), col, 2);
        const std::string lab = st.matched ? std::to_string((int)(st.sim * 100 + 0.5f)) + "%" : "?";
        const int lw = gfx_text_width(lab, 1) + 4;
        const int lx = std::clamp(x1, CAMX, CAMX + CAMW - lw);
        const int ly = y2 + 18 <= CAMY + CAMH ? y2 + 1 : std::max(y1 - 18, CAMY);
        gfx_fill_rect(cv, lx, ly, lw, 18, col);
        gfx_text(cv, lx + 2, ly + 1, lab, C_WHITE, 1);
    }

    // photo of the last attendance + live recognition text
    gfx_fill_rect(cv, 4, 172, SNAP + 2, SNAP + 2, C_WHITE);
    gfx_rect(cv, 4, 172, SNAP + 2, SNAP + 2, C_BORDER, 1);
    if (g_snap_valid) {
        for (int j = 0; j < SNAP; j++) {
            memcpy(cv.buf + ((size_t)(173 + j) * DW + 5) * 2, g_snap + (size_t)j * SNAP * 2, SNAP * 2);
        }
    } else {
        gfx_text(cv, 4 + (SNAP + 2 - gfx_text_width("ANH", 1)) / 2, 172 + 25, "ANH", C_GRAY, 1);
    }
    gfx_text(cv, 76, 172, "NHAN DIEN", C_GRAY, 1);
    std::string l1, l2;
    uint16_t lc = C_GRAY;
    if (st.enroll_active) {
        l1 = "DANG KY " + std::to_string(st.enroll_done) + "/" + std::to_string(st.enroll_total);
        l2 = pretty(st.enroll_name, 13);
        lc = C_BLUE;
    } else if (st.face && st.matched) {
        l1 = pretty(st.name, 13);
        l2 = std::to_string((int)(st.sim * 100 + 0.5f)) + "%";
        lc = C_GREEN;
    } else if (st.face) {
        l1 = "NGUOI LA";
        l2 = st.name[0] ? std::to_string((int)(st.sim * 100 + 0.5f)) + "%" : "";
        lc = C_AMBER;
    } else {
        l1 = "San sang";
    }
    gfx_text(cv, 76, 192, l1, lc, 1);
    gfx_text(cv, 76, 208, l2, lc, 2);

    // right panel: clock
    const bool tv = clock_valid();
    gfx_fill_rect(cv, RPX, 36, RPW, 34, C_NAVY);
    gfx_text(cv, RPX + 2, 37, tv ? clock_fmt("%H:%M:%S") : "--:--:--", C_WHITE, 2);
    gfx_text(cv, RPX + 2, 72, tv ? clock_fmt("%d/%m/%Y") : "chua co gio (can WiFi)", C_NAVY, 1);

    std::string a_name, a_uid, a_time;
    bool show = false, ok = false;
    std::string b_title, b_detail;
    {
        std::lock_guard<std::mutex> lk(g_res_mu);
        if (g_att_until_us > 0 && esp_timer_get_time() > g_att_until_us) { // hold time over: clear the fields
            g_att_name.clear();
            g_att_uid.clear();
            g_att_time.clear();
            g_att_until_us = 0;
            g_snap_valid = false; // and the photo
        }
        a_name = g_att_name;
        a_uid = g_att_uid;
        a_time = g_att_time;
        if (esp_timer_get_time() < g_res_until_us) {
            show = true;
            ok = g_res_ok;
            b_title = g_res_title;
            b_detail = g_res_detail;
        }
    }
    label_box(cv, 92, "THE RFID", a_uid, C_NAVY);
    label_box(cv, 132, "HO TEN", pretty(a_name, 15), C_NAVY);
    label_box(cv, 172, "THOI GIAN", a_time, C_NAVY);

    if (app_cfg::TFT_SHOW_IP && wifi_ip_str()[0]) {
        gfx_text(cv, RPX, 216, std::string("IP ") + wifi_ip_str(), C_GRAY, 1);
    }

    // result banner (from the Arduino's final decision)
    if (show) {
        const int bw = 296, bh = 96, bx = (DW - bw) / 2, by = (DH - bh) / 2 - 10;
        const uint16_t c = ok ? C_GREEN : C_RED;
        gfx_fill_rect(cv, bx, by, bw, bh, c);
        gfx_rect(cv, bx, by, bw, bh, C_WHITE, 2);
        int ts = gfx_text_width(b_title, 3) <= bw - 12 ? 3 : 2;
        gfx_text(cv, bx + (bw - gfx_text_width(b_title, ts)) / 2, by + 10, b_title, C_WHITE, ts);
        const std::string d = pretty(b_detail, 36);
        int ds = gfx_text_width(d, 2) <= bw - 12 ? 2 : 1;
        gfx_text(cv, bx + std::max((bw - gfx_text_width(d, ds)) / 2, 4), by + 10 + 16 * ts + 8, d, C_WHITE, ds);
    }
}

static void clear_screen(uint8_t *band)
{
    memset(band, 0, (size_t)PW * BAND_ROWS * 2);
    for (int y = 0; y < PH; y += BAND_ROWS) {
        int rows = std::min(BAND_ROWS, PH - y);
        xSemaphoreTake(g_dma_done, portMAX_DELAY);
        esp_lcd_panel_draw_bitmap(g_panel, 0, y, PW, y + rows, band);
    }
}

static void present(const uint8_t *fb, uint8_t *band)
{
    for (int y = 0; y < DH; y += BAND_ROWS) {
        const int rows = std::min(BAND_ROWS, DH - y);
        xSemaphoreTake(g_dma_done, portMAX_DELAY); // previous band sent -> band buffer is free
        memcpy(band, fb + (size_t)y * DW * 2, (size_t)rows * DW * 2);
        esp_lcd_panel_draw_bitmap(g_panel, X0, Y0 + y, X0 + DW, Y0 + y + rows, band);
    }
}

static void tft_task(void *)
{
    uint8_t *frame = (uint8_t *)heap_caps_malloc(CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM);
    uint8_t *fb = (uint8_t *)heap_caps_malloc((size_t)DW * DH * 2, MALLOC_CAP_SPIRAM);
    uint8_t *band = (uint8_t *)heap_caps_malloc((size_t)DW * BAND_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!frame || !fb || !band) {
        ESP_LOGE(TAG, "out of memory for the display buffers");
        vTaskDelete(nullptr);
        return;
    }
    std::vector<uint16_t> xmap(CAMW);
    for (int dx = 0; dx < CAMW; dx++) {
        xmap[dx] = (uint16_t)((dx * CAM_W / CAMW) * 2);
    }
    if (PW != DW || PH != DH) {
        clear_screen(band);
    }
    Canvas cv{fb, DW, DH, true};
    const int64_t period_us = 1000000 / CONFIG_ATT_TFT_MAX_FPS;
    uint32_t seq = 0;
    for (;;) {
        const int64_t t0 = esp_timer_get_time();
        uint16_t w = 0, h = 0;
        if (!hub_get_frame(frame, CAM_FRAME_BYTES, w, h, seq, 500)) {
            continue;
        }
        compose(cv, frame, xmap);
        present(fb, band);
        const int64_t spent = esp_timer_get_time() - t0;
        if (spent < period_us) {
            vTaskDelay(pdMS_TO_TICKS((period_us - spent) / 1000));
        }
    }
}

void tft_start()
{
    if (!lcd_init()) {
        ESP_LOGE(TAG, "display disabled");
        return;
    }
    spawn_task_psram(tft_task, "tft", 6144, nullptr, 3, 0);
    ESP_LOGI(TAG, "TFT %dx%d started", PW, PH);
}

#else // TFT disabled in menuconfig

void tft_start() {}
void tft_show_result(bool, const std::string &, const std::string &, const std::string &) {}
void tft_show_recognized(const std::string &, int) {}

#endif
