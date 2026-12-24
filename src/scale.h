/* scale.h - puts a core's picture into a 1920x1080 YUV420P (full range) display buffer.
 *
 * The display buffer is uncached video memory: it is only ever written, row by row, and rows
 * whose source lines did not change since this very buffer was last drawn are left alone. */
#ifndef XR_SCALE_H
#define XR_SCALE_H
#include <stddef.h>
#include <stdint.h>

#define PANEL_W 1920
#define PANEL_H 1080
#define PANEL_BYTES (PANEL_W * PANEL_H * 3 / 2)
#define SRC_MAX_W 1024
#define SRC_MAX_H 1024
#define SCALE_BUFFERS 4

enum pix_fmt { PIX_RGB565, PIX_XRGB8888, PIX_0RGB1555 };

struct axis {
    int src, n;
    int wide;                           /* a 16-pixel block reads more than 32 source pixels */
    uint16_t a[PANEL_W + 16], b[PANEL_W + 16];
    uint8_t w[PANEL_W + 16];            /* share of b, 0..128 */
    uint16_t base[PANEL_W / 16 + 1];
    uint8_t ia[PANEL_W + 16], ib[PANEL_W + 16];
};

struct scaler {
    int sw, sh, dx, dy, dw, dh, soft;
    unsigned geometry;                  /* grows with every change of the placement */
    struct axis x, xc, y;
    struct { const uint8_t *ptr; unsigned geometry; uint64_t sum[SRC_MAX_H]; } drawn[SCALE_BUFFERS];
    int next_slot;
    uint64_t sum[SRC_MAX_H];
    uint8_t ychg[SRC_MAX_H];
    int rows_written;                   /* of the last render, for statistics and tests */
};

/* Picture sw x sh into dw x dh, centred on the panel; a no-op when nothing changed. */
void scaler_setup(struct scaler *s, int sw, int sh, int dw, int dh, int soft);
/* pitch in bytes. */
void scaler_render(struct scaler *s, const void *pixels, size_t pitch, enum pix_fmt fmt, uint8_t *i420);

int pix_bytes(enum pix_fmt fmt);
uint64_t line_sum(const void *line, size_t bytes);

/* How large the picture is shown: size counts half steps of the console's lines (6 = x3), 0 fills
 * the height. Interlaced 480-line pictures count as 240 lines, so a game that switches keeps its size. */
enum view_shape { SHAPE_TV, SHAPE_SQUARE, SHAPE_WIDE, SHAPES };
struct view { int size, shape, soft; };
void view_size(const struct view *v, int sw, int sh, float aspect, int *dw, int *dh);
int view_max(int sh);                   /* largest size that is still smaller than the full height */
#endif
