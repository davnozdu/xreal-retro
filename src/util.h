#ifndef XR_UTIL_H
#define XR_UTIL_H
#include <stddef.h>
#include <stdint.h>
#define PATH_LEN 1024
int64_t now_us(void);
/* malloc'ed contents or NULL; one zero byte is appended. */
uint8_t *file_read(const char *path, size_t *size, size_t limit);
/* The glasses lose power whenever the cable is pulled: new file, fsync, rename. */
int file_write(const char *path, const void *data, size_t size);
void make_dirs(const char *path);
const char *ext_of(const char *path);          /* without the dot, "" if none */
void stem_of(const char *path, char *out, size_t cap);
#endif
