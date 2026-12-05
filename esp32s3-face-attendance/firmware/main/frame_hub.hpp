#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

// One task owns the camera and keeps grabbing frames continuously.
//  - the recognition task copies the newest raw frame with hub_get_frame()
//  - web viewers get JPEG-encoded frames (only encoded while someone watches)
void hub_init();

// Waits (up to timeout_ms) for a frame newer than `seq`, copies it into dst.
bool hub_get_frame(uint8_t *dst, size_t cap, uint16_t &w, uint16_t &h, uint32_t &seq, uint32_t timeout_ms);

// Waits for a JPEG newer than `seq` (stream viewers).
bool hub_get_jpeg(std::vector<uint8_t> &out, uint32_t &seq, uint32_t timeout_ms);

void hub_viewer_add(int delta);
