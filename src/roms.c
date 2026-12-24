#include "roms.h"
#include "util.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "../third_party/miniz.h"

#define ROM_LIMIT (64u << 20)

static const struct console consoles[] = {
    {"fceumm", "Dendy / NES", "nes fds unf unif", "dendy nes famicom fds nintendoentertainmentsystem Денди денди"},
    {"picodrive", "Sega", "md gen smd sms gg sg sc 32x pco 68k sgd", "sega md genesis megadrive megacd segacd mcd sms gg mastersystem gamegear 32x Сега сега"},
    {"snes9x2005", "Super Nintendo", "sfc smc swc fig", "snes sfc superfamicom supernintendo"},
    {"gpsp", "Game Boy Advance", "gba agb", "gba gameboyadvance"},
    {"gambatte", "Game Boy", "gb gbc dmg sgb", "gb gbc gameboy"},
    {"pce_fast", "PC Engine", "pce", "pce pcengine tg16 turbografx"},
    {"ngp", "Neo Geo Pocket", "ngp ngc npc", "ngp ngpc"},
    {"wswan", "WonderSwan", "ws wsc pc2", "ws wsc wonderswan"},
    {"stella2014", "Atari 2600", "a26", "atari2600 2600 atari"},
    {"prosystem", "Atari 7800", "a78", "atari7800 7800"},
    {"handy", "Atari Lynx", "lnx", "lynx"},
    {"pcsx_rearmed", "PlayStation", "pbp exe", "ps1 psx playstation"},
};
#define NCONSOLES (sizeof(consoles) / sizeof(consoles[0]))
static const char shared[] = "bin cue iso chd m3u zip";   /* more than one console uses these */

static int word_in(const char *words, const char *w, size_t n) {
    if (!n) return 0;
    for (const char *p = words; *p;) {
        size_t len = strcspn(p, " ");
        if (len == n && !strncasecmp(p, w, n)) return 1;
        p += len + (p[len] == ' ');
    }
    return 0;
}

static const struct console *by_ext(const char *path) {
    const char *e = ext_of(path);
    for (size_t i = 0; i < NCONSOLES; i++) if (word_in(consoles[i].exts, e, strlen(e))) return &consoles[i];
    return NULL;
}

/* "Mega Drive", "mega-drive (hacks)" and "megadrive" are one name; short names must match whole. */
static int folder_is(const char *names, const char *folder, size_t n) {
    char f[256], w[64];
    size_t len = 0;
    for (size_t i = 0; i < n && len < sizeof(f) - 1; i++) {
        unsigned char c = (unsigned char)folder[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) f[len++] = (char)c;
    }
    f[len] = 0;
    for (const char *p = names; *p; p += strspn(p, " ")) {
        size_t k = strcspn(p, " ");
        snprintf(w, sizeof(w), "%.*s", (int)k, p);
        if (!strcmp(f, w) || (k >= 7 && strstr(f, w))) return 1;
        p += k;
    }
    return 0;
}

/* The nearest folder with a console's name wins: roms/Sega/Hacks/game.bin */
static const struct console *by_folder(const char *path) {
    const char *end = strrchr(path, '/');
    while (end && end > path) {
        const char *start = end;
        while (start > path && start[-1] != '/') start--;
        for (size_t i = 0; i < NCONSOLES; i++) if (folder_is(consoles[i].folders, start, (size_t)(end - start))) return &consoles[i];
        end = start > path ? start - 1 : NULL;
    }
    return NULL;
}

static const struct console *console_of(const char *core) {
    for (size_t i = 0; i < NCONSOLES; i++) if (!strcmp(consoles[i].core, core)) return &consoles[i];
    return NULL;
}

static const struct console *by_header(const uint8_t *d, size_t n) {
    if (n >= 16 && !memcmp(d, "NES\x1a", 4)) return console_of("fceumm");
    if (n >= 0x110 && !memcmp(d + 0x100, "SEGA", 4)) return console_of("picodrive");
    if (n >= 0x110 && !memcmp(d + 0x101, "SEGA", 4)) return console_of("picodrive");
    if (n >= 64 && (!memcmp(d, "SEGADISCSYSTEM", 14) || !memcmp(d + 16, "SEGADISCSYSTEM", 14))) return console_of("picodrive");
    for (size_t at = 16 * 2048 + 8; at <= 16 * 2352 + 32; at = at == 16 * 2048 + 8 ? 16 * 2352 + 24 : at + 8)
        if (n >= at + 11 && !memcmp(d + at, "PLAYSTATION", 11)) return console_of("pcsx_rearmed");
    return NULL;
}

static size_t head(const char *path, uint8_t *d, size_t cap) {
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(d, 1, cap, f) : 0;
    if (f) fclose(f);
    return n;
}

/* The first file a .cue or .m3u names. */
static int referenced(const char *path, char *out, size_t cap) {
    size_t n;
    char *text = (char *)file_read(path, &n, 1u << 20), name[512] = "";
    if (!text) return -1;
    if (!strcasecmp(ext_of(path), "cue")) {
        char *q = strstr(text, "FILE"), *a = q ? strchr(q, '"') : NULL, *b = a ? strchr(a + 1, '"') : NULL;
        if (b) snprintf(name, sizeof(name), "%.*s", (int)(b - a - 1), a + 1);
        else if (q) sscanf(q + 4, "%511s", name);
    } else {
        for (char *save = NULL, *l = strtok_r(text, "\r\n", &save); l; l = strtok_r(NULL, "\r\n", &save))
            if (*l != '#') { snprintf(name, sizeof(name), "%s", l); break; }
    }
    free(text);
    const char *slash = strrchr(path, '/');
    if (!name[0]) return -1;
    if (name[0] == '/' || !slash) snprintf(out, cap, "%s", name);
    else snprintf(out, cap, "%.*s/%s", (int)(slash - path), path, name);
    return 0;
}

