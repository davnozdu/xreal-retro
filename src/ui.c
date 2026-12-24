#include "ui.h"

#include <string.h>

#include "../third_party/font8x16.h"

uint16_t ui[UI_W * UI_H];

static unsigned next_cp(const char **s) {
    const unsigned char *c = (const unsigned char *)*s;
    unsigned cp = *c++;
    int extra = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : cp >= 0xc0 ? 1 : 0;
    if (extra) cp &= 0x3fu >> extra;
    while (extra-- > 0 && (*c & 0xc0) == 0x80) cp = cp << 6 | (*c++ & 0x3f);
    *s = (const char *)c;
    return cp;
}

static const unsigned char *glyph(unsigned cp) {
    int lo = 0, hi = FONT8X16_COUNT - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (font8x16_cp[mid] == cp) return font8x16[mid];
        if (font8x16_cp[mid] < cp) lo = mid + 1; else hi = mid - 1;
    }
    return cp == '?' ? font8x16[0] : glyph('?');
}

void ui_box(int x, int y, int w, int h, uint16_t color) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > UI_W) w = UI_W - x;
    if (y + h > UI_H) h = UI_H - y;
    for (int r = y; r < y + h; r++) for (int k = x; k < x + w; k++) ui[r * UI_W + k] = color;
}

void ui_clear(uint16_t color) { ui_box(0, 0, UI_W, UI_H, color); }

int ui_len(const char *s) {
    int n = 0;
    while (*s) { next_cp(&s); n++; }
    return n;
}

int ui_text(int x, int y, const char *s, uint16_t color, int max) {
    for (int n = 0; *s && n < max; n++, x += 8) {
        const unsigned char *g = glyph(next_cp(&s));
        for (int r = 0; r < 16; r++) for (int k = 0; k < 8; k++)
            if (g[r] & 0x80u >> k && x + k >= 0 && x + k < UI_W && y + r >= 0 && y + r < UI_H) ui[(y + r) * UI_W + x + k] = color;
    }
    return x;
}

void ui_label(void *pixels, int w, int h, size_t pitch, enum pix_fmt fmt, const char *s) {
    int y = h - 20;
    for (int x = 4; *s && x + 8 <= w && y >= 0; x += 8) {
        const unsigned char *g = glyph(next_cp(&s));
        for (int r = 0; r < 16; r++) {
            uint8_t *line = (uint8_t *)pixels + (size_t)(y + r) * pitch;
            for (int k = 0; k < 8; k++) {
                int on = g[r] & 0x80u >> k;
                if (fmt == PIX_XRGB8888) ((uint32_t *)(void *)line)[x + k] = on ? 0xffffff : 0;
                else ((uint16_t *)(void *)line)[x + k] = on ? 0xffff : 0;
            }
        }
    }
}
