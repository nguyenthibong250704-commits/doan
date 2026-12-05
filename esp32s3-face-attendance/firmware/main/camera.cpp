#include "camera.hpp"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "camera";

esp_err_t camera_init()
{
    camera_config_t cfg = {};
    cfg.pin_pwdn = CONFIG_ATT_CAM_PIN_PWDN;
    cfg.pin_reset = CONFIG_ATT_CAM_PIN_RESET;
    cfg.pin_xclk = CONFIG_ATT_CAM_PIN_XCLK;
    cfg.pin_sccb_sda = CONFIG_ATT_CAM_PIN_SIOD;
    cfg.pin_sccb_scl = CONFIG_ATT_CAM_PIN_SIOC;
    cfg.pin_d0 = CONFIG_ATT_CAM_PIN_D0;
    cfg.pin_d1 = CONFIG_ATT_CAM_PIN_D1;
    cfg.pin_d2 = CONFIG_ATT_CAM_PIN_D2;
    cfg.pin_d3 = CONFIG_ATT_CAM_PIN_D3;
    cfg.pin_d4 = CONFIG_ATT_CAM_PIN_D4;
    cfg.pin_d5 = CONFIG_ATT_CAM_PIN_D5;
    cfg.pin_d6 = CONFIG_ATT_CAM_PIN_D6;
    cfg.pin_d7 = CONFIG_ATT_CAM_PIN_D7;
    cfg.pin_vsync = CONFIG_ATT_CAM_PIN_VSYNC;
    cfg.pin_href = CONFIG_ATT_CAM_PIN_HREF;
    cfg.pin_pclk = CONFIG_ATT_CAM_PIN_PCLK;
    cfg.xclk_freq_hz = 20000000;
    cfg.ledc_timer = LEDC_TIMER_0;
    cfg.ledc_channel = LEDC_CHANNEL_0;
    cfg.pixel_format = PIXFORMAT_RGB565;
    cfg.frame_size = FRAMESIZE_QVGA; // 320x240 is plenty for the 120x160 detector input
    cfg.jpeg_quality = 12;           // unused for RGB565
    cfg.fb_count = 2;
    cfg.fb_location = CAMERA_FB_IN_PSRAM;
    cfg.grab_mode = CAMERA_GRAB_LATEST;

    esp_err_t err = esp_camera_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_camera_init failed: 0x%x (check camera pins in menuconfig)", err);
        return err;
    }
    sensor_t *s = esp_camera_sensor_get();
    if (s) {
        ESP_LOGI(TAG, "camera sensor PID=0x%x", s->id.PID);
    }
    return ESP_OK;
}

camera_fb_t *camera_grab()
{
    return esp_camera_fb_get();
}

void camera_release(camera_fb_t *fb)
{
    if (fb) {
        esp_camera_fb_return(fb);
    }
}

dl::image::pix_type_t camera_pix_type()
{
#if CONFIG_ATT_CAM_RGB565_BIG_ENDIAN
    return dl::image::DL_IMAGE_PIX_TYPE_RGB565BE;
#else
    return dl::image::DL_IMAGE_PIX_TYPE_RGB565LE;
#endif
}

dl::image::img_t camera_fb_to_img(const camera_fb_t *fb)
{
    return dl::image::img_t{fb->buf, (uint16_t)fb->width, (uint16_t)fb->height, camera_pix_type()};
}
