#include "core.h"
#include "util.h"

#include <dlfcn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "../third_party/libretro.h"
#include "../third_party/miniz.h"

static struct {
    void *lib;
    struct core_hooks hooks;
    char system_dir[PATH_LEN], save_dir[PATH_LEN], opt_file[PATH_LEN];
    struct retro_system_info info;
    struct retro_system_av_info av;
    enum pix_fmt fmt;
    int show, loaded, inited, quit, opts_changed;
    struct core_opt opts[CORE_MAX_OPTS];
    int nopts, logged;
    void *rom;                       /* cores may keep the pointer they were given */
    uint64_t sram_sum;
    int sram_unsaved;
    void (*init)(void), (*deinit)(void), (*run)(void), (*reset)(void), (*unload)(void);
    bool (*load)(const struct retro_game_info *);
    size_t (*state_size)(void);
    bool (*state_save)(void *, size_t), (*state_load)(const void *, size_t);
    void *(*mem)(unsigned);
    size_t (*mem_size)(unsigned);
} c;

/* What differs from the cores' own defaults, all for less load or better play on a pad. */
static const char *const preset[][2] = {
    {"fceumm_turbo_enable", "Both"},          /* X / Y are the turbo buttons of a Dendy pad */
    {"fceumm_sndquality", "Low"},
    {"picodrive_sound_rate", "44100"},
    {"picodrive_drc", "enabled"},
    {"gpsp_drc", "enabled"},
    {"gpsp_frameskip", "disabled"},
    {"pcsx_rearmed_drc", "enabled"},
    {"pcsx_rearmed_neon_enhancement_enable", "disabled"},
    {"pcsx_rearmed_spu_reverb", "disabled"},
    {"pcsx_rearmed_spu_interpolation", "off"},
};

static void core_log(enum retro_log_level level, const char *fmt, ...) {
    if (level < RETRO_LOG_WARN && !getenv("XR_VERBOSE")) return;
    if (c.logged > 200) return;                /* some repeat themselves every instruction */
    if (c.logged++ == 200) fmt = "(the core says more, not shown)\n";
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static int has_value(const char *values, const char *v) {
    size_t n = strlen(v);
    for (const char *p = values; p; p = strchr(p, '|') ? strchr(p, '|') + 1 : NULL)
        if (!strncmp(p, v, n) && (p[n] == '|' || p[n] == 0)) return 1;
    return 0;
}

static void opt_saved(struct core_opt *o) {
    char line[256];
    FILE *f = fopen(c.opt_file, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(line, o->key) && has_value(o->values, eq + 1)) snprintf(o->value, sizeof(o->value), "%s", eq + 1);
    }
    fclose(f);
}

static void set_variables(const struct retro_variable *v) {
    for (int i = 0; i < c.nopts; i++) free(c.opts[i].values);
    c.nopts = 0;
    for (; v && v->key && c.nopts < CORE_MAX_OPTS; v++) {
        const char *semi = v->value ? strchr(v->value, ';') : NULL;
        if (!semi) continue;
        struct core_opt *o = &c.opts[c.nopts];
        memset(o, 0, sizeof(*o));
        snprintf(o->key, sizeof(o->key), "%s", v->key);
        snprintf(o->name, sizeof(o->name), "%.*s", (int)(semi - v->value), v->value);
        semi++;
        while (*semi == ' ') semi++;
        if (!(o->values = strdup(semi))) continue;
        snprintf(o->value, sizeof(o->value), "%.*s", (int)strcspn(semi, "|"), semi);
        for (size_t p = 0; p < sizeof(preset) / sizeof(preset[0]); p++)
            if (!strcmp(o->key, preset[p][0]) && has_value(o->values, preset[p][1]))
                snprintf(o->value, sizeof(o->value), "%s", preset[p][1]);
        opt_saved(o);
        c.nopts++;
    }
}

int core_opts(struct core_opt **list) { *list = c.opts; return c.nopts; }

