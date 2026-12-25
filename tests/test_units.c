#include "../src/audio.h"
#include "../src/input.h"
#include "../src/roms.h"
#include "../src/util.h"
#include "../third_party/libretro.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char dir[] = "/tmp/xr-units-XXXXXX";
static const char *put(const char *name, const void *data, size_t n) {
    static char p[4][512]; static int k; char *o = p[k++ & 3];
    snprintf(o, 512, "%s/%s", dir, name);
    char d[512]; snprintf(d, sizeof(d), "%s", o); *strrchr(d, '/') = 0; make_dirs(d);
    assert(!file_write(o, data, n));
    return o;
}
static const char *core(const char *path) { const struct console *c = rom_console(path); return c ? c->core : "-"; }

int main(void) {
    assert(mkdtemp(dir));
    static uint8_t rom[40000];
    /* which console */
    assert(!strcmp(core("/x/Sonic.MD"), "picodrive") && !strcmp(core("a.nes"), "fceumm"));
    assert(!strcmp(core(put("any/a.bin", rom, 9000)), "-"));
    assert(!strcmp(core(put("Sega/hacks/b.bin", rom, 9000)), "picodrive"));
    assert(!strcmp(core(put("Mega Drive (hacks)/b.bin", rom, 9000)), "picodrive"));
    assert(!strcmp(core(put("Game Boy Advance/x.bin", rom, 9000)), "gpsp") && !strcmp(core(put("Денди/x.bin", rom, 9000)), "fceumm"));
    memcpy(rom + 0x100, "SEGA MEGA DRIVE", 15);
    assert(!strcmp(core(put("any/c.bin", rom, 9000)), "picodrive"));
    memset(rom, 0, sizeof(rom));
    memcpy(rom + 16 * 2352 + 32, "PLAYSTATION", 11);
    put("any/disc one.bin", rom, sizeof(rom));
    const char *cue = "FILE \"disc one.bin\" BINARY\r\n TRACK 01 MODE2/2352\r\n";
    assert(!strcmp(core(put("any/disc one.cue", cue, strlen(cue))), "pcsx_rearmed"));
    memcpy(rom, "SEGADISCSYSTEM", 14);
    assert(!strcmp(core(put("any/cd.iso", rom, sizeof(rom))), "picodrive"));
    /* a disc's tracks are not listed next to its .cue */
    struct entry *l; char any[512]; snprintf(any, sizeof(any), "%s/any", dir);
    int n = rom_dir(any, &l);
    assert(n == 4);
    for (int i = 0; i < n; i++) assert(strcmp(l[i].name, "disc one.bin"));
    free(l);

    /* pad packets */
    uint8_t pkt[22] = {'X', 'P', 'A', 'D', 1 | 128, 0, 0, 0};
    struct pad p; int rep;
    assert(pad_parse(pkt, 20, &p, &rep) == -1 && pad_parse(pkt, 21, &p, &rep) == 0 && !rep);
    pkt[21] = 1; pkt[20] = 1 | 2;
    assert(pad_parse(pkt, 22, &p, &rep) == 1 && rep);
    uint16_t want = 1 << RETRO_DEVICE_ID_JOYPAD_B | 1 << RETRO_DEVICE_ID_JOYPAD_START | 1 << RETRO_DEVICE_ID_JOYPAD_UP | 1 << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    assert(pad_retro(&p, 1) == want);
    pkt[21] = 0x81;
    assert(!p.right_ok && pad_parse(pkt, 22, &p, &rep) == 1 && p.right_ok);
    pkt[21] = 2;
    assert(pad_parse(pkt, 22, &p, &rep) == -1);
    p = (struct pad){.lx = -30000};
    assert(pad_retro(&p, 1) == 1 << RETRO_DEVICE_ID_JOYPAD_LEFT && pad_retro(&p, 0) == 0);

    /* a second device of the same player adds to the first */
    struct pad one = {.buttons = 1, .hat = 1, .lx = 90}, two = {.buttons = 4, .hat = 2, .lx = -20000, .right_ok = 1}, sum = {0};
    pad_add(&sum, &one); pad_add(&sum, &two); pad_add(&sum, &(struct pad){0});
    assert(sum.buttons == 5 && sum.hat == 3 && sum.lx == -20000 && sum.right_ok);

    /* a tone in uneven pieces, 44100 -> 48000: right length, right pitch, no jumps */
    struct resampler r = {0};
    static int16_t in[44100 * 2]; static int32_t out[50000 * 2];
    for (int i = 0; i < 44100; i++) in[i * 2] = in[i * 2 + 1] = (int16_t)(20000 * sin(i * 2 * M_PI * 440 / 44100));
    size_t made = 0;
    for (int at = 0, k = 0; at < 44100; k++) {
        int len = 1 + k * 37 % 800; if (at + len > 44100) len = 44100 - at;
        made += resample(&r, in + at * 2, (size_t)len, 44100 / 48000.0, 65536, out + made * 2, 50000 - made);
        at += len;
    }
    assert(made >= 47998 && made <= 48002);
    int up = 0;
    for (size_t i = 1; i < made; i++) {
        int64_t a = out[i * 2 - 2], b = out[i * 2];
        up += a < 0 && b >= 0;
        assert(llabs(b - a) < 1200LL * 65536 && out[i * 2] == out[i * 2 + 1]);
    }
    assert(up >= 439 && up <= 441);
    char rm[600]; snprintf(rm, sizeof(rm), "rm -rf %s", dir); assert(!system(rm));
    puts("units: ok");
    return 0;
}
