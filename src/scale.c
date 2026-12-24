#include "scale.h"

#include <arm_acle.h>
#include <arm_neon.h>
#include <math.h>
#include <string.h>

int pix_bytes(enum pix_fmt fmt) { return fmt == PIX_XRGB8888 ? 4 : 2; }

uint64_t line_sum(const void *line, size_t bytes) {
    const uint8_t *p = line;
    uint32_t a = 0x9e3779b9u, b = 0x7f4a7c15u;
    size_t i = 0;
    for (; i + 16 <= bytes; i += 16) {
        uint64_t v[2];
        memcpy(v, p + i, 16);
        a = __crc32cd(a, v[0]);
        b = __crc32cd(b, v[1]);
    }
    for (; i < bytes; i++) a = __crc32cb(a, p[i]);
    uint64_t sum = (uint64_t)a << 32 | b;
    return sum ? sum : 1;
}

/* Sharp bilinear: pixels stay flat squares and only the seam between two of them is blended,
 * over at most one output pixel. At whole multiples it is plain pixel repetition. soft = the seam
 * takes the whole pixel. */
static void axis_build(struct axis *x, int src, int n, int soft) {
    x->src = src;
    x->n = n;
    x->wide = 0;
    float ratio = (float)src / (float)n;
    float sharp = floorf(1.0f / ratio);
    if (sharp < 1.0f || soft) sharp = 1.0f;
    for (int d = 0; d < n; d++) {
        float pos = ((float)d + 0.5f) * ratio - 0.5f;
        int i = (int)floorf(pos);
        float f = (pos - (float)i - 0.5f) * sharp + 0.5f;
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
        int w = (int)(f * 128.0f + 0.5f), a = i, b = i + 1;
        if (a < 0) a = 0;
        if (b > src - 1) b = src - 1;
        if (a > src - 1) a = src - 1;
        x->a[d] = (uint16_t)a;
        x->b[d] = (uint16_t)b;
        x->w[d] = (uint8_t)w;
    }
    int padded = (n + 15) & ~15;
    for (int d = n; d < padded; d++) {
        x->a[d] = x->a[n - 1];
        x->b[d] = x->b[n - 1];
        x->w[d] = x->w[n - 1];
    }
    for (int d = 0; d < padded; d += 16) {
        int base = x->a[d];
        x->base[d / 16] = (uint16_t)base;
        for (int k = d; k < d + 16; k++) {
            int ia = x->a[k] - base, ib = x->b[k] - base;
            if (ib > 31) { x->wide = 1; ia = ib = 0; }
            x->ia[k] = (uint8_t)ia;
            x->ib[k] = (uint8_t)ib;
        }
    }
}

/* src has 32 readable bytes behind its end, dst is written in steps of 16. */
static void axis_run(const struct axis *x, const uint8_t *src, uint8_t *dst) {
    if (x->wide) {
        for (int d = 0; d < x->n; d++)
            dst[d] = (uint8_t)((src[x->a[d]] * (128 - x->w[d]) + src[x->b[d]] * x->w[d] + 64) >> 7);
        return;
    }
    const uint8x16_t full = vdupq_n_u8(128);
    for (int d = 0; d < x->n; d += 16) {
        uint8x16x2_t in = vld1q_u8_x2(src + x->base[d / 16]);
        uint8x16_t a = vqtbl2q_u8(in, vld1q_u8(x->ia + d));
        uint8x16_t b = vqtbl2q_u8(in, vld1q_u8(x->ib + d));
        uint8x16_t w = vld1q_u8(x->w + d), v = vsubq_u8(full, w);
        uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(a), vget_low_u8(v)), vget_low_u8(b), vget_low_u8(w));
        uint16x8_t hi = vmlal_high_u8(vmull_high_u8(a, v), b, w);
        vst1q_u8(dst + d, vrshrn_high_n_u16(vrshrn_n_u16(lo, 7), hi, 7));
    }
}

static void blend(const uint8_t *a, const uint8_t *b, int w, uint8_t *dst, int n) {
    uint8x8_t vb = vdup_n_u8((uint8_t)w), va = vdup_n_u8((uint8_t)(128 - w));
    int d = 0;
    for (; d + 16 <= n; d += 16) {
        uint8x16_t x = vld1q_u8(a + d), y = vld1q_u8(b + d);
        uint16x8_t lo = vmlal_u8(vmull_u8(vget_low_u8(x), va), vget_low_u8(y), vb);
        uint16x8_t hi = vmlal_u8(vmull_u8(vget_high_u8(x), va), vget_high_u8(y), vb);
        vst1q_u8(dst + d, vcombine_u8(vrshrn_n_u16(lo, 7), vrshrn_n_u16(hi, 7)));
    }
    for (; d < n; d++) dst[d] = (uint8_t)((a[d] * (128 - w) + b[d] * w + 64) >> 7);
}