void core_opt_step(struct core_opt *o, int dir) {
    char list[4096], *all[128];
    int n = 0, at = 0;
    snprintf(list, sizeof(list), "%s", o->values);
    for (char *save = NULL, *t = strtok_r(list, "|", &save); t && n < 128; t = strtok_r(NULL, "|", &save)) {
        if (!strcmp(t, o->value)) at = n;
        all[n++] = t;
    }
    if (n < 2) return;
    snprintf(o->value, sizeof(o->value), "%s", all[(at + dir + n) % n]);
    c.opts_changed = 1;
    size_t cap = (size_t)c.nopts * 140 + 1, len = 0;
    char *text = malloc(cap);
    if (!text) return;
    for (int i = 0; i < c.nopts; i++)
        len += (size_t)snprintf(text + len, cap - len, "%s=%s\n", c.opts[i].key, c.opts[i].value);
    file_write(c.opt_file, text, len);
    free(text);
}

static bool environment(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_OVERSCAN: *(bool *)data = false; return true;
    case RETRO_ENVIRONMENT_SHUTDOWN: c.quit = 1; return true;
    case RETRO_ENVIRONMENT_SET_MESSAGE:
        c.hooks.message(((const struct retro_message *)data)->msg);
        return true;
    case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION: *(unsigned *)data = 1; return true;
    case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
        const struct retro_message_ext *m = data;
        if (m->target != RETRO_MESSAGE_TARGET_LOG) c.hooks.message(m->msg);
        return true;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)data = c.system_dir; return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *(const char **)data = c.save_dir; return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        enum retro_pixel_format f = *(const enum retro_pixel_format *)data;
        c.fmt = f == RETRO_PIXEL_FORMAT_XRGB8888 ? PIX_XRGB8888 : f == RETRO_PIXEL_FORMAT_RGB565 ? PIX_RGB565 : PIX_0RGB1555;
        return f <= RETRO_PIXEL_FORMAT_RGB565;
    }
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE: ((struct retro_log_callback *)data)->log = core_log; return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        v->value = NULL;
        for (int i = 0; v->key && i < c.nopts; i++) if (!strcmp(c.opts[i].key, v->key)) v->value = c.opts[i].value;
        return v->value != NULL;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = c.opts_changed;
        c.opts_changed = 0;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES: set_variables(data); return true;
    /* version 0: the cores describe their options in the oldest, simplest form */
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *(unsigned *)data = 0; return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE: *(unsigned *)data = RETRO_LANGUAGE_ENGLISH; return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: if (data) *(int *)data = c.show ? 3 : 2; return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        c.av.geometry.aspect_ratio = ((const struct retro_game_geometry *)data)->aspect_ratio;
        c.av.geometry.base_width = ((const struct retro_game_geometry *)data)->base_width;
        c.av.geometry.base_height = ((const struct retro_game_geometry *)data)->base_height;
        return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: c.av = *(const struct retro_system_av_info *)data; return true;
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL: return true;
    default: return false;
    }
}

static void cb_video(const void *p, unsigned w, unsigned h, size_t pitch) {
    if (c.show && p && w && h) c.hooks.video(p, (int)w, (int)h, pitch, c.fmt);
}
static size_t cb_audio(const int16_t *s, size_t n) { c.hooks.audio(s, n); return n; }
static void cb_sample(int16_t l, int16_t r) {
    static int16_t block[128];
    static int n;
    block[n++] = l;
    block[n++] = r;
    if (n == 128) { c.hooks.audio(block, 64); n = 0; }
}
static void cb_poll(void) {}
static int16_t cb_input(unsigned port, unsigned dev, unsigned index, unsigned id) {
    return c.hooks.input(port, dev & RETRO_DEVICE_MASK, index, id);
}

/* The package keeps the cores packed (5 MB instead of 26): name.so.gz, as "gzip -n" writes it.
 * Unpacked into memory, never onto the disk. */
