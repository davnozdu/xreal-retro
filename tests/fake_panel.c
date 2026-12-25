/* Preloaded in tests: stands in for libxrealcomp.so. The picture lands in $FAKE_PANEL (I420). */
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#define BYTES (1920 * 1080 * 3 / 2)
int xreal_comp_render_i420(int (*render)(void *, uint8_t *), void *ctx) {
    static uint8_t *map, *buf[3];
    static int next;
    if (!map) {
        int fd = open(getenv("FAKE_PANEL"), O_RDWR | O_CREAT, 0644);
        if (fd < 0 || ftruncate(fd, BYTES)) return -1;
        map = mmap(NULL, BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        for (int i = 0; i < 3; i++) buf[i] = calloc(1, BYTES);
    }
    uint8_t *b = buf[next];
    next = (next + 1) % 3;
    if (render(ctx, b)) return -1;
    for (int i = 0; i < BYTES; i++) map[i] = b[i];
    return 0;
}
#ifdef __linux__
int fsync(int fd) { (void)fd; usleep(400000); return 0; }
#endif
int NRDisplayConfigService(const void *cfg) { (void)cfg; return 0; }
