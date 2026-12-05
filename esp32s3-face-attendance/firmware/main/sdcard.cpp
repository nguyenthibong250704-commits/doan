#include "sdcard.hpp"
#include "app_config.hpp"
#include "camera.hpp"
#include "dl_image_jpeg.hpp"
#include "driver/sdmmc_host.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "frame_hub.hpp"
#include "gfx.hpp"
#include "pins.hpp"
#include "sdmmc_cmd.h"
#include "freertos/queue.h"
#include "task_util.hpp"
#include "wall_clock.hpp"
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

static const char *TAG = "sd";
static bool g_ok = false;
static QueueHandle_t g_q = nullptr;

struct Rec {
    char name[40];
    char result[16];
    char detail[48];
    char uid[24];
    int sim;
    bool photo;
};

bool sd_ok()
{
    return g_ok;
}

static void csv_field(FILE *f, const char *s, bool last)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"') {
            fputc('"', f);
        }
        fputc(*s, f);
    }
    fputc('"', f);
    fputc(last ? '\n' : ',', f);
}

static std::string safe_name(const std::string &n)
{
    std::string r = ascii_fold(n);
    for (auto &c : r) {
        if (!isalnum((unsigned char)c) && c != '-') {
            c = '_';
        }
    }
    return r.empty() ? "unknown" : r.substr(0, 24);
}

static void save_photo(const std::string &path)
{
    const size_t cap = CAM_FRAME_BYTES;
    uint8_t *frame = (uint8_t *)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!frame) {
        return;
    }
    uint16_t w = 0, h = 0;
    uint32_t seq = 0;
    if (hub_get_frame(frame, cap, w, h, seq, 500)) {
        dl::image::img_t img{frame, w, h, camera_pix_type()};
        dl::image::jpeg_img_t j = dl::image::sw_encode_jpeg(img, 80);
        if (j.data) {
            FILE *f = fopen(path.c_str(), "wb");
            if (f) {
                fwrite(j.data, 1, j.data_len, f);
                fclose(f);
            } else {
                ESP_LOGW(TAG, "cannot write %s", path.c_str());
            }
            heap_caps_free(j.data);
        }
    }
    heap_caps_free(frame);
}

static void sd_task(void *)
{
    Rec r;
    for (;;) {
        if (xQueueReceive(g_q, &r, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        const bool tv = clock_valid();
        const std::string when = tv ? clock_fmt("%Y-%m-%d %H:%M:%S") : ("uptime " + std::to_string(esp_timer_get_time() / 1000000) + "s");
        const std::string stamp = tv ? clock_fmt("%Y%m%d_%H%M%S") : ("t" + std::to_string(esp_timer_get_time() / 1000000));

        std::string photo_name;
        if (r.photo) {
            photo_name = stamp + "_" + safe_name(r.name) + ".jpg";
            save_photo("/sdcard/photos/" + photo_name);
        }

        struct stat st;
        const bool exists = stat("/sdcard/attendance.csv", &st) == 0;
        FILE *f = fopen("/sdcard/attendance.csv", "a");
        if (!f) {
            ESP_LOGW(TAG, "cannot open attendance.csv (card removed?)");
            continue;
        }
        if (!exists) {
            fputs("\xEF\xBB\xBF" "time,name,result,similarity_pct,detail,rfid_uid,photo,device\n", f); // BOM: Excel reads UTF-8
        }
        csv_field(f, when.c_str(), false);
        csv_field(f, r.name, false);
        csv_field(f, r.result, false);
        fprintf(f, "%s,", r.sim >= 0 ? std::to_string(r.sim).c_str() : "");
        csv_field(f, r.detail, false);
        csv_field(f, r.uid, false);
        csv_field(f, photo_name.c_str(), false);
        csv_field(f, app_cfg::DEVICE_NAME, true);
        fclose(f); // closing = flushed to the card, safe if power is cut afterwards
        ESP_LOGI(TAG, "saved: %s %s %s", when.c_str(), r.result, r.name);
    }
}

void sd_log(const std::string &name, const std::string &result, int sim, const std::string &detail,
            const std::string &uid, bool photo)
{
    if (!g_ok || !g_q) {
        return;
    }
    Rec r = {};
    strlcpy(r.name, name.c_str(), sizeof(r.name));
    strlcpy(r.result, result.c_str(), sizeof(r.result));
    strlcpy(r.detail, detail.c_str(), sizeof(r.detail));
    strlcpy(r.uid, uid.c_str(), sizeof(r.uid));
    r.sim = sim;
    r.photo = photo;
    if (xQueueSend(g_q, &r, 0) != pdTRUE) {
        ESP_LOGW(TAG, "queue full, record dropped");
    }
}

void sd_start()
{
    esp_vfs_fat_sdmmc_mount_config_t mc = {};
    mc.format_if_mount_failed = false; // never erase the user's card
    mc.max_files = 4;
    mc.allocation_unit_size = 16 * 1024;

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT; // 20 MHz: safe with jumper wires and clone boards
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = (gpio_num_t)pins::SD_CLK;
    slot.cmd = (gpio_num_t)pins::SD_CMD;
    slot.d0 = (gpio_num_t)pins::SD_D0;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    sdmmc_card_t *card = nullptr;
    esp_err_t e = esp_vfs_fat_sdmmc_mount("/sdcard", &host, &slot, &mc, &card);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "no usable SD card (%s). Card must be FAT32. Continuing without it.", esp_err_to_name(e));
        return;
    }
    uint64_t total = 0, freeb = 0;
    esp_vfs_fat_info("/sdcard", &total, &freeb);
    ESP_LOGI(TAG, "SD card '%s' mounted: %llu MB total, %llu MB free", card->cid.name,
             (unsigned long long)(total >> 20), (unsigned long long)(freeb >> 20));
    mkdir("/sdcard/photos", 0777);
    g_ok = true;
    g_q = xQueueCreate(16, sizeof(Rec));
    spawn_task_psram(sd_task, "sd", 8192, nullptr, 2, tskNO_AFFINITY);
}