/* One source line to full-resolution Y, U, V (BT.601 full range, what dpgdc expects). */
static void to_yuv(const uint8_t *line, int w, enum pix_fmt fmt, uint8_t *yo, uint8_t *uo, uint8_t *vo) {
    const int16x8_t half = vdupq_n_s16(128);
    uint8_t tail[8 * 4];
    for (int x = 0; x < w; x += 8) {
        const uint8_t *p = line + (size_t)x * (size_t)pix_bytes(fmt);
        if (x + 8 > w) {        /* never read behind the core's line */
            memset(tail, 0, sizeof(tail));
            memcpy(tail, p, (size_t)(w - x) * (size_t)pix_bytes(fmt));
            p = tail;
        }
        uint8x8_t r, g, b;
        if (fmt == PIX_XRGB8888) {
            uint8x8x4_t q = vld4_u8(p);
            b = q.val[0]; g = q.val[1]; r = q.val[2];
        } else {
            uint16x8_t q = vreinterpretq_u16_u8(vld1q_u8(p));
            if (fmt == PIX_0RGB1555)   /* to 565, the new low green bit repeats the top one */
                q = vorrq_u16(vorrq_u16(vshlq_n_u16(vandq_u16(q, vdupq_n_u16(0x7fe0)), 1), vandq_u16(q, vdupq_n_u16(31))),
                              vandq_u16(vshrq_n_u16(q, 4), vdupq_n_u16(0x20)));
            uint8x8_t r5 = vshrn_n_u16(q, 8), g6 = vshrn_n_u16(q, 3), b5 = vmovn_u16(vshlq_n_u16(q, 3));
            r = vsri_n_u8(r5, r5, 5);
            g = vsri_n_u8(g6, g6, 6);
            b = vsri_n_u8(b5, b5, 5);
        }
        uint16x8_t y = vmlal_u8(vmlal_u8(vmull_u8(r, vdup_n_u8(77)), g, vdup_n_u8(150)), b, vdup_n_u8(29));
        vst1_u8(yo + x, vrshrn_n_u16(y, 8));
        int16x8_t rs = vreinterpretq_s16_u16(vmovl_u8(r)), gs = vreinterpretq_s16_u16(vmovl_u8(g)),
                  bs = vreinterpretq_s16_u16(vmovl_u8(b));
        int16x8_t u = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(bs, 127), rs, -43), gs, -84);
        int16x8_t v = vmlaq_n_s16(vmlaq_n_s16(vmulq_n_s16(rs, 127), gs, -106), bs, -21);
        vst1_u8(uo + x, vqmovun_s16(vaddq_s16(vrshrq_n_s16(u, 8), half)));
        vst1_u8(vo + x, vqmovun_s16(vaddq_s16(vrshrq_n_s16(v, 8), half)));
    }
}

void scaler_setup(struct scaler *s, int sw, int sh, int dw, int dh, int soft) {
    if (dw > PANEL_W) dw = PANEL_W;
    if (dh > PANEL_H) dh = PANEL_H;
    dw &= ~1;
    dh &= ~1;
    if (s->geometry && s->sw == sw && s->sh == sh && s->dw == dw && s->dh == dh && s->soft == soft) return;
    s->soft = soft;
    s->sw = sw;
    s->sh = sh;
    s->dw = dw;
    s->dh = dh;
    s->dx = ((PANEL_W - dw) / 2) & ~1;
    s->dy = ((PANEL_H - dh) / 2) & ~1;
    s->geometry++;
    axis_build(&s->x, sw, dw, soft);
    axis_build(&s->xc, sw, dw / 2, soft);
    axis_build(&s->y, sh, dh, soft);
}

struct wide_row { int line; uint8_t y[PANEL_W + 16], u[PANEL_W / 2 + 16], v[PANEL_W / 2 + 16]; };