static void *open_packed(const char *so) {
    char path[PATH_LEN + 80];
    size_t n, size = 0;
    snprintf(path, sizeof(path), "%s.gz", so);
    uint8_t *z = file_read(path, &n, 32u << 20), *image = NULL;
    static const uint8_t head[4] = {0x1f, 0x8b, 8, 0};
    if (z && n > 18 && !memcmp(z, head, 4)) image = tinfl_decompress_mem_to_heap(z + 10, n - 18, &size, 0);
    uint32_t want = z && n > 18 ? (uint32_t)z[n - 8] | (uint32_t)z[n - 7] << 8 | (uint32_t)z[n - 6] << 16 | (uint32_t)z[n - 5] << 24 : 0;
    free(z);
    if (image && (uint32_t)mz_crc32(MZ_CRC32_INIT, image, size) != want) { free(image); image = NULL; }
    if (!image) return NULL;
    void *lib = NULL;
#ifdef __linux__
    /* a new number each time: a library that stayed loaded must not be taken for this one by its name */
    static int number = 100;
    int fd = (int)syscall(SYS_memfd_create, "core", 1u /* MFD_CLOEXEC */), own = fd < 0 ? -1 : fcntl(fd, F_DUPFD_CLOEXEC, number);
    if (fd >= 0) close(fd);
    snprintf(path, sizeof(path), "/proc/self/fd/%d", own);
#else
    snprintf(path, sizeof(path), "/tmp/xreal-core-XXXXXX");
    int own = mkstemp(path);
#endif
    size_t done = 0;
    for (ssize_t w; own >= 0 && done < size && (w = write(own, image + done, size - done)) > 0;) done += (size_t)w;
    free(image);
    if (done == size) lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
#ifdef __linux__
    number = own + 1;
#else
    unlink(path);
#endif
    if (own >= 0) close(own);
    return lib;
}

int core_load(const char *so, const char *system_dir, const char *save_dir, const char *opt_file,
              const struct core_hooks *hooks) {
    memset(&c, 0, sizeof(c));
    c.hooks = *hooks;
    c.fmt = PIX_0RGB1555;
    c.show = 1;
    snprintf(c.system_dir, sizeof(c.system_dir), "%s", system_dir);
    snprintf(c.save_dir, sizeof(c.save_dir), "%s", save_dir);
    snprintf(c.opt_file, sizeof(c.opt_file), "%s", opt_file);
    c.lib = access(so, R_OK) ? open_packed(so) : dlopen(so, RTLD_NOW | RTLD_LOCAL);
    if (!c.lib) { const char *why = dlerror(); fprintf(stderr, "core: %s: %s\n", so, why ? why : "missing or damaged"); return -1; }
    int missing = 0;
#define SYM(field, name) do { *(void **)&c.field = dlsym(c.lib, name); missing |= !c.field; } while (0)
    void (*set_env)(retro_environment_t), (*set_video)(retro_video_refresh_t), (*set_audio)(retro_audio_sample_t),
         (*set_batch)(retro_audio_sample_batch_t), (*set_poll)(retro_input_poll_t), (*set_state)(retro_input_state_t),
         (*get_info)(struct retro_system_info *);
    struct { void **to; const char *name; } more[] = {
        {(void **)&set_env, "retro_set_environment"}, {(void **)&set_video, "retro_set_video_refresh"},
        {(void **)&set_audio, "retro_set_audio_sample"}, {(void **)&set_batch, "retro_set_audio_sample_batch"},
        {(void **)&set_poll, "retro_set_input_poll"}, {(void **)&set_state, "retro_set_input_state"},
        {(void **)&get_info, "retro_get_system_info"}};
    for (size_t i = 0; i < sizeof(more) / sizeof(more[0]); i++) missing |= !(*more[i].to = dlsym(c.lib, more[i].name));
    SYM(init, "retro_init"); SYM(deinit, "retro_deinit"); SYM(run, "retro_run"); SYM(reset, "retro_reset");
    SYM(load, "retro_load_game"); SYM(unload, "retro_unload_game"); SYM(state_size, "retro_serialize_size");
    SYM(state_save, "retro_serialize"); SYM(state_load, "retro_unserialize");
    SYM(mem, "retro_get_memory_data"); SYM(mem_size, "retro_get_memory_size");
#undef SYM
    if (missing) { fprintf(stderr, "core: %s is not a libretro core\n", so); core_unload(); return -1; }
    get_info(&c.info);
    set_env(environment);
    c.init();
    c.inited = 1;
    set_video(cb_video);
    set_audio(cb_sample);
    set_batch(cb_audio);
    set_poll(cb_poll);
    set_state(cb_input);
    return 0;
}

