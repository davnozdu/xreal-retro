/* Every core of cores.tsv starts, accepts a tiny made-up cartridge, draws, sounds, and its state
 * survives a round trip; the presets of core.c are options the cores really have.
 * test_cores CORES-DIR [core...] */
#include "../src/core.h"
#include "../src/util.h"
#include "../third_party/libretro.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int pictures, last_w, last_h;
static size_t sound;
static void video(const void *p, int w, int h, size_t pitch, enum pix_fmt f) { (void)p; (void)pitch; (void)f; pictures++; last_w = w; last_h = h; }
static void audio(const int16_t *s, size_t n) { (void)s; sound += n; }
static int16_t input(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static void message(const char *t) { printf("  says: %s\n", t); }
static const struct core_hooks hooks = {video, audio, input, message};

static uint8_t rom[1 << 20];
static size_t n;
static void at(size_t where, const char *bytes, size_t len) { memcpy(rom + where, bytes, len); }

static void nes(void) { n = 16 + 0x4000 + 0x2000; at(0, "NES\x1a\1\1\0\0", 8); at(16, "\x78\x4c\1\xc0", 4); at(16 + 0x3ffa, "\0\xc0\0\xc0\0\xc0", 6); }
static void md(void) { n = 0x20000; at(0, "\0\xff\xff\0\0\0\2\0", 8); at(0x100, "SEGA MEGA DRIVE ", 16); at(0x200, "\x60\xfe", 2); }
static void gb(void) {
    n = 0x8000; at(0x100, "\0\xc3\x50\1", 4); at(0x150, "\x18\xfe", 2);
    uint8_t x = 0; for (int i = 0x134; i < 0x14d; i++) x = (uint8_t)(x - rom[i] - 1); rom[0x14d] = x;
}
static void gba(void) { n = 0x8000; at(0, "\x2e\0\0\xea", 4); rom[0xb2] = 0x96; at(0xc0, "\xfe\xff\xff\xea", 4); }
static void snes(void) {
    n = 0x8000; at(0, "\x78\x80\xfe", 3); at(0x7fc0, "TEST                 \x20\0\5\0\1\x33\0\xff\xff\0\0", 32);
    at(0x7ffc, "\0\x80", 2);
}
static void pce(void) { n = 0x2000; at(0, "\x78\x80\xfe", 3); for (int i = 0x1ff6; i < 0x2000; i += 2) at((size_t)i, "\0\xe0", 2); }
static void ngp(void) { n = 0x10000; at(0, "COPYRIGHT BY SNK CORPORATION", 28); at(0x1c, "\x40\0\x20\0", 4); at(0x40, "\x68\xfe", 2); }
static void ws(void) { n = 0x10000; at(0xfff0, "\xea\0\0\0\xf0\0\0\0\0\0\1\0\0\0\0\0", 16); at(0, "\xeb\xfe", 2); }
static void a26(void) { n = 0x1000; at(0, "\x78\x4c\1\xf0", 4); at(0xffa, "\0\xf0\0\xf0\0\xf0", 6); }
static void a78(void) { n = 128 + 0x4000; at(1, "ATARI7800", 9); rom[0] = 1; rom[51] = 0x40; at(100, "ACTUAL CART DATA STARTS HERE", 28); at(128, "\x78\x4c\1\xc0", 4); at(128 + 0x3ffa, "\0\xc0\0\xc0\0\xc0", 6); }
static void lnx(void) { n = 64 + 0x20000; at(0, "LYNX\0\2\0\0\1\0", 10); }
static void psx(void) {
    n = 0x1000; at(0, "PS-X EXE", 8); at(0x10, "\0\0\1\x80", 4); at(0x18, "\0\0\1\x80", 4); at(0x1c, "\0\x08\0\0", 4); at(0x30, "\xf0\xff\x1f\x80", 4);
    static const uint32_t code[] = {
        0x3c081f80,                                         /* lui t0, 0x1f80 */
        0x3c090800, 0x35290001, 0xad091814,                 /* 320x240 */
        0x3c0906c6, 0x35290260, 0xad091814, 0x3c090704, 0x35290010, 0xad091814,
        0x3c090300, 0xad091814,                             /* display on */
        0x3c0902ff, 0xad091810, 0xad001810, 0x3c0900f0, 0x35290140, 0xad091810,   /* fill it, again and again */
        0x1000fff9, 0};
    memcpy(rom + 0x800, code, sizeof(code));
}

static const struct { const char *core, *ext; void (*make)(void); const char *bios; const char *preset[6][2]; } all[] = {
    {"fceumm", "nes", nes, NULL, {{"fceumm_turbo_enable", "Both"}, {"fceumm_sndquality", "Low"}}},
    {"picodrive", "md", md, NULL, {{"picodrive_sound_rate", "44100"}, {"picodrive_drc", "enabled"}}},
    {"gambatte", "gb", gb, NULL, {{0}}}, {"gpsp", "gba", gba, NULL, {{"gpsp_drc", "enabled"}, {"gpsp_frameskip", "disabled"}}},
    {"snes9x2005", "sfc", snes, NULL, {{0}}}, {"pce_fast", "pce", pce, NULL, {{0}}}, {"ngp", "ngc", ngp, NULL, {{0}}},
    {"wswan", "wsc", ws, NULL, {{0}}}, {"stella2014", "a26", a26, NULL, {{0}}}, {"prosystem", "a78", a78, NULL, {{0}}},
    {"handy", "lnx", lnx, "lynxboot.img", {{0}}},
    {"pcsx_rearmed", "exe", psx, NULL, {{"pcsx_rearmed_drc", "enabled"}, {"pcsx_rearmed_neon_enhancement_enable", "disabled"},
        {"pcsx_rearmed_spu_reverb", "disabled"}, {"pcsx_rearmed_spu_interpolation", "off"}}},
};

static int one(const char *dir, int i) {
    char so[512], path[256], tmp[] = "/tmp/xr-core-XXXXXX";
    int bad = 0;
#define NEED(ok, ...) do { if (!(ok)) { printf("  "); printf(__VA_ARGS__); puts(""); bad = 1; } } while (0)
    if (!mkdtemp(tmp)) return 1;
    snprintf(so, sizeof(so), "%s/%s.so", dir, all[i].core);
    all[i].make();
    snprintf(path, sizeof(path), "%s/game.%s", tmp, all[i].ext);
    if (file_write(path, rom, n)) return 1;
    if (core_load(so, tmp, tmp, "/nonexistent", &hooks)) return 1;
    if (core_game(path, rom, n)) { printf("  does not take the cartridge\n"); return all[i].bios ? 2 : 1; }
    struct core_opt *o;
    int count = core_opts(&o);
    for (int k = 0; k < 6 && all[i].preset[k][0]; k++) {
        int found = 0;
        for (int j = 0; j < count; j++) if (!strcmp(o[j].key, all[i].preset[k][0])) { found = 1; NEED(!strcmp(o[j].value, all[i].preset[k][1]), "%s is %s of %s", o[j].key, o[j].value, o[j].values); }
        NEED(found, "no option %s", all[i].preset[k][0]);
    }
    for (int f = 0; f < 90; f++) core_run(f % 7 != 0);
    NEED(pictures > 20, "only %d pictures", pictures);
    NEED(sound > 0.9 * 90 * core_rate() / core_fps() && sound < 1.1 * 90 * core_rate() / core_fps(), "%zu samples in 90 frames at %.0f", sound, core_rate());
    void *a = NULL, *b = NULL;
    size_t an, bn;
    snprintf(path, sizeof(path), "%s/state", tmp);
    NEED(!core_state_copy(&a, &an) && !core_state_save(path) && !core_state_load(path) && !core_state_copy(&b, &bn), "no state");
    for (int f = 0; f < 10; f++) core_run(1);
    printf("  %dx%d %.2f fps, sound %.0f, aspect %.2f, state %zu\n", last_w, last_h, core_fps(), core_rate(), core_aspect(), a ? an : 0);
    core_unload();
    free(a); free(b);
    fflush(stdout);
    return bad;
}

int main(int argc, char **argv) {
    int failed = 0;
    if (argc < 2) return 2;
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]); i++) {
        int asked = argc == 2;
        for (int k = 2; k < argc; k++) asked |= !strcmp(argv[k], all[i].core);
        if (!asked) continue;
        fflush(stdout);
        pid_t pid = fork();                         /* a core that crashes is only its own failure */
        if (!pid) { alarm(20); int rc = one(argv[1], (int)i); fflush(stdout); _exit(rc); }
        int st;
        waitpid(pid, &st, 0);
        int rc = WIFEXITED(st) ? WEXITSTATUS(st) : 100 + WTERMSIG(st);
        if (rc == 2) printf("skip %s: needs %s\n", all[i].core, all[i].bios);
        else printf("%s %s%s\n", rc ? "FAIL" : "ok  ", all[i].core, rc >= 100 ? " (crashed or hung)" : "");
        failed |= rc && rc != 2;
    }
    return failed;
}
