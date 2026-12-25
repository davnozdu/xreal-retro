/* A pulled cable must not bring back the memory of an older session. Argument: the fake core. */
#include "../src/core.h"
#include "../src/save.h"
#include "../src/util.h"
#include "../third_party/libretro.h"
#undef NDEBUG
#include <assert.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char sram[128], place[128];
static uint8_t *start(const char *so) {
    static const struct core_hooks none;
    assert(!core_load(so, "/tmp", "/tmp", "/nonexistent", &none) && !core_game("x", "x", 1));
    core_sram_load(sram);
    save_open(sram, place);
    core_state_load(place);
    void *lib = dlopen(so, RTLD_NOW);
    uint8_t *m = dlsym(lib, "fake_memory");
    dlclose(lib);
    return m;
}
static int on_disk(const char *path) {
    size_t n;
    uint8_t *b = file_read(path, &n, 1000);
    int v = b ? b[5] : -1;
    free(b);
    return v;
}
int main(int argc, char **argv) {
    char dir[] = "/tmp/xr-save-XXXXXX";
    assert(argc == 2 && mkdtemp(dir));
    snprintf(sram, sizeof(sram), "%s/g.srm", dir);
    snprintf(place, sizeof(place), "%s/g.auto", dir);
    uint8_t *m = start(argv[1]);
    m[5] = 1;
    save_all();                                     /* the pause menu */
    assert(on_disk(sram) == 1 && on_disk(place) == 1);
    m[5] = 2;                                       /* later the game itself saves ... */
    for (int i = 0; i < 70 && on_disk(sram) != 2; i++) { save_tick(); usleep(100000); }
    assert(on_disk(sram) == 2 && on_disk(place) == 2);
    core_unload();                                  /* ... and the cable is pulled: no save_all */
    m = start(argv[1]);
    assert(m[5] == 2);
    m[5] = 3;                                       /* a disk that refuses is asked again */
    char away[160];
    snprintf(away, sizeof(away), "%s.away", dir);
    assert(!rename(dir, away));
    save_all();
    assert(!rename(away, dir));
    save_all();
    assert(on_disk(sram) == 3 && on_disk(place) == 3);
    core_unload();
    unlink(sram); unlink(place); rmdir(dir);
    puts("save: ok");
    return 0;
}