int core_needs_path(void) { return c.info.need_fullpath; }
int core_blocks_extract(void) { return c.info.block_extract; }

int core_game(const char *path, const void *data, size_t size) {
    struct retro_game_info g = {.path = path};
    if (!c.info.need_fullpath && data) {
        if (!(c.rom = malloc(size + 1))) return -1;
        memcpy(c.rom, data, size);
        g.data = c.rom;
        g.size = size;
    }
    if (!c.load(&g)) return -1;
    c.loaded = 1;
    void (*av)(struct retro_system_av_info *);
    void (*port)(unsigned, unsigned);
    *(void **)&av = dlsym(c.lib, "retro_get_system_av_info");
    *(void **)&port = dlsym(c.lib, "retro_set_controller_port_device");
    if (av) av(&c.av);
    if (port) { port(0, RETRO_DEVICE_JOYPAD); port(1, RETRO_DEVICE_JOYPAD); }
    return 0;
}

void core_run(int show_video) { c.show = show_video; c.run(); }
void core_reset(void) { c.reset(); }
double core_fps(void) { return c.av.timing.fps > 10 && c.av.timing.fps < 130 ? c.av.timing.fps : 60.0; }
double core_rate(void) { return c.av.timing.sample_rate > 1000 ? c.av.timing.sample_rate : 48000.0; }
int core_quit_asked(void) { return c.quit; }
float core_aspect(void) {
    if (c.av.geometry.aspect_ratio > 0.1f) return c.av.geometry.aspect_ratio;
    return c.av.geometry.base_height ? (float)c.av.geometry.base_width / (float)c.av.geometry.base_height : 4.0f / 3;
}

void core_unload(void) {
    if (c.loaded) c.unload();
    if (c.inited) c.deinit();
    if (c.lib) dlclose(c.lib);
    for (int i = 0; i < c.nopts; i++) free(c.opts[i].values);
    free(c.rom);
    memset(&c, 0, sizeof(c));
}

int core_state_copy(void **data, size_t *size) {
    *size = c.state_size();
    *data = *size ? calloc(1, *size) : NULL;
    if (*data && c.state_save(*data, *size)) return 0;
    free(*data);
    *data = NULL;
    return -1;
}

int core_state_save(const char *path) {
    void *b;
    size_t n;
    if (core_state_copy(&b, &n)) return -1;
    int rc = file_write(path, b, n);
    free(b);
    return rc;
}

int core_state_load(const char *path) {
    size_t n;
    uint8_t *b = file_read(path, &n, 64u << 20);
    int rc = b && c.state_load(b, n) ? 0 : -1;
    free(b);
    return rc;
}

int core_sram_load(const char *path) {
    size_t n = c.mem_size(RETRO_MEMORY_SAVE_RAM), got = 0;
    void *m = c.mem(RETRO_MEMORY_SAVE_RAM);
    if (!m || !n) return -1;
    uint8_t *b = file_read(path, &got, 16u << 20);
    if (b) memcpy(m, b, got < n ? got : n);
    free(b);
    c.sram_sum = line_sum(m, n);
    return b ? 0 : -1;
}

int core_sram_copy(void **data, size_t *size) {
    const void *m = c.mem(RETRO_MEMORY_SAVE_RAM);
    *size = c.mem_size(RETRO_MEMORY_SAVE_RAM);
    if (!m || !*size) return 0;
    uint64_t sum = line_sum(m, *size);
    if (sum == c.sram_sum && !c.sram_unsaved) return 0;
    if (!(*data = malloc(*size))) return 0;
    memcpy(*data, m, *size);
    c.sram_sum = sum;
    c.sram_unsaved = 0;
    return 1;
}

void core_sram_unsaved(void) { c.sram_unsaved = 1; }
