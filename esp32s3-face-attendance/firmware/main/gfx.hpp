#pragma once
// Tiny RGB565 drawing helpers (no ESP-IDF dependency, so they can be tested on a PC).
#include <cstdint>
#include <string>

struct Canvas {
    uint8_t *buf;     // w*h pixels, 2 bytes each
    int w, h;
    bool big_endian;  // byte order of the pixels in buf (high byte first when true)
};

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

void gfx_fill_rect(Canvas &c, int x, int y, int w, int h, uint16_t color);
void gfx_rect(Canvas &c, int x, int y, int w, int h, uint16_t color, int thickness);
// Text is 8x16 pixels per character times `scale`; ASCII 32..126 only.
// Background stays untouched (draw a filled rect first if you need one).
void gfx_text(Canvas &c, int x, int y, const std::string &ascii, uint16_t color, int scale);
int gfx_text_width(const std::string &ascii, int scale);

// Vietnamese names -> plain ASCII for the display font:
// "Nguyễn Văn Đạt" -> "Nguyen Van Dat". Other non-ASCII characters become '?'.
std::string ascii_fold(const std::string &utf8);
