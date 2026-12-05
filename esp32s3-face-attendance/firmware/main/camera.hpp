#pragma once
#include "dl_image_define.hpp"
#include "esp_camera.h"
#include "esp_err.h"

// Camera runs at QVGA RGB565.
constexpr int CAM_W = 320;
constexpr int CAM_H = 240;
constexpr size_t CAM_FRAME_BYTES = (size_t)CAM_W * CAM_H * 2;

esp_err_t camera_init();
camera_fb_t *camera_grab();
void camera_release(camera_fb_t *fb);
// Pixel layout of camera frames as ESP-DL must be told about it.
dl::image::pix_type_t camera_pix_type();
// Wraps a camera frame as an ESP-DL image (no copy; valid until camera_release).
dl::image::img_t camera_fb_to_img(const camera_fb_t *fb);
