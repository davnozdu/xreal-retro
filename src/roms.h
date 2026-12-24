/* roms.h - which file belongs to which console, and how it gets into memory. */
#ifndef XR_ROMS_H
#define XR_ROMS_H
#include <stddef.h>
#include <stdint.h>

struct console { const char *core, *title, *exts, *folders; };

/* NULL = not a game. Looks into zip archives and, for .bin/.cue/.iso/.chd, into the file or at the folder name. */
const struct console *rom_console(const char *path);
/* By extension and folder name only, for listing a directory quickly. */
int rom_listed(const char *name);

struct rom { uint8_t *data; size_t size; char name[256]; };
/* Whole file, or the first game inside a zip. */
int rom_read(const char *path, struct rom *out);

struct entry { char name[256]; int dir; };
/* Folders first, then games, by name; hidden files are left out. Returns the count, *list is malloc'ed. */
int rom_dir(const char *dir, struct entry **list);
#endif
