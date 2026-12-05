#include "frame_hub.hpp"
#include "camera.hpp"
#include "dl_image_jpeg.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "task_util.hpp"
#include <atomic>
#include <cstring>
#include <mutex>

static const char *TAG = "hub";

static std::mutex g_mu;
static uint8_t *g_raw = nullptr;
static uint16_t g_w = 0, g_h = 0;
static uint32_t g_seq = 0;
static std::vector<uint8_t> g_jpg;
static uint32_t g_jpg_seq = 0;
static std::atomic<int> g_viewers{0};

static void capture_task(void *)
{
    int64_t last_enc_us = 0;
    const int64_t enc_interval_us = 1000000 / (CONFIG_ATT_STREAM_FPS > 0 ? CONFIG_ATT_STREAM_FPS : 1);
    for (;;) {
        camera_fb_t *fb = camera_grab();
        if (!fb) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(g_mu);
            memcpy(g_raw, fb->buf, fb->len < CAM_FRAME_BYTES ? fb->len : CAM_FRAME_BYTES);
            g_w = fb->width;
            g_h = fb->height;
            g_seq++;
        }
        const int64_t now = esp_timer_get_time();
        if (g_viewers.load() > 0 && now - last_enc_us >= enc_interval_us) {
            dl::image::img_t img{fb->buf, (uint16_t)fb->width, (uint16_t)fb->height, camera_pix_type()};
            dl::image::jpeg_img_t j = dl::image::sw_encode_jpeg(img, CONFIG_ATT_STREAM_JPEG_QUALITY);
            if (j.data) {
                std::lock_guard<std::mutex> lk(g_mu);
                g_jpg.assign((const uint8_t *)j.data, (const uint8_t *)j.data + j.data_len);
                g_jpg_seq++;
                heap_caps_free(j.data);
            }
            last_enc_us = now;
        }
        camera_release(fb);
    }
}

void hub_init()
{
    g_raw = (uint8_t *)heap_caps_malloc(CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM);
    if (!g_raw) {
        ESP_LOGE(TAG, "no PSRAM for frame buffer");
        return;
    }
    spawn_task_psram(capture_task, "capture", 12288, nullptr, 4, 0);
}

bool hub_get_frame(uint8_t *dst, size_t cap, uint16_t &w, uint16_t &h, uint32_t &seq, uint32_t timeout_ms)
{
    const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    for (;;) {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (g_seq != seq && g_w > 0) {
                size_t n = (size_t)g_w * g_h * 2;
                if (n > cap) {
                    n = cap;
                }
                memcpy(dst, g_raw, n);
                w = g_w;
                h = g_h;
                seq = g_seq;
                return true;
            }
        }
        if (esp_timer_get_time() > deadline) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

bool hub_get_jpeg(std::vector<uint8_t> &out, uint32_t &seq, uint32_t timeout_ms)
{
    const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    for (;;) {
        {
            std::lock_guard<std::mutex> lk(g_mu);
            if (g_jpg_seq != seq && !g_jpg.empty()) {
                out = g_jpg;
                seq = g_jpg_seq;
                return true;
            }
        }
        if (esp_timer_get_time() > deadline) {
            return false;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void hub_viewer_add(int delta)
{
    g_viewers += delta;
}
