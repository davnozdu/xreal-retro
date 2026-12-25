#include "save.h"
#include "core.h"
#include "util.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define EVERY_US 5000000
#define RARELY_US 20000000

/* The place contains the cartridge's memory too and is loaded over it at the next start. So a
 * place older than the cartridge file must never stay: it would bring the old memory back. That
 * is why both are always written together, the place first. */
static struct {
    char sram[PATH_LEN * 2], place[PATH_LEN * 2];
    void *mem, *state;
    size_t mem_size, state_size;
    int64_t next, gap;
    pthread_t thread;
    int running, done, bad;
} s;

static void *write_both(void *arg) {
    (void)arg;
    int stale = s.state ? file_write(s.place, s.state, s.state_size) : -1;
    if (stale) unlink(s.place);
    s.bad = s.mem && file_write(s.sram, s.mem, s.mem_size);
    free(s.mem);
    free(s.state);
    s.mem = s.state = NULL;
    __atomic_store_n(&s.done, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void finish(void) {
    if (s.running) pthread_join(s.thread, NULL);
    s.running = s.done = 0;
    if (s.bad) core_sram_unsaved();
    s.bad = 0;
}

static void start(void) {
    s.running = pthread_create(&s.thread, NULL, write_both, NULL) == 0;
    if (!s.running) { write_both(NULL); finish(); }
}

void save_open(const char *sram, const char *place) {
    snprintf(s.sram, sizeof(s.sram), "%s", sram);
    snprintf(s.place, sizeof(s.place), "%s", place);
    s.gap = EVERY_US;
    s.next = now_us() + s.gap;
}

void save_tick(void) {
    if (s.running && !__atomic_load_n(&s.done, __ATOMIC_ACQUIRE)) return;
    if (s.running) finish();
    int64_t now = now_us();
    if (now < s.next) return;
    int changed = core_sram_copy(&s.mem, &s.mem_size);
    /* some games use this memory all the time: spare the flash */
    s.gap = !changed ? EVERY_US : s.gap * 2 > RARELY_US ? RARELY_US : s.gap * 2;
    s.next = now + s.gap;
    if (!changed) return;
    core_state_copy(&s.state, &s.state_size);
    start();
}

void save_now(void) {
    finish();
    core_sram_copy(&s.mem, &s.mem_size);
    core_state_copy(&s.state, &s.state_size);
    start();
}

void save_all(void) {
    save_now();
    finish();
}
