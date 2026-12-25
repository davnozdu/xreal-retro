#include "input.h"
#include "util.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "../third_party/libretro.h"

#define PORT_PAD 27197          /* XREAL Stream: gamepad and on-screen pad */
#define PORT_PAD_OLD 27195      /* its Boosteroid screen */
#define PORT_RC 8770            /* xreal_rc_glass: D-pad of the Bluetooth remote */
#define ACTIVE_FLAG "/tmp/xreal_kbd.active"
#define REDIAL_US 20000000
#define SILENCE_US 400000       /* a repeating sender that stops has let go of everything */

enum { KEY_MINUS_ = 108, KEY_PLUS_ = 103, KEY_OK_ = 373, KEY_ALT_ = 431 };
enum { RC_RIGHT = 0xff03, RC_LEFT, RC_UP, RC_DOWN };

enum { FROM_APP, FROM_OLD_APP, FROM_JS, SOURCES };

struct key_event { struct timeval time; uint16_t type, code; int32_t value; };
struct js_event_ { uint32_t time; int16_t value; uint8_t type, number; };

static struct {
    int phone[2], js, keys, rc, seen;
    int64_t hello, dialed[2], answered[2];
    struct pad from[SOURCES][MAX_PADS]; /* as each source says */
    struct pad pad[MAX_PADS];           /* all of them together */
    int repeats[2][MAX_PADS];
    int64_t heard[2][MAX_PADS];
    enum nav queue[32];
    int qr, qn;
    uint32_t held;                      /* menu bits held on any pad */
    int64_t repeat_at;
    int temple;                         /* +/- held */
    int64_t temple_at;
    int combo;
} in = {.phone = {-1, -1}, .js = -1, .keys = -1, .rc = -1};

static int16_t le16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }

int pad_parse(const uint8_t *p, size_t n, struct pad *out, int *repeats) {
    if (n < 21 || memcmp(p, "XPAD", 4)) return -1;
    int player = n >= 22 ? p[21] & 0x7f : 0;
    if (player >= MAX_PADS) return -1;
    out->buttons = (uint32_t)p[4] | (uint32_t)p[5] << 8 | (uint32_t)p[6] << 16 | (uint32_t)p[7] << 24;
    out->lx = le16(p + 8); out->ly = le16(p + 10);
    out->rx = le16(p + 12); out->ry = le16(p + 14);
    out->l2 = le16(p + 16); out->r2 = le16(p + 18);
    out->hat = p[20] & 15;
    out->right_ok = n >= 22 && p[21] >> 7;
    *repeats = n >= 22;
    return player;
}

uint16_t pad_retro(const struct pad *p, int stick_is_dpad) {
    /* by place on the pad: Android's A is the lower button, which libretro calls B */
    static const uint8_t map[][2] = {
        {XP_A, RETRO_DEVICE_ID_JOYPAD_B}, {XP_B, RETRO_DEVICE_ID_JOYPAD_A}, {XP_X, RETRO_DEVICE_ID_JOYPAD_Y},
        {XP_Y, RETRO_DEVICE_ID_JOYPAD_X}, {XP_L1, RETRO_DEVICE_ID_JOYPAD_L}, {XP_R1, RETRO_DEVICE_ID_JOYPAD_R},
        {XP_L2, RETRO_DEVICE_ID_JOYPAD_L2}, {XP_R2, RETRO_DEVICE_ID_JOYPAD_R2}, {XP_L3, RETRO_DEVICE_ID_JOYPAD_L3},
        {XP_R3, RETRO_DEVICE_ID_JOYPAD_R3}, {XP_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT}, {XP_START, RETRO_DEVICE_ID_JOYPAD_START}};
    uint16_t r = 0;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) if (p->buttons >> map[i][0] & 1) r |= (uint16_t)(1u << map[i][1]);
    int far = stick_is_dpad ? 14000 : 40000;
    if (p->hat & 1 || p->ly < -far) r |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
    if (p->hat & 4 || p->ly > far) r |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    if (p->hat & 8 || p->lx < -far) r |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (p->hat & 2 || p->lx > far) r |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    return r;
}

static int16_t further(int16_t a, int16_t b) { return abs(b) > abs(a) ? b : a; }

