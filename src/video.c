#include "video.h"
#include "ui.h"
#include "util.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct picture {
    uint8_t *pixels;                    /* SRC_MAX_W x SRC_MAX_H, room for the scaler's reads */
    int w, h;
    size_t pitch;
    enum pix_fmt fmt;
    float aspect;
    struct view view;
    char label[64];
};

static struct {
    struct picture pic[3];              /* back: ours, ready: newest complete, front: being drawn */
    struct picture last;                /* without the label */
    int back, ready, front, fresh, busy, stop, running;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake, idle;
    struct view view;
    struct scaler scaler;
    uint8_t *plain;
    double ms;
    uint64_t shown;
    unsigned shown_geometry;
    int (*render)(int (*)(void *, uint8_t *), void *);
} v = {.lock = PTHREAD_MUTEX_INITIALIZER, .wake = PTHREAD_COND_INITIALIZER, .idle = PTHREAD_COND_INITIALIZER};

static int draw(void *ctx, uint8_t *i420) {
    const struct picture *p = ctx;
    scaler_render(&v.scaler, p->pixels, p->pitch, p->fmt, i420);
    return 0;
}

static void put(struct picture *p) {
    int dw, dh;
    view_size(&p->view, p->w, p->h, p->aspect, &dw, &dh);
    scaler_setup(&v.scaler, p->w, p->h, dw, dh, p->view.soft);
    /* The same picture again (a 30 fps game, a menu, a still scene): the panel keeps showing it. */
    uint64_t sum = line_sum(p->pixels, p->pitch * (size_t)p->h) ^ (uint64_t)p->fmt;
    if (sum == v.shown && v.shown_geometry == v.scaler.geometry) return;
    if (v.render) { if (v.render(draw, p)) return; }
    else draw(p, v.plain);
    v.shown = sum;
    v.shown_geometry = v.scaler.geometry;
}

static void *loop(void *arg) {
    (void)arg;
    pthread_mutex_lock(&v.lock);
    while (!v.stop) {
        if (!v.fresh) {
            pthread_cond_broadcast(&v.idle);
            pthread_cond_wait(&v.wake, &v.lock);
            continue;
        }
        int t = v.front;
        v.front = v.ready;
        v.ready = t;
        v.fresh = 0;
        v.busy = 1;
        pthread_mutex_unlock(&v.lock);
        int64_t at = now_us();
        put(&v.pic[v.front]);
        double ms = (double)(now_us() - at) / 1000.0;
        pthread_mutex_lock(&v.lock);
        v.ms += (ms - v.ms) * 0.02;
        v.busy = 0;
    }
    pthread_mutex_unlock(&v.lock);
    return NULL;
}

int video_open(int headless) {
    if (headless) v.plain = calloc(1, PANEL_BYTES);
    else *(void **)&v.render = dlsym(RTLD_DEFAULT, "xreal_comp_render_i420");
    if (!v.plain && !v.render) {
        fprintf(stderr, "video: libxrealcomp.so is not loaded, start from the launcher menu\n");
        return -1;
    }
    struct picture *all[] = {&v.pic[0], &v.pic[1], &v.pic[2], &v.last};
    for (int i = 0; i < 4; i++) if (!(all[i]->pixels = calloc(1, SRC_MAX_W * SRC_MAX_H * 4))) return -1;
    v.back = 0; v.ready = 1; v.front = 2;
    v.running = pthread_create(&v.thread, NULL, loop, NULL) == 0;
    return v.running ? 0 : -1;
}

void video_view(const struct view *view) { v.view = *view; }

static void hand_over(const char *label) {
    struct picture *p = &v.pic[v.back];
    p->w = v.last.w; p->h = v.last.h; p->pitch = v.last.pitch;
    p->fmt = v.last.fmt; p->aspect = v.last.aspect;
    p->view = v.view;
    memcpy(p->pixels, v.last.pixels, p->pitch * (size_t)p->h);
    if (label && *label) ui_label(p->pixels, p->w, p->h, p->pitch, p->fmt, label);
    pthread_mutex_lock(&v.lock);
    int t = v.back;
    v.back = v.ready;
    v.ready = t;
    v.fresh = 1;
    pthread_cond_signal(&v.wake);
    pthread_mutex_unlock(&v.lock);
}

void video_show(const void *pixels, int w, int h, size_t pitch, enum pix_fmt fmt, float aspect, const char *label) {
    if (w <= 0 || h <= 0 || w > SRC_MAX_W || h > SRC_MAX_H) return;
    size_t row = (size_t)w * (size_t)pix_bytes(fmt);
    v.last.w = w; v.last.h = h; v.last.pitch = row; v.last.fmt = fmt; v.last.aspect = aspect;
    for (int y = 0; y < h; y++) memcpy(v.last.pixels + (size_t)y * row, (const uint8_t *)pixels + (size_t)y * pitch, row);
    hand_over(label);
}

void video_again(const char *label) { if (v.last.w) hand_over(label); }

void video_wait(void) {
    pthread_mutex_lock(&v.lock);
    while (v.fresh || v.busy) pthread_cond_wait(&v.idle, &v.lock);
    pthread_mutex_unlock(&v.lock);
}

double video_draw_ms(void) { return v.ms; }

int video_dump(const char *path) {
    FILE *f = v.plain ? fopen(path, "wb") : NULL;
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", PANEL_W, PANEL_H);
    const uint8_t *u = v.plain + PANEL_W * PANEL_H, *w = u + PANEL_W * PANEL_H / 4;
    for (int y = 0; y < PANEL_H; y++) for (int x = 0; x < PANEL_W; x++) {
        int c = y / 2 * (PANEL_W / 2) + x / 2;
        double l = v.plain[y * PANEL_W + x], cb = u[c] - 128, cr = w[c] - 128;
        double rgb[3] = {l + 1.402 * cr, l - 0.344 * cb - 0.714 * cr, l + 1.772 * cb};
        for (int i = 0; i < 3; i++) fputc(rgb[i] < 0 ? 0 : rgb[i] > 255 ? 255 : (int)rgb[i], f);
    }
    fclose(f);
    return 0;
}

void video_close(void) {
    if (v.running) {
        pthread_mutex_lock(&v.lock);
        v.stop = 1;
        pthread_cond_signal(&v.wake);
        pthread_mutex_unlock(&v.lock);
        pthread_join(v.thread, NULL);
        v.running = 0;
    }
    /* Gives the display memory back; the library's own exit path is not used (see main.c). */
    if (v.render) {
        int (*config)(const void *);
        *(void **)&config = dlsym(RTLD_DEFAULT, "NRDisplayConfigService");
        if (config) config(NULL);
    }
}
