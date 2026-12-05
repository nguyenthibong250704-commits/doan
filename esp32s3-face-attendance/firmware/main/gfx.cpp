#include "gfx.hpp"
#include <algorithm>
#include <cstddef>
#include <vector>

#include "font8x16.inc"

static inline void put_px(Canvas &c, int x, int y, uint16_t col)
{
    if (x < 0 || y < 0 || x >= c.w || y >= c.h) {
        return;
    }
    uint8_t *p = c.buf + ((size_t)y * c.w + x) * 2;
    if (c.big_endian) {
        p[0] = col >> 8;
        p[1] = col & 0xFF;
    } else {
        p[0] = col & 0xFF;
        p[1] = col >> 8;
    }
}

void gfx_fill_rect(Canvas &c, int x, int y, int w, int h, uint16_t color)
{
    for (int j = std::max(y, 0); j < std::min(y + h, c.h); j++) {
        for (int i = std::max(x, 0); i < std::min(x + w, c.w); i++) {
            put_px(c, i, j, color);
        }
    }
}

void gfx_rect(Canvas &c, int x, int y, int w, int h, uint16_t color, int t)
{
    gfx_fill_rect(c, x, y, w, t, color);             // top
    gfx_fill_rect(c, x, y + h - t, w, t, color);     // bottom
    gfx_fill_rect(c, x, y, t, h, color);             // left
    gfx_fill_rect(c, x + w - t, y, t, h, color);     // right
}

int gfx_text_width(const std::string &s, int scale)
{
    return (int)s.size() * 8 * scale;
}

void gfx_text(Canvas &c, int x, int y, const std::string &s, uint16_t color, int scale)
{
    for (unsigned char ch : s) {
        if (ch < 32 || ch > 126) {
            ch = '?';
        }
        const uint8_t *g = FONT8X16[ch - 32];
        for (int row = 0; row < 16; row++) {
            for (int col = 0; col < 8; col++) {
                if (g[row] & (0x80 >> col)) {
                    for (int dy = 0; dy < scale; dy++) {
                        for (int dx = 0; dx < scale; dx++) {
                            put_px(c, x + col * scale + dx, y + row * scale + dy, color);
                        }
                    }
                }
            }
        }
        x += 8 * scale;
    }
}

// ------------------------------------------------------------- ascii folding
namespace {
std::vector<uint32_t> decode_utf8(const std::string &s)
{
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        uint32_t cp;
        int n;
        if (c < 0x80) {
            cp = c;
            n = 1;
        } else if ((c >> 5) == 0x6) {
            cp = c & 0x1F;
            n = 2;
        } else if ((c >> 4) == 0xE) {
            cp = c & 0x0F;
            n = 3;
        } else if ((c >> 3) == 0x1E) {
            cp = c & 0x07;
            n = 4;
        } else {
            out.push_back(0xFFFD);
            i++;
            continue;
        }
        if (i + n > s.size()) {
            out.push_back(0xFFFD);
            break;
        }
        for (int k = 1; k < n; k++) {
            cp = (cp << 6) | ((unsigned char)s[i + k] & 0x3F);
        }
        out.push_back(cp);
        i += n;
    }
    return out;
}

// First character of each group is the plain letter, the rest are its Vietnamese forms.
const char *const GROUPS[] = {
    "aàáảãạăằắẳẵặâầấẩẫậ", "AÀÁẢÃẠĂẰẮẲẴẶÂẦẤẨẪẬ", "eèéẻẽẹêềếểễệ", "EÈÉẺẼẸÊỀẾỂỄỆ",
    "iìíỉĩị",             "IÌÍỈĨỊ",             "oòóỏõọôồốổỗộơờớởỡợ", "OÒÓỎÕỌÔỒỐỔỖỘƠỜỚỞỠỢ",
    "uùúủũụưừứửữự",       "UÙÚỦŨỤƯỪỨỬỮỰ",       "yỳýỷỹỵ",       "YỲÝỶỸỴ",
    "dđ",                 "DĐ",
};
} // namespace

std::string ascii_fold(const std::string &utf8)
{
    static std::vector<std::pair<uint32_t, char>> map;
    if (map.empty()) {
        for (const char *g : GROUPS) {
            auto cps = decode_utf8(g);
            for (size_t i = 1; i < cps.size(); i++) {
                map.push_back({cps[i], (char)cps[0]});
            }
        }
    }
    std::string out;
    for (uint32_t cp : decode_utf8(utf8)) {
        if (cp >= 0x300 && cp <= 0x36F) {
            continue; // combining accent (decomposed form, e.g. from macOS file names)
        }
        if (cp < 0x80) {
            out += (cp >= 32 && cp < 127) ? (char)cp : '?';
            continue;
        }
        char r = '?';
        for (auto &m : map) {
            if (m.first == cp) {
                r = m.second;
                break;
            }
        }
        out += r;
    }
    return out;
}