static struct wide_row *wide_get(struct scaler *s, struct wide_row *rows, int line, const uint8_t *pixels,
                                 size_t pitch, enum pix_fmt fmt) {
    struct wide_row *r = &rows[line & 1];
    if (r->line == line) return r;
    uint8_t y[SRC_MAX_W + 48], u[SRC_MAX_W + 48], v[SRC_MAX_W + 48];
    to_yuv(pixels + (size_t)line * pitch, s->sw, fmt, y, u, v);
    axis_run(&s->x, y, r->y);
    axis_run(&s->xc, u, r->u);
    axis_run(&s->xc, v, r->v);
    r->line = line;
    return r;
}

static void put_row(const uint8_t *a, const uint8_t *b, int w, uint8_t *dst, int n) {
    if (w == 0) { memcpy(dst, a, (size_t)n); return; }
    if (w == 128) { memcpy(dst, b, (size_t)n); return; }
    uint8_t mixed[PANEL_W + 16];
    blend(a, b, w, mixed, n);
    memcpy(dst, mixed, (size_t)n);
}

void scaler_render(struct scaler *s, const void *pixels, size_t pitch, enum pix_fmt fmt, uint8_t *i420) {
    uint8_t *yp = i420, *up = i420 + PANEL_W * PANEL_H, *vp = up + PANEL_W * PANEL_H / 4;
    int slot = -1;
    for (int i = 0; i < SCALE_BUFFERS; i++) if (s->drawn[i].ptr == i420) slot = i;
    if (slot < 0) {
        slot = s->next_slot;
        s->next_slot = (s->next_slot + 1) % SCALE_BUFFERS;
        s->drawn[slot].ptr = i420;
        s->drawn[slot].geometry = 0;
    }
    uint64_t *old = s->drawn[slot].sum;
    if (s->drawn[slot].geometry != s->geometry) {
        memset(yp, 0, PANEL_W * PANEL_H);
        memset(up, 128, PANEL_W * PANEL_H / 2);
        memset(old, 0, sizeof(s->drawn[slot].sum));
        s->drawn[slot].geometry = s->geometry;
    }
    size_t bytes = (size_t)s->sw * (size_t)pix_bytes(fmt);
    for (int i = 0; i < s->sh; i++) {
        uint64_t sum = line_sum((const uint8_t *)pixels + (size_t)i * pitch, bytes);
        s->ychg[i] = old[i] != sum;
        old[i] = sum;
    }

    static struct wide_row rows[2];
    rows[0].line = rows[1].line = -1;
    s->rows_written = 0;
    for (int d = 0; d < s->dh; d++) {
        int a = s->y.a[d], b = s->y.b[d], w = s->y.w[d];
        if (w == 0) b = a;
        if (w == 128) a = b;
        if (!s->ychg[a] && !s->ychg[b]) continue;
        const struct wide_row *ra = wide_get(s, rows, a, pixels, pitch, fmt);
        const struct wide_row *rb = wide_get(s, rows, b, pixels, pitch, fmt);
        int row = s->dy + d;
        put_row(ra->y, rb->y, w, yp + (size_t)row * PANEL_W + s->dx, s->dw);
        if (!(d & 1)) {
            size_t at = (size_t)(row / 2) * (PANEL_W / 2) + (size_t)(s->dx / 2);
            put_row(ra->u, rb->u, w, up + at, s->dw / 2);
            put_row(ra->v, rb->v, w, vp + at, s->dw / 2);
        }
        s->rows_written++;
    }
}

static int lines_of(int sh) { return sh > 300 ? (sh + 1) / 2 : sh; }

int view_max(int sh) { return (PANEL_H * 2 - 1) / lines_of(sh); }

void view_size(const struct view *v, int sw, int sh, float aspect, int *dw, int *dh) {
    float h = PANEL_H;
    if (v->size > 0 && v->size * lines_of(sh) / 2 < PANEL_H) h = (float)(v->size * lines_of(sh)) / 2.0f;
    if (v->shape == SHAPE_SQUARE) aspect = (float)sw / (float)(sw > 400 && sh <= 300 ? sh * 2 : sh);
    if (v->shape == SHAPE_WIDE) aspect = 16.0f / 9.0f;
    if (!(aspect > 0.1f && aspect < 10.0f)) aspect = 4.0f / 3.0f;
    float w = h * aspect;
    if (w > PANEL_W) { w = PANEL_W; h = w / aspect; }
    *dw = ((int)(w + 0.5f) + 1) & ~1;
    *dh = ((int)(h + 0.5f) + 1) & ~1;
}