void pad_add(struct pad *to, const struct pad *p) {
    to->buttons |= p->buttons;
    to->hat |= p->hat;
    to->lx = further(to->lx, p->lx); to->ly = further(to->ly, p->ly);
    to->rx = further(to->rx, p->rx); to->ry = further(to->ry, p->ry);
    to->l2 = further(to->l2, p->l2); to->r2 = further(to->r2, p->r2);
    if (p->buttons) to->right_ok = p->right_ok;
}

static void push(enum nav n) {
    if (in.qn < 32) in.queue[(in.qr + in.qn++) % 32] = n;
}

/* The phone's address: the tunnel writes it down, plain USB networking has a fixed one. */
static void phone_address(char *out, size_t cap) {
    const char *env = getenv("XREAL_PHONE_IP");
    snprintf(out, cap, "%s", env && *env ? env : "169.254.1.10");
    FILE *f = env && *env ? NULL : fopen("/tmp/xbulk.lan", "r");
    char line[64];
    if (f && fgets(line, sizeof(line), f)) {
        line[strcspn(line, "/ \r\n")] = 0;
        if (line[0]) snprintf(out, cap, "%s", line);
    }
    if (f) fclose(f);
}

static int dial(int port) {
    char ip[64];
    phone_address(ip, sizeof(ip));
    struct sockaddr_in to = {.sin_family = AF_INET, .sin_port = htons((uint16_t)port)};
    if (inet_pton(AF_INET, ip, &to.sin_addr) != 1) return -1;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    if (connect(fd, (struct sockaddr *)&to, sizeof(to))) { close(fd); return -1; }
    return fd;
}

static void poll_phone(int64_t now) {
    static const int ports[2] = {PORT_PAD, PORT_PAD_OLD};
    int say = now - in.hello > 1000000;
    if (say) in.hello = now;
    for (int i = 0; i < 2; i++) {
        /* The tunnel may come up, or the phone may change, after we started: dial again while quiet.
         * Not often: every new socket takes one of the tunnel's 128 places for a while. */
        if (say && (!in.dialed[i] || (now - in.dialed[i] > REDIAL_US && now - in.answered[i] > REDIAL_US))) {
            if (in.phone[i] >= 0) close(in.phone[i]);
            in.dialed[i] = now;
            in.phone[i] = dial(ports[i]);
        }
        if (in.phone[i] < 0) continue;
        if (say) (void)!send(in.phone[i], "XPADHELLO", 9, 0);
        uint8_t p[64];
        for (ssize_t n; (n = recv(in.phone[i], p, sizeof(p), 0)) > 0;) {
            struct pad s;
            int repeats, k = pad_parse(p, (size_t)n, &s, &repeats);
            if (k < 0) continue;
            in.from[i][k] = s;
            in.repeats[i][k] = repeats;
            in.answered[i] = in.heard[i][k] = now;
            in.seen |= 1 << k;
        }
    }
    for (int i = 0; i < 2; i++) for (int k = 0; k < MAX_PADS; k++)
        if (in.repeats[i][k] && now - in.heard[i][k] > SILENCE_US) memset(&in.from[i][k], 0, sizeof(in.from[i][k]));
}

static void poll_js(void) {
    struct js_event_ e;
    static const uint8_t map[] = {XP_A, XP_B, XP_X, XP_Y, XP_L1, XP_R1, XP_SELECT, XP_START, XP_GUIDE, XP_L3, XP_R3};
    struct pad *p = &in.from[FROM_JS][0];
    while (in.js >= 0 && read(in.js, &e, sizeof(e)) == (ssize_t)sizeof(e)) {
        if (e.type & 0x80) continue;            /* where things stood when it was opened, not a press */
        in.seen |= 1;
        if ((e.type & 0x7f) == 1 && e.number < sizeof(map)) {
            if (e.value) p->buttons |= 1u << map[e.number]; else p->buttons &= ~(1u << map[e.number]);
        } else if ((e.type & 0x7f) == 2) {
            int neg = e.value < -16000, pos = e.value > 16000;
            if (e.number == 0) p->lx = e.value;
            if (e.number == 1) p->ly = e.value;
            if (e.number == 3) p->rx = e.value;
            if (e.number == 4) p->ry = e.value;
            if (e.number == 6) p->hat = (uint8_t)((p->hat & 5) | (neg ? 8 : 0) | (pos ? 2 : 0));
            if (e.number == 7) p->hat = (uint8_t)((p->hat & 10) | (neg ? 1 : 0) | (pos ? 4 : 0));
        }
    }
}

