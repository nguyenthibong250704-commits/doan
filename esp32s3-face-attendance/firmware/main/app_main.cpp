// Face attendance on ESP32-S3:
//   camera (runs continuously) -> detector (5 landmarks) -> MobileFaceNet embedding
//   -> cosine match -> N-frame vote -> local MFRC522 dual authentication.
// Web page manages face samples and RFID card bindings.
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>

#include "esp_console.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

#include "app.hpp"
#include "app_config.hpp"
#include "camera.hpp"
#include "face_engine.hpp"
#include "face_store.hpp"
#include "frame_hub.hpp"
#include "rfid.hpp"
#include "sdcard.hpp"
#include "sheets.hpp"
#include "wall_clock.hpp"
#include "status.hpp"
#include "tft.hpp"
#include "web_view.hpp"
#include "wifi.hpp"

static const char *TAG = "app";

struct EnrollReq {
    char name[FaceStore::NAME_LEN];
    int samples;
};

FaceEngine *g_engine = nullptr;
FaceStore g_store;
std::atomic<float> g_thr{app_cfg::SIM_THRESHOLD}; // value set in app_config.hpp
static QueueHandle_t g_enroll_q = nullptr;

// Last face similarity (percent) per person, to put next to the Arduino's final decision.
static std::mutex g_sim_mu;
static std::map<std::string, int> g_last_sim;

static esp_err_t mount_storage()
{
    static wl_handle_t wl = WL_INVALID_HANDLE;
    esp_vfs_fat_mount_config_t cfg = {};
    cfg.max_files = 4;
    cfg.format_if_mount_failed = true;
    cfg.allocation_unit_size = CONFIG_WL_SECTOR_SIZE;
    return esp_vfs_fat_spiflash_mount_rw_wl("/storage", "storage", &cfg, &wl);
}

bool app_request_enroll(const char *name, int samples)
{
    EnrollReq r = {};
    strncpy(r.name, name, sizeof(r.name) - 1);
    r.samples = samples;
    return g_enroll_q && xQueueSend(g_enroll_q, &r, 0) == pdTRUE;
}

// ---------------------------------------------------------------- enrollment
static void do_enroll(const EnrollReq &r, uint8_t *buf, uint32_t &seq, LiveStatus &st)
{
    ESP_LOGI(TAG, "Enrolling '%s': face the camera and turn your head slightly (%d samples)", r.name, r.samples);
    st.enroll_active = true;
    strncpy(st.enroll_name, r.name, sizeof(st.enroll_name) - 1);
    st.enroll_total = r.samples;
    st.enroll_done = 0;
    status_update(st);

    int got = 0;
    const int64_t t0 = esp_timer_get_time();
    while (got < r.samples) {
        if (esp_timer_get_time() - t0 > 40LL * 1000000) {
            ESP_LOGW(TAG, "Enroll timeout, got %d/%d samples", got, r.samples);
            break;
        }
        uint16_t w = 0, h = 0;
        if (!hub_get_frame(buf, CAM_FRAME_BYTES, w, h, seq, 1000)) {
            continue;
        }
        dl::image::img_t img{buf, w, h, camera_pix_type()};
        FaceObservation obs;
        if (!g_engine->observe(img, obs) || obs.det_score < 0.6f) {
            st.face = false;
            status_update(st);
            continue;
        }
        if (!g_store.add(r.name, obs.feat.data())) {
            break;
        }
        got++;
        st.w = w;
        st.h = h;
        st.face = true;
        for (int i = 0; i < 4; i++) {
            st.box[i] = obs.box[i];
        }
        st.matched = false;
        st.enroll_done = got;
        status_update(st);
        ESP_LOGI(TAG, "  sample %d/%d saved (detector score %.2f)", got, r.samples, obs.det_score);
        vTaskDelay(pdMS_TO_TICKS(600)); // give the person time to change angle
    }
    st.enroll_active = false;
    st.face = false;
    status_update(st);
    ESP_LOGI(TAG, "Enroll done: %d sample(s) saved for '%s', database total: %d", got, r.name, g_store.count());
}