/* Index of the game inside an archive: a known extension, otherwise a lone .bin; -1 if none. */
static int zip_game(mz_zip_archive *z, char *name, size_t cap) {
    int bin = -1;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(z); i++) {
        mz_zip_archive_file_stat st;
        if (mz_zip_reader_is_file_a_directory(z, i) || !mz_zip_reader_file_stat(z, i, &st)) continue;
        if (st.m_uncomp_size > ROM_LIMIT || !st.m_uncomp_size) continue;
        if (by_ext(st.m_filename)) { snprintf(name, cap, "%s", st.m_filename); return (int)i; }
        if (bin < 0 && !strcasecmp(ext_of(st.m_filename), "bin")) { bin = (int)i; snprintf(name, cap, "%s", st.m_filename); }
    }
    return bin;
}

int rom_read(const char *path, struct rom *out) {
    memset(out, 0, sizeof(*out));
    if (strcasecmp(ext_of(path), "zip")) {
        const char *slash = strrchr(path, '/');
        snprintf(out->name, sizeof(out->name), "%s", slash ? slash + 1 : path);
        return (out->data = file_read(path, &out->size, ROM_LIMIT)) ? 0 : -1;
    }
    mz_zip_archive z;
    char name[512];
    memset(&z, 0, sizeof(z));
    if (!mz_zip_reader_init_file(&z, path, 0)) return -1;
    int i = zip_game(&z, name, sizeof(name));
    if (i >= 0) out->data = mz_zip_reader_extract_to_heap(&z, (mz_uint)i, &out->size, 0);
    mz_zip_reader_end(&z);
    if (!out->data) return -1;
    const char *slash = strrchr(name, '/');
    snprintf(out->name, sizeof(out->name), "%s", slash ? slash + 1 : name);
    return 0;
}

const struct console *rom_console(const char *path) {
    const struct console *found = by_ext(path);
    const char *e = ext_of(path);
    if (found) return found;
    if (!word_in(shared, e, strlen(e))) return NULL;
    if (!strcasecmp(e, "zip")) {
        struct rom r;
        if (rom_read(path, &r)) return NULL;
        if (!(found = by_ext(r.name))) found = by_header(r.data, r.size);
        free(r.data);
        return found ? found : by_folder(path);
    }
    char target[PATH_LEN], next[PATH_LEN];
    snprintf(target, sizeof(target), "%s", path);
    for (int i = 0; i < 2 && (!strcasecmp(ext_of(target), "cue") || !strcasecmp(ext_of(target), "m3u")); i++) {
        if (referenced(target, next, sizeof(next))) break;
        snprintf(target, sizeof(target), "%s", next);
    }
    static uint8_t d[17 * 2352];
    found = by_header(d, head(target, d, sizeof(d)));
    if (found) return found;
    if ((found = by_folder(path))) return found;
    /* discs whose first track is sound, and packed images: the likeliest console */
    if (!strcasecmp(e, "bin")) return NULL;
    return console_of("pcsx_rearmed");
}

int rom_listed(const char *name) {
    const char *e = ext_of(name);
    return by_ext(name) || word_in(shared, e, strlen(e));
}

static int compare(const void *a, const void *b) {
    const struct entry *x = a, *y = b;
    return x->dir != y->dir ? y->dir - x->dir : strcasecmp(x->name, y->name);
}

int rom_dir(const char *dir, struct entry **list) {
    DIR *d = opendir(dir);
    int n = 0, cap = 0;
    *list = NULL;
    if (!d) return 0;
    for (struct dirent *de; (de = readdir(d));) {
        char p[PATH_LEN + 256];
        struct stat st;
        if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof((*list)->name)) continue;
        snprintf(p, sizeof(p), "%s/%s", dir, de->d_name);
        if (stat(p, &st)) continue;
        int is_dir = S_ISDIR(st.st_mode);
        if (!is_dir && !rom_listed(de->d_name)) continue;
        if (n == cap) {
            struct entry *more = realloc(*list, (size_t)(cap = cap ? cap * 2 : 64) * sizeof(**list));
            if (!more) break;
            *list = more;
        }
        snprintf((*list)[n].name, sizeof((*list)[n].name), "%s", de->d_name);
        (*list)[n++].dir = is_dir;
    }
    closedir(d);
    /* the tracks of a disc are not games of their own */
    int kept = 0, cue = 0;
    for (int i = 0; i < n; i++) cue |= !strcasecmp(ext_of((*list)[i].name), "cue");
    for (int i = 0; i < n; i++) {
        if (cue && !(*list)[i].dir && !strcasecmp(ext_of((*list)[i].name), "bin")) {
            char stem[256];
            int track = 0;
            for (int k = 0; k < n && !track; k++) {
                if (strcasecmp(ext_of((*list)[k].name), "cue")) continue;
                stem_of((*list)[k].name, stem, sizeof(stem));
                track = !strncmp((*list)[i].name, stem, strlen(stem));
            }
            if (track) continue;
        }
        (*list)[kept++] = (*list)[i];
    }
    if (kept) qsort(*list, (size_t)kept, sizeof(**list), compare);
    return kept;
}