static void key(int code, int value) {
    if (value != 1) return;
    if (code == KEY_OK_) push(NAV_OK);
    if (code == KEY_ALT_) push(NAV_BACK);
    if (code == RC_LEFT) push(NAV_LEFT);
    if (code == RC_RIGHT) push(NAV_RIGHT);
    if (code == RC_UP) push(NAV_UP);
    if (code == RC_DOWN) push(NAV_DOWN);
    if (code == KEY_PLUS_) push(NAV_VOL_UP);
    if (code == KEY_MINUS_) push(NAV_VOL_DOWN);
}

static void poll_keys(int64_t now) {
    struct key_event e;
    while (in.keys >= 0 && read(in.keys, &e, sizeof(e)) == (ssize_t)sizeof(e)) {
        if (e.type != 1) continue;
        key(e.code, e.value);
        if (e.code != KEY_PLUS_ && e.code != KEY_MINUS_) continue;
        if (e.value == 1) { in.temple = e.code; in.temple_at = now + 400000; }
        if (e.value == 0) in.temple = 0;
    }
    if (in.temple && now >= in.temple_at) { key(in.temple, 1); in.temple_at = now + 90000; }
    struct { uint32_t magic; uint16_t code, value; } r;
    while (in.rc >= 0 && recv(in.rc, &r, sizeof(r), 0) == (ssize_t)sizeof(r)) {
        int code = ntohs(r.code);
        /* the four temple codes come through event0 as well */
        if (ntohl(r.magic) == 0x58524331u && (code >= 0xff00 || in.keys < 0)) key(code, ntohs(r.value) == 2 ? 1 : ntohs(r.value));
    }
}

/* Pads drive the menus too, with key repeat; Guide or Select+Start opens the game menu. */
static void poll_menu(int64_t now) {
    uint32_t bits = 0;
    int combo = 0;
    for (int k = 0; k < MAX_PADS; k++) {
        uint16_t r = pad_retro(&in.pad[k], 1);
        uint32_t b = in.pad[k].buttons;
        if (r >> RETRO_DEVICE_ID_JOYPAD_UP & 1) bits |= 1u << NAV_UP;
        if (r >> RETRO_DEVICE_ID_JOYPAD_DOWN & 1) bits |= 1u << NAV_DOWN;
        if (r >> RETRO_DEVICE_ID_JOYPAD_LEFT & 1) bits |= 1u << NAV_LEFT;
        if (r >> RETRO_DEVICE_ID_JOYPAD_RIGHT & 1) bits |= 1u << NAV_RIGHT;
        int ok = in.pad[k].right_ok ? XP_B : XP_A, back = XP_A + XP_B - ok;
        if (b & (1u << ok | 1u << XP_START)) bits |= 1u << NAV_OK;
        if (b & 1u << back) bits |= 1u << NAV_BACK;
        if (b & 1u << XP_GUIDE || (b >> XP_SELECT & 1 && b >> XP_START & 1)) combo = 1;
    }
    if (combo && !in.combo) push(NAV_MENU);
    in.combo = combo;
    if (combo) bits = 0;
    uint32_t fresh = bits & ~in.held;
    for (int n = NAV_UP; n <= NAV_BACK; n++) if (fresh >> n & 1) push((enum nav)(n + 100));
    if (fresh) in.repeat_at = now + 350000;
    uint32_t arrows = bits & (1u << NAV_UP | 1u << NAV_DOWN | 1u << NAV_LEFT | 1u << NAV_RIGHT);
    if (arrows && !fresh && now >= in.repeat_at) {
        for (int n = NAV_UP; n <= NAV_RIGHT; n++) if (arrows >> n & 1) push((enum nav)(n + 100));
        in.repeat_at = now + 70000;
    }
    in.held = bits;
}

