/* ui.h - text and boxes on a 640x360 RGB565 canvas (shown at x3). */
#ifndef XR_UI_H
#define XR_UI_H
#include <stdint.h>
#include "scale.h"
#define UI_W 640
#define UI_H 360
#define RGB(r, g, b) ((uint16_t)(((r) >> 3) << 11 | ((g) >> 2) << 5 | (b) >> 3))
extern uint16_t ui[UI_W * UI_H];
void ui_clear(uint16_t color);
void ui_box(int x, int y, int w, int h, uint16_t color);
/* 8x16 letters, UTF-8; stops after max letters. Returns the x behind the text. */
int ui_text(int x, int y, const char *s, uint16_t color, int max);
int ui_len(const char *s);
/* White on black into any picture. */
void ui_label(void *pixels, int w, int h, size_t pitch, enum pix_fmt fmt, const char *s);
#endif