// ------------------------------------------------------------ recognition loop
static void face_task(void *)
{
    uint8_t *buf = (uint8_t *)heap_caps_malloc(CAM_FRAME_BYTES, MALLOC_CAP_SPIRAM);
    if (!buf) {
        ESP_LOGE(TAG, "no PSRAM for the recognition frame buffer");
        vTaskDelete(nullptr);
        return;
    }
    uint32_t seq = 0;
    std::string candidate;
    int streak = 0;
    std::map<std::string, int64_t> last_sent_us;
    int64_t last_unknown_log_us = 0;
    int64_t last_loop_us = esp_timer_get_time();
    float fps = 0;
    LiveStatus st;

    for (;;) {
        EnrollReq req;
        if (xQueueReceive(g_enroll_q, &req, 0) == pdTRUE) {
            do_enroll(req, buf, seq, st);
            candidate.clear();
            streak = 0;
            continue;
        }

        uint16_t w = 0, h = 0;
        if (!hub_get_frame(buf, CAM_FRAME_BYTES, w, h, seq, 1000)) {
            continue;
        }
        dl::image::img_t img{buf, w, h, camera_pix_type()};
        FaceObservation obs;
        bool have_face = g_engine->observe(img, obs);

        const int64_t now = esp_timer_get_time();
        const float inst = 1e6f / (float)(now - last_loop_us + 1);
        fps = fps == 0 ? inst : 0.8f * fps + 0.2f * inst;
        last_loop_us = now;

        st.w = w;
        st.h = h;
        st.face = have_face;
        st.thr = g_thr.load();
        st.ai_fps = fps;
        st.matched = false;
        st.name[0] = 0;
        st.sim = 0;
        st.enroll_active = false;

        if (!have_face) {
            status_update(st);
            candidate.clear();
            streak = 0;
            continue;
        }
        st.det = obs.det_score;
        for (int i = 0; i < 4; i++) {
            st.box[i] = obs.box[i];
        }

        std::string name;
        float sim = 0.f;
        bool any = g_store.best_match(obs.feat.data(), name, sim);
        if (any) {
            strncpy(st.name, name.c_str(), sizeof(st.name) - 1);
            st.sim = sim;
        }

        if (!any || sim < st.thr) {
            status_update(st);
            candidate.clear();
            streak = 0;
            if (now - last_unknown_log_us > 1500000) {
                ESP_LOGI(TAG, "Unknown face (best '%s' %.2f < %.2f)", any ? name.c_str() : "-", sim, st.thr);
                last_unknown_log_us = now;
            }
            continue;
        }

        st.matched = true;
        status_update(st);

        if (name == candidate) {
            streak++;
        } else {
            candidate = name;
            streak = 1;
        }
        if (streak < app_cfg::CONFIRM_FRAMES) {
            continue;
        }
        auto it = last_sent_us.find(name);
        if (it == last_sent_us.end() || now - it->second > (int64_t)app_cfg::COOLDOWN_MS * 1000) {
            ESP_LOGI(TAG, "RECOGNIZED: %s (similarity %.2f)", name.c_str(), sim);
            const int sim_pct = (int)(sim * 100.f + 0.5f);
            {
                std::lock_guard<std::mutex> lk(g_sim_mu);
                g_last_sim[name] = sim_pct;
            }
            tft_show_recognized(name, sim_pct);
            rfid_face_seen(name, sim_pct);
            status_event(name, sim);
            if (app_cfg::SHEETS_LOG_FACE_ONLY) {
                sheets_log(name, "NHAN_DIEN_MAT", sim_pct, "");
            }
            last_sent_us[name] = now;
        }
    }
}

// ------------------------------------------------------------------- console
static int cmd_enroll(int argc, char **argv)
{
    std::string name = argc >= 2 ? FaceStore::sanitize(argv[1]) : "";
    if (name.empty()) {
        printf("usage: enroll <name> [samples]\n");
        return 1;
    }
    int samples = argc >= 3 ? atoi(argv[2]) : app_cfg::ENROLL_SAMPLES;
    if (samples < 1 || samples > 20) {
        printf("samples must be 1..20\n");
        return 1;
    }
    if (!app_request_enroll(name.c_str(), samples)) {
        printf("busy, try again\n");
        return 1;
    }
    printf("OK, stand in front of the camera...\n");
    return 0;
}

static int cmd_list(int, char **)
{
    auto p = g_store.people();
    for (auto &e : p) {
        printf("%-32s %d samples\n", e.first.c_str(), e.second);
    }
    printf("%d people, %d samples (max %d)\n", (int)p.size(), g_store.count(), CONFIG_ATT_MAX_FEATS);
    return 0;
}

static int cmd_delete(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: delete <name>\n");
        return 1;
    }
    printf("removed %d samples\n", g_store.remove_person(FaceStore::sanitize(argv[1])));
    return 0;
}

static int cmd_clear(int, char **)
{
    g_store.clear();
    printf("database cleared\n");
    return 0;
}

static int cmd_thr(int argc, char **argv)
{
    if (argc < 2) {
        printf("threshold = %.2f\n", g_thr.load());
        return 0;
    }
    int pct = atoi(argv[1]);
    if (pct < 1 || pct > 99) {
        printf("give a percent 1..99\n");
        return 1;
    }
    g_thr = pct / 100.0f;
    printf("threshold = %.2f (temporary; to keep it edit SIM_THRESHOLD in app_config.hpp)\n", g_thr.load());
    return 0;
}