enum nav input_nav(int in_game) {
    while (in.qn) {
        int n = in.queue[in.qr];
        in.qr = (in.qr + 1) % 32;
        in.qn--;
        if (n > 100) {                       /* from a pad: the game's own while it runs */
            if (in_game) continue;
            return (enum nav)(n - 100);
        }
        if (in_game && (n == NAV_OK || n == NAV_BACK)) return NAV_MENU;
        if (!in_game && n == NAV_VOL_UP) return NAV_UP;
        if (!in_game && n == NAV_VOL_DOWN) return NAV_DOWN;
        return (enum nav)n;
    }
    return NAV_NONE;
}

void input_forget(void) { in.qn = 0; in.temple = 0; }
const struct pad *input_pad(int i) { return &in.pad[i]; }
int input_pads_seen(void) { return in.seen; }

void input_poll(void) {
    int64_t now = now_us();
    poll_phone(now);
    poll_js();
    memset(in.pad, 0, sizeof(in.pad));
    for (int i = 0; i < SOURCES; i++) for (int k = 0; k < MAX_PADS; k++) pad_add(&in.pad[k], &in.from[i][k]);
    poll_keys(now);
    poll_menu(now);
}

/* The wear sensor's ioctl may wait for the chip, so it never runs in the game's thread. */
static int worn = 1;
static void *wear_loop(void *arg) {
    (void)arg;
    for (int off = 0;; usleep(400000)) {
        int fd = open("/dev/cap_sensor", O_RDWR);
        uint8_t state = 0;
        if (fd < 0) return NULL;
        int rc = ioctl(fd, 0x80014901UL, &state);
        close(fd);
        off = rc == 0 && state == 2 ? off + 1 : 0;
        __atomic_store_n(&worn, off < 4, __ATOMIC_RELAXED);
    }
}
int input_worn(void) { return __atomic_load_n(&worn, __ATOMIC_RELAXED); }

/* Linux makes a js0 of tablets and touch panels as well, and their axes rest at the end stop. */
static int open_js(void) {
    int fd = open("/dev/input/js0", O_RDONLY | O_NONBLOCK), pad = 0;
#ifdef __linux__
    uint16_t codes[0x200] = {0};
    uint8_t count = 0;
    if (fd >= 0 && ioctl(fd, 0x80016a12UL /* JSIOCGBUTTONS */, &count) >= 0
        && ioctl(fd, 0x84006a34UL /* JSIOCGBTNMAP */, codes) >= 0)
        for (int i = 0; i < count; i++) pad |= codes[i] == 0x130;       /* BTN_SOUTH: every gamepad has it */
#endif
    if (fd >= 0 && !pad) {
        fprintf(stderr, "input: js0 is not a gamepad\n");
        close(fd);
        fd = -1;
    }
    return fd;
}

void input_open(void) {
    in.keys = open("/dev/input/event0", O_RDONLY | O_NONBLOCK);
#ifdef __linux__
    if (in.keys >= 0) ioctl(in.keys, 0x40044590UL /* EVIOCGRAB */, 1);
#endif
    in.js = open_js();
    in.rc = socket(AF_INET, SOCK_DGRAM, 0);
    if (in.rc >= 0) {
        int one = 1;
        struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(PORT_RC), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
        setsockopt(in.rc, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        fcntl(in.rc, F_SETFL, O_NONBLOCK);
        if (bind(in.rc, (struct sockaddr *)&me, sizeof(me))) { close(in.rc); in.rc = -1; }
    }
    /* while it exists the launcher leaves the buttons alone and the remote's left/right come through */
    FILE *f = in.keys >= 0 ? fopen(ACTIVE_FLAG, "w") : NULL;
    if (f) { fprintf(f, "%d\n", (int)getpid()); fclose(f); }
    pthread_t t;
    if (access("/dev/cap_sensor", F_OK) == 0 && !getenv("XREAL_WORN_ALWAYS") && !pthread_create(&t, NULL, wear_loop, NULL)) pthread_detach(t);
}

void input_close(void) {
    if (in.keys >= 0) unlink(ACTIVE_FLAG);
    int *fds[] = {&in.phone[0], &in.phone[1], &in.js, &in.keys, &in.rc};
    for (int i = 0; i < 5; i++) { if (*fds[i] >= 0) close(*fds[i]); *fds[i] = -1; }
}
