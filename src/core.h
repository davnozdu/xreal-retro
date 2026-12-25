/* core.h - one libretro core at a time, loaded with dlopen. */
#ifndef XR_CORE_H
#define XR_CORE_H
#include <stddef.h>
#include <stdint.h>
#include "scale.h"

#define CORE_MAX_OPTS 160
struct core_opt { char key[64], name[96], value[64], *values; };   /* values: "a|b|c" */

struct core_hooks {
    void (*video)(const void *pixels, int w, int h, size_t pitch, enum pix_fmt fmt);   /* NULL = same picture */
    void (*audio)(const int16_t *stereo, size_t frames);
    int16_t (*input)(unsigned port, unsigned device, unsigned index, unsigned id);
    void (*message)(const char *text);
};

/* system_dir holds BIOS files, save_dir memory cards the core writes itself. */
int core_load(const char *so, const char *system_dir, const char *save_dir, const char *opt_file,
              const struct core_hooks *hooks);
int core_needs_path(void);
int core_blocks_extract(void);                      /* the core opens archives itself */
int core_game(const char *path, const void *data, size_t size);
void core_run(int show_video);                      /* show_video 0: the core may skip drawing */
void core_reset(void);
void core_unload(void);
double core_fps(void);
double core_rate(void);
float core_aspect(void);
int core_quit_asked(void);

int core_state_save(const char *path);
int core_state_copy(void **data, size_t *size);     /* 0 = *data is the caller's to free */
int core_state_load(const char *path);
int core_sram_load(const char *path);
/* The cartridge's memory if it changed since the last load or copy: 1 = *data is the caller's to free. */
int core_sram_copy(void **data, size_t *size);
void core_sram_unsaved(void);                       /* the copy was not written after all: offer it again */

int core_opts(struct core_opt **list);
void core_opt_step(struct core_opt *o, int dir);    /* next value, saved to opt_file */
#endif
