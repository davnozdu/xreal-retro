#include "audio.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#ifdef __linux__
#include <linux/sockios.h>
#endif

#define FRAME 8                         /* stereo s32le */
#define BPS (48000 * FRAME)
#define LEAD_BYTES (BPS * 30 / 1000)    /* reserve in front of the daemon's 60 ms pulls */

static struct {
    char path[108];
    int fd, gain;
    double step, trim;
    struct resampler r;
    int32_t buf[48000 / 4 * 2];         /* 250 ms */
    size_t have;                        /* bytes */
    int64_t retry;
} a = {.fd = -1, .gain = 65536};

size_t resample(struct resampler *r, const int16_t *in, size_t frames, double step, int gain, int32_t *out, size_t cap) {
    size_t n = 0;
    double pos = r->pos;                /* 0 = r->last, 1 = in[0] */
    while (n < cap) {
        size_t i = (size_t)pos;
        if (i >= frames) break;
        int32_t f = (int32_t)((pos - (double)i) * 32768.0);
        const int16_t *x = i ? in + (i - 1) * 2 : r->last, *y = in + i * 2;
        for (int c = 0; c < 2; c++) {
            int64_t v = ((int64_t)x[c] * (32768 - f) + (int64_t)y[c] * f) * gain >> 15;
            out[n * 2 + (size_t)c] = v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int32_t)v;
        }
        n++;
        pos += step;
    }
    if (frames) {
        r->last[0] = in[frames * 2 - 2];
        r->last[1] = in[frames * 2 - 1];
        r->pos = pos - (double)frames;
        if (r->pos < 0) r->pos = 0;
    }
    return n;
}

void audio_open(const char *sock_path, double rate) {
    audio_close();
    snprintf(a.path, sizeof(a.path), "%s", sock_path);
    a.step = rate / 48000.0;
    a.trim = 0;
    memset(&a.r, 0, sizeof(a.r));
}

void audio_rate(double rate) { a.step = rate / 48000.0; }

void audio_volume(int percent) { a.gain = (int)(65536.0 * percent / 100.0 * percent / 100.0); }

void audio_write(const int16_t *stereo, size_t frames) {
    if (!a.path[0]) return;
    size_t cap = (sizeof(a.buf) - a.have) / FRAME;
    a.have += FRAME * resample(&a.r, stereo, frames, a.step * (1.0 + a.trim), a.gain, a.buf + a.have / 4, cap);
}

static int dial(void) {
    if (a.fd >= 0) return 0;
    int64_t now = now_us();
    if (now < a.retry) return -1;
    a.retry = now + 1000000;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    struct sockaddr_un to = {.sun_family = AF_UNIX};
    snprintf(to.sun_path, sizeof(to.sun_path), "%s", a.path);
    if (fd < 0) return -1;
    if (connect(fd, (struct sockaddr *)&to, sizeof(to))) { close(fd); return -1; }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    int size = 32768;
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
    static const uint8_t silence[LEAD_BYTES];
    if (send(fd, silence, sizeof(silence), MSG_NOSIGNAL) != (ssize_t)sizeof(silence)) { close(fd); return -1; }
    a.fd = fd;
    return 0;
}

void audio_flush(void) {
    if (!a.path[0]) return;
    if (dial()) { a.have = 0; return; }
#ifdef SIOCOUTQ
    /* The daemon takes sound out of the socket as long as its own 120 ms have room. A queue that
     * stays here means our clock is ahead of the DAC: play a little faster until it is gone, and
     * a hair slower otherwise, so that the reserve never runs dry. */
    int queued = 0;
    if (!ioctl(a.fd, SIOCOUTQ, &queued)) a.trim = queued > BPS * 15 / 1000 ? 0.004 : -0.0002;
#endif
    size_t sent = 0;
    while (sent < a.have) {
        ssize_t n = send(a.fd, (const uint8_t *)a.buf + sent, a.have - sent, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { close(a.fd); a.fd = -1; a.have = 0; return; }
        if (n <= 0) break;
        sent += (size_t)n;
    }
    a.have -= sent;
    memmove(a.buf, (uint8_t *)a.buf + sent, a.have);
    if (a.have % FRAME) { audio_pause(); return; }      /* cut inside a sample: start over */
    if (a.have > BPS * 120 / 1000) {                    /* nobody takes it: keep the newest 60 ms */
        size_t drop = a.have - BPS * 60 / 1000;
        memmove(a.buf, (uint8_t *)a.buf + drop, a.have - drop);
        a.have -= drop;
    }
}

void audio_pause(void) {
    if (a.fd >= 0) close(a.fd);
    a.fd = -1;
    a.have = 0;
    a.retry = 0;
}

void audio_close(void) { audio_pause(); a.path[0] = 0; }