static int cmd_ip(int, char **)
{
    if (wifi_ip_str()[0]) {
        printf("Web page: http://%s/\n", wifi_ip_str());
    } else {
        printf("No IP yet (WiFi not connected). Check WIFI_SSID / WIFI_PASSWORD in app_config.hpp\n");
    }
    return 0;
}

static int cmd_sheet(int, char **)
{
    if (!app_cfg::SHEETS_ENABLE) {
        printf("Google Sheets is off: set SHEETS_ENABLE = true in app_config.hpp\n");
        return 1;
    }
    sheets_log("Test_ESP32", "TEST", -1, "dong thu tu lenh sheet");
    printf("Test row queued. Watch the log for 'sent:' and check the sheet tab.\n");
    return 0;
}

static void register_cmd(const char *name, const char *help, esp_console_cmd_func_t fn)
{
    esp_console_cmd_t c = {};
    c.command = name;
    c.help = help;
    c.func = fn;
    ESP_ERROR_CHECK(esp_console_cmd_register(&c));
}

static void start_console()
{
    esp_console_repl_t *repl = nullptr;
    esp_console_repl_config_t repl_cfg = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_cfg.prompt = "face> ";
#if defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)
    esp_console_dev_usb_serial_jtag_config_t hw = ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    if (esp_console_new_repl_usb_serial_jtag(&hw, &repl_cfg, &repl) != ESP_OK) {
        ESP_LOGE(TAG, "console failed to start (out of internal RAM?)");
        return;
    }
#else
    esp_console_dev_uart_config_t hw = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    if (esp_console_new_repl_uart(&hw, &repl_cfg, &repl) != ESP_OK) {
        ESP_LOGE(TAG, "console failed to start (out of internal RAM?)");
        return;
    }
#endif
    register_cmd("enroll", "Add a person: enroll <name> [samples]", cmd_enroll);
    register_cmd("list", "List enrolled people", cmd_list);
    register_cmd("delete", "Delete a person: delete <name>", cmd_delete);
    register_cmd("clear", "Delete everybody", cmd_clear);
    register_cmd("thr", "Show/set similarity threshold in percent: thr [pct]", cmd_thr);
    register_cmd("ip", "Show the web page address", cmd_ip);
    register_cmd("sheet", "Send one test row to Google Sheets", cmd_sheet);
    ESP_ERROR_CHECK(esp_console_register_help_command());
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}

// Final local decision after matching face and RFID UID.
static void on_rfid_result(bool ok, const std::string &name, const std::string &uid, const std::string &reason)
{
    if (ok) {
        int sim = -1;
        {
            std::lock_guard<std::mutex> lk(g_sim_mu);
            auto it = g_last_sim.find(name);
            if (it != g_last_sim.end()) sim = it->second;
        }
        ESP_LOGI(TAG, "ATTENDANCE OK: %s UID=%s", name.c_str(), uid.c_str());
        tft_show_result(true, "DIEM DANH", name, uid);
        sheets_log(name, "DIEM_DANH", sim, "FACE+RFID");
        sd_log(name, "DIEM_DANH", sim, "FACE+RFID", uid, true);
    } else {
        ESP_LOGW(TAG, "ATTENDANCE DENIED: %s", reason.c_str());
        tft_show_result(false, "TU CHOI", reason, "");
        sheets_log("-", "TU_CHOI", -1, reason);
        sd_log("-", "TU_CHOI", -1, reason, uid, false);
    }
}

extern "C" void app_main(void)
{
    ESP_ERROR_CHECK(mount_storage());
    ESP_ERROR_CHECK(camera_init());

    g_engine = new FaceEngine();
    if (!g_store.init("/storage/faces.bin", g_engine->feat_len(), CONFIG_ATT_MAX_FEATS)) {
        ESP_LOGE(TAG, "face database init failed");
        return;
    }
    start_console(); // first, while internal RAM is still free
    sd_start();      // microSD (optional): CSV log + photos
    g_enroll_q = xQueueCreate(2, sizeof(EnrollReq));

    hub_init(); // camera now runs continuously
    tft_start(); // initializes SPI2_HOST; MFRC522 joins this bus below
    if (!rfid_init()) {
        ESP_LOGE(TAG, "RFID init failed. Check SD card and MFRC522 wiring; DUAL_AUTH remains locked.");
    }
    rfid_set_result_cb(on_rfid_result);
    xTaskCreatePinnedToCore(face_task, "face", 16384, nullptr, 5, nullptr, 1);

    if (app_cfg::WEB_ENABLE || app_cfg::SHEETS_ENABLE) {
        wifi_start();
        if (app_cfg::WIFI_SSID[0]) {
            clock_start();
        }
    }
    if (app_cfg::WEB_ENABLE) {
        web_start();
    }
    sheets_start();
    ESP_LOGI(TAG, "free internal RAM: %u bytes, free PSRAM: %u bytes",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "ready. Type 'help' in the console; 'enroll <name>' adds a person.");
}
