#include "../src/scale.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static struct scaler s;
static uint8_t *buf[3];
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

int main(void) {
    static uint16_t px[SRC_MAX_H * SRC_MAX_W];
    for (int i = 0; i < 3; i++) { buf[i] = malloc(PANEL_BYTES); memset(buf[i], 77, PANEL_BYTES); }

    /* whole multiple: every source pixel is a flat square, black outside */
    for (int i = 0; i < 256 * 240; i++) px[i] = (i ^ (i >> 8)) & 1 ? 0xffff : 0;
    scaler_setup(&s, 256, 240, 1024, 960, 0);
    scaler_render(&s, px, 512, PIX_RGB565, buf[0]);
    assert(s.dx == 448 && s.dy == 60 && s.rows_written == 960);
    for (int y = 0; y < PANEL_H; y++) for (int x = 0; x < PANEL_W; x++) {
        int in = x >= 448 && x < 448 + 1024 && y >= 60 && y < 1020;
        int want = in && px[(y - 60) / 4 * 256 + (x - 448) / 4] ? 255 : 0;
        assert(buf[0][y * PANEL_W + x] == want);
    }
    /* grey has no colour */
    for (int i = PANEL_W * PANEL_H; i < PANEL_BYTES; i++) assert(buf[0][i] == 128);

    /* unchanged: nothing written; one line changed: only its rows, in each buffer separately */
    scaler_render(&s, px, 512, PIX_RGB565, buf[0]);
    assert(s.rows_written == 0);
    px[100 * 256] ^= 0xffff;
    scaler_render(&s, px, 512, PIX_RGB565, buf[0]);
    assert(s.rows_written == 4);
    scaler_render(&s, px, 512, PIX_RGB565, buf[1]);
    assert(s.rows_written == 960 && !memcmp(buf[0], buf[1], PANEL_BYTES));

    /* another size: a partial redraw must equal a full one, borders cleaned */
    int dw, dh;
    struct view v = {0};
    view_size(&v, 320, 224, 4.0f / 3, &dw, &dh);
    assert(dw == 1440 && dh == 1080);
    for (int i = 0; i < 320 * 224; i++) px[i] = (uint16_t)rand();
    scaler_setup(&s, 320, 224, dw, dh, 0);
    scaler_render(&s, px, 640, PIX_RGB565, buf[0]);
    for (int i = 0; i < 40; i++) px[rand() % (320 * 224)] = (uint16_t)rand();
    scaler_render(&s, px, 640, PIX_RGB565, buf[0]);
    assert(s.rows_written > 0 && s.rows_written < 1080);
    scaler_render(&s, px, 640, PIX_RGB565, buf[2]);
    assert(!memcmp(buf[0], buf[2], PANEL_BYTES));

    /* the three formats agree on pure colours (red: Y 77, V high) */
    uint32_t red32[16]; uint16_t red15[16], red16[16];
    for (int i = 0; i < 16; i++) { red32[i] = 0xff0000; red15[i] = 0x7c00; red16[i] = 0xf800; }
    const void *in[] = {red32, red15, red16}; enum pix_fmt f[] = {PIX_XRGB8888, PIX_0RGB1555, PIX_RGB565};
    for (int i = 0; i < 3; i++) {
        scaler_setup(&s, 16, 1, 1920, 1080 - 2 * i, 0);
        scaler_render(&s, in[i], 64, f[i], buf[0]);
        size_t c = 500 * PANEL_W + 960;
        assert(buf[0][c] == 77 && buf[0][PANEL_W * PANEL_H * 5 / 4 + 250 * 960 + 480] == 255);
        assert(buf[0][PANEL_W * PANEL_H + 250 * 960 + 480] == 85);
    }
    /* every plausible size, for the address sanitizer */
    for (int w = 1; w <= 1024; w += 37) for (int h = 1; h <= 600; h += 73) for (int m = 0; m < 40; m++) {
        v = (struct view){m / 4, m % SHAPES, m & 1};
        view_size(&v, w, h, 4.0f / 3, &dw, &dh);
        assert(dw > 0 && dw <= PANEL_W && dh > 0 && dh <= PANEL_H);
        scaler_setup(&s, w, h, dw, dh, v.soft);
        scaler_render(&s, px, (size_t)w * 2, PIX_RGB565, buf[0]);
    }
    v = (struct view){6, SHAPE_SQUARE, 0};              /* x3 */
    view_size(&v, 256, 240, 0, &dw, &dh);
    assert(dw == 768 && dh == 720 && view_max(240) == 8);
    view_size(&v, 512, 480, 0, &dw, &dh);
    assert(dw == 768 && dh == 720);
    v = (struct view){0};
    view_size(&v, 256, 224, 4.0f / 3, &dw, &dh);
    scaler_setup(&s, 256, 224, dw, dh, 0);
    double t = ms();
    for (int i = 0; i < 200; i++) { for (int k = 0; k < 224; k++) px[k * 256] = (uint16_t)(i + k); scaler_render(&s, px, 512, PIX_RGB565, buf[i % 3]); }
    printf("scale: ok, full redraw %.2f ms on this host\n", (ms() - t) / 200);
    return 0;
}
