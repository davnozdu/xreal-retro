/* xreal-retro - old consoles on the XREAL One Pro itself.
 *
 *   xreal-retro [--roms DIR] [--data DIR] [--cores DIR] [game]
 *   xreal-retro --headless [--frames N] [--dump out.ppm] [--press MASK] game    tests and measuring
 */
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "../third_party/libretro.h"
#include "audio.h"
#include "core.h"
#include "cpu.h"
#include "input.h"
#include "roms.h"
#include "save.h"
#include "ui.h"
#include "util.h"
#include "video.h"

#define BG 0
#define TEXT RGB(225, 225, 225)
#define DIM RGB(130, 130, 140)
#define MARK RGB(28, 62, 110)
#define HEAD RGB(255, 190, 80)

static char dir_roms[PATH_LEN] = "/media_data/roms", dir_data[PATH_LEN] = "/usrdata/opt/var/retro",
            dir_cores[PATH_LEN] = "/usrdata/opt/packages/retro/cores";
static int headless;
static volatile sig_atomic_t quit;
static void on_signal(int s) { (void)s; quit = 1; }

/* ---- settings ---- */

static struct { int volume, show_fps; char last[PATH_LEN]; } conf = {.volume = 70};
static struct { char core[32]; struct view view; } views[24];
static int nviews;
static struct view *view;               /* of the running console */

static struct view *view_of(const char *core) {
    for (int i = 0; i < nviews; i++) if (!strcmp(views[i].core, core)) return &views[i].view;
    if (nviews == 24) return &views[23].view;
    /* about two thirds of the height: old games were made for small screens. In half steps. */
    static const struct { const char *core; int size; } hand[] = {
        {"gambatte", 10}, {"gpsp", 9}, {"ngp", 9}, {"wswan", 10}, {"handy", 14}};
    snprintf(views[nviews].core, sizeof(views[0].core), "%s", core);
    views[nviews].view = (struct view){.size = 6};
    for (size_t i = 0; i < sizeof(hand) / sizeof(hand[0]); i++) if (!strcmp(core, hand[i].core)) views[nviews].view.size = hand[i].size;
    return &views[nviews++].view;
}

static void conf_load(void) {
    char p[PATH_LEN + 16], line[PATH_LEN + 32], core[32];
    snprintf(p, sizeof(p), "%s/retro.conf", dir_data);
    FILE *f = fopen(p, "r");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        struct view w;
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "volume=", 7)) conf.volume = atoi(line + 7);
        if (!strncmp(line, "fps=", 4)) conf.show_fps = atoi(line + 4);
        if (!strncmp(line, "last=", 5)) snprintf(conf.last, sizeof(conf.last), "%s", line + 5);
        if (sscanf(line, "view_%31[^=]=%d %d %d", core, &w.size, &w.shape, &w.soft) == 4) {
            if (w.size < 0 || w.size > 40) w.size = 0;
            if (w.shape < 0 || w.shape >= SHAPES) w.shape = 0;
            w.soft = !!w.soft;
            *view_of(core) = w;
        }
    }
    fclose(f);
    if (conf.volume < 0 || conf.volume > 100) conf.volume = 70;
}

static void conf_save(void) {
    char p[PATH_LEN + 16], t[PATH_LEN + 2048];
    if (headless) return;
    int n = snprintf(t, sizeof(t), "volume=%d\nfps=%d\nlast=%s\n", conf.volume, conf.show_fps, conf.last);
    for (int i = 0; i < nviews; i++)
        n += snprintf(t + n, sizeof(t) - (size_t)n, "view_%s=%d %d %d\n", views[i].core, views[i].view.size, views[i].view.shape, views[i].view.soft);
    snprintf(p, sizeof(p), "%s/retro.conf", dir_data);
    static char written[sizeof(t)];             /* a write waits for the disk: only when needed */
    if (!strcmp(written, t)) return;
    if (!file_write(p, t, (size_t)n)) memcpy(written, t, (size_t)n + 1);
}

/* ---- screens ---- */

static void ui_show(void) {
    static const struct view full = {0, SHAPE_WIDE, 0};
    video_view(&full);
    video_show(ui, UI_W, UI_H, UI_W * 2, PIX_RGB565, 16.0f / 9, NULL);
}

static void nap(int ms) { usleep((useconds_t)ms * 1000); }

static void header(const char *title, const char *hint) {
    ui_clear(BG);
    ui_text(24, 12, title, HEAD, 74);
    ui_box(24, 32, UI_W - 48, 1, DIM);
    ui_text(24, UI_H - 24, hint, DIM, 74);
}

static void notice(const char *title, const char *text) {
    header(title, "OK или назад");
    char line[256];
    int y = 60;
    while (*text) {
        size_t n = strcspn(text, "\n");
        snprintf(line, sizeof(line), "%.*s", (int)n, text);
        ui_text(24, y, line, TEXT, 74);
        y += 22;
        text += n + (text[n] == '\n');
    }
    ui_show();
    if (headless) return;
    input_forget();
    while (!quit) {
        input_poll();
        enum nav n = input_nav(0);
        if (n == NAV_OK || n == NAV_BACK) break;
        nap(15);
    }
}

struct row { char name[256], value[96]; };
enum { ROWS = 12 };

static void draw_rows(const char *title, const char *hint, struct row *(*get)(int), int count, int at) {
    header(title, hint);
    int top = at - ROWS / 2;
    if (top > count - ROWS) top = count - ROWS;
    if (top < 0) top = 0;
    for (int i = top; i < count && i < top + ROWS; i++) {
        struct row *r = get(i);
        int y = 44 + (i - top) * 24, value = ui_len(r->value);
        if (i == at) ui_box(16, y - 2, UI_W - 32, 22, MARK);
        ui_text(24, y, r->name, TEXT, value ? 70 - value : 73);
        ui_text(UI_W - 24 - value * 8, y, r->value, HEAD, 40);
    }
    if (count > ROWS) ui_box(UI_W - 8, 44 + 288 * top / count, 3, 288 * ROWS / count, DIM);
    ui_show();
}

/* ---- the running game ---- */

static struct {
    const struct console *console;
    char title[256], state[PATH_LEN * 2];
    char message[64];
    int64_t message_until;
    double fps, busy;
    int frames, lines;
    uint16_t stale[MAX_PADS];           /* buttons held since a menu: not for the game until released */
    uint16_t press;                     /* --press */
} game;

static void say(const char *text) {
    snprintf(game.message, sizeof(game.message), "%s", text);
    game.message_until = now_us() + 2000000;
}

static const char *label(void) {
    static char l[64];
    if (now_us() < game.message_until) return game.message;
    if (!conf.show_fps) return NULL;
    snprintf(l, sizeof(l), "%.0f/%.0f %.0f%% %d", game.fps, core_fps(), game.busy * 100, cpu_mhz());
    return l;
}

static void on_video(const void *p, int w, int h, size_t pitch, enum pix_fmt f) {
    game.lines = h;
    video_show(p, w, h, pitch, f, core_aspect(), headless ? NULL : label());
}

static int16_t on_input(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (port >= MAX_PADS) return 0;
    const struct pad *p = input_pad((int)port);
    if (device == RETRO_DEVICE_JOYPAD) {
        uint16_t bits = (pad_retro(p, 1) & ~game.stale[port]) | (port == 0 ? game.press : 0);
        return (int16_t)(id == RETRO_DEVICE_ID_JOYPAD_MASK ? bits : id < 16 ? bits >> id & 1 : 0);
    }
    if (device == RETRO_DEVICE_ANALOG && index < 2)
        return index == RETRO_DEVICE_INDEX_ANALOG_LEFT ? (id ? p->ly : p->lx) : (id ? p->ry : p->rx);
    return 0;
}

static void volume(int step) {
    char t[32];
    conf.volume += step;
    if (conf.volume < 0) conf.volume = 0;
    if (conf.volume > 100) conf.volume = 100;
    audio_volume(conf.volume);
    snprintf(t, sizeof(t), "Звук %d%%", conf.volume);
    say(t);
}

static void size_text(char *out, size_t cap, int lines) {
    int dw, dh;
    view_size(view, lines * 4 / 3, lines, 4.0f / 3, &dw, &dh);
    if (view->size == 0 || dh >= PANEL_H - 1) snprintf(out, cap, "весь экран");
    else snprintf(out, cap, "x%d%s, %d строк", view->size / 2, view->size & 1 ? ".5" : "", dh);
}

static int lines_now(void) { return game.lines ? game.lines : 224; }

/* ... x2.5, x3, x3.5 ... whole screen, and stops at both ends */
static void size_step(int dir) {
    int max = view_max(lines_now());
    int s = view->size == 0 || view->size > max ? max + 1 : view->size;
    s += dir;
    if (s < 2) s = 2;
    view->size = s > max ? 0 : s;
}

/* The size is chosen on the game's own picture. */
static void size_screen(void) {
    char t[64];
    input_forget();
    for (int redraw = 1; !quit;) {
        if (redraw) {
            size_text(t, sizeof(t), lines_now());
            video_view(view);
            video_again(t);
            redraw = 0;
        }
        input_poll();
        enum nav n = input_nav(0);
        if (n == NAV_OK || n == NAV_BACK || n == NAV_MENU) return;
        if (n == NAV_RIGHT || n == NAV_UP) { size_step(1); redraw = 1; }
        if (n == NAV_LEFT || n == NAV_DOWN) { size_step(-1); redraw = 1; }
        nap(10);
    }
}

static struct row *option_row(int i) {
    static struct row r;
    struct core_opt *o;
    core_opts(&o);
    snprintf(r.name, sizeof(r.name), "%s", o[i].name);
    snprintf(r.value, sizeof(r.value), "%s", o[i].value);
    return &r;
}

static void options_menu(void) {
    struct core_opt *o;
    int count = core_opts(&o), at = 0;
    if (!count) return;
    input_forget();
    for (int redraw = 1; !quit;) {
        if (redraw) draw_rows("Настройки ядра", "влево/вправо или OK - изменить   назад - готово", option_row, count, at);
        redraw = 1;
        input_poll();
        switch (input_nav(0)) {
        case NAV_UP: at = (at + count - 1) % count; break;
        case NAV_DOWN: at = (at + 1) % count; break;
        case NAV_LEFT: core_opt_step(&o[at], -1); break;
        case NAV_RIGHT: case NAV_OK: core_opt_step(&o[at], 1); break;
        case NAV_BACK: case NAV_MENU: return;
        default: redraw = 0; nap(15);
        }
    }
}

enum item { I_RESUME, I_SIZE, I_SHAPE, I_SOFT, I_VOLUME, I_SAVE, I_LOAD, I_RESET, I_OPTIONS, I_FPS, I_LEAVE, ITEMS };

static struct row *pause_row(int i) {
    static const char *const names[ITEMS] = {"Продолжить", "Размер экрана", "Пропорции", "Сглаживание", "Громкость",
        "Сохранить состояние", "Загрузить состояние", "Начать игру заново", "Настройки ядра", "Показывать скорость", "Выйти к списку игр"};
    static const char *const shapes[SHAPES] = {"как на телевизоре", "квадратные пиксели", "на всю ширину"};
    static struct row r;
    snprintf(r.name, sizeof(r.name), "%s", names[i]);
    r.value[0] = 0;
    if (i == I_SIZE) size_text(r.value, sizeof(r.value), lines_now());
    if (i == I_SHAPE) snprintf(r.value, sizeof(r.value), "%s", shapes[view->shape]);
    if (i == I_SOFT) snprintf(r.value, sizeof(r.value), "%s", view->soft ? "мягко" : "чёткие пиксели");
    if (i == I_VOLUME) snprintf(r.value, sizeof(r.value), "%d%%", conf.volume);
    if (i == I_FPS) snprintf(r.value, sizeof(r.value), "%s", conf.show_fps ? "да" : "нет");
    return &r;
}

/* 1 = leave the game */
static int pause_menu(void) {
    int at = 0, leave = 0;
    input_forget();
    for (int redraw = 1; !quit && !leave;) {
        if (redraw) draw_rows(game.title, "OK - выбрать   влево/вправо - изменить   назад - в игру", pause_row, ITEMS, at);
        redraw = 1;
        input_poll();
        enum nav n = input_nav(0);
        int step = n == NAV_LEFT ? -1 : n == NAV_RIGHT ? 1 : 0;
        if (n == NAV_UP) at = (at + ITEMS - 1) % ITEMS;
        else if (n == NAV_DOWN) at = (at + 1) % ITEMS;
        else if (n == NAV_BACK || n == NAV_MENU) break;
        else if (step || n == NAV_OK) {
            int d = step ? step : 1;
            if (at == I_SIZE) { if (step) size_step(step); else size_screen(); }
            else if (at == I_SHAPE) view->shape = (view->shape + d + SHAPES) % SHAPES;
            else if (at == I_SOFT) view->soft = !view->soft;
            else if (at == I_VOLUME) volume(d * 5);
            else if (at == I_FPS) conf.show_fps = !conf.show_fps;
            else if (!step) {
                if (at == I_RESUME) break;
                if (at == I_SAVE) { say(core_state_save(game.state) ? "Не сохранилось" : "Сохранено"); break; }
                if (at == I_LOAD) { say(core_state_load(game.state) ? "Нет сохранения" : "Загружено"); break; }
                if (at == I_RESET) { core_reset(); break; }
                if (at == I_OPTIONS) options_menu();
                if (at == I_LEAVE) leave = 1;
            }
        } else { redraw = 0; nap(15); }
    }
    conf_save();
    video_view(view);
    input_forget();
    return leave;
}

static void keep_progress(void) { if (!headless) save_all(); }
static void only_new_presses(void) { memset(game.stale, 0xff, sizeof(game.stale)); }

static void sleep_until(int64_t t) {
#ifdef __linux__
    struct timespec ts = {.tv_sec = t / 1000000, .tv_nsec = t % 1000000 * 1000};
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) && !quit) {}
#else
    int64_t left = t - now_us();
    if (left > 0) usleep((useconds_t)left);
#endif
}

static void play(int frames) {
    int64_t due = now_us(), second = due;
    int skipped = 0, shown = 0;
    double rate = core_rate();
    only_new_presses();
    if (!headless) cpu_game(1);
    while (!quit && !core_quit_asked() && (!frames || game.frames < frames)) {
        input_poll();
        enum nav n = input_nav(1);
        int menu = n == NAV_MENU;
        if (n == NAV_VOL_UP || n == NAV_VOL_DOWN) volume(n == NAV_VOL_UP ? 5 : -5);
        if (menu || !input_worn()) {
            audio_pause();
            save_now();
            cpu_game(0);
            while (!menu && !input_worn() && !quit) nap(200);
            if (menu && pause_menu()) break;
            cpu_game(1);
            only_new_presses();
            due = second = now_us();
            shown = game.frames = 0;
        }
        for (int k = 0; k < MAX_PADS; k++) game.stale[k] &= pad_retro(input_pad(k), 1);
        int64_t start = now_us();
        int late = !headless && start - due > 4000 && skipped < 3;     /* behind: draw this one not */
        skipped = late ? skipped + 1 : 0;
        core_run(!late);
        if (core_rate() != rate) audio_rate(rate = core_rate());
        audio_flush();
        game.frames++;
        shown += !late;
        int64_t end = now_us(), period = (int64_t)(1e6 / core_fps());
        double busy = (double)(end - start) / (double)period;
        game.busy += (busy - game.busy) * 0.05;
        due += period;
        if (headless) continue;
        cpu_load(busy);
        if (end - due > 200000) due = end;                             /* a hiccup is not caught up */
        else if (due > end) sleep_until(due);
        if (end - second >= 1000000) { game.fps = shown * 1e6 / (double)(end - second); second = end; shown = 0; }
        save_tick();                                                   /* a pulled cable is a power cut */
    }
    cpu_game(0);
    audio_pause();
    keep_progress();
    conf_save();
}

static int run_game(const char *path, int frames) {
    const struct console *con = rom_console(path);
    char so[PATH_LEN + 64], save[PATH_LEN + 64], sram[PATH_LEN * 2], place[PATH_LEN * 2], bios[PATH_LEN + 16], opt[PATH_LEN + 64], stem[256];
    struct rom rom = {0};
    if (!con) { notice("Не получилось", "Не удалось понять, для какой приставки этот файл.\nПоложите его в папку с её именем: sega, nes, ps1..."); return -1; }
    memset(&game, 0, offsetof(__typeof__(game), press));
    game.console = con;
    view = view_of(con->core);
    stem_of(path, stem, sizeof(stem));
    snprintf(game.title, sizeof(game.title), "%s - %s", con->title, stem);
    snprintf(so, sizeof(so), "%s/%s.so", dir_cores, con->core);
    snprintf(save, sizeof(save), "%s/.saves/%s", dir_roms, con->core);
    snprintf(bios, sizeof(bios), "%s/bios", dir_roms);
    snprintf(opt, sizeof(opt), "%s/%s.opt", dir_data, con->core);
    if (!headless) { make_dirs(save); make_dirs(bios); }
    const char *file = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;   /* Sonic.md is not Sonic.sms */
    snprintf(sram, sizeof(sram), "%s/%s.srm", save, file);
    snprintf(place, sizeof(place), "%s/%s.auto", save, file);
    snprintf(game.state, sizeof(game.state), "%s/%s.state", save, file);
    if (!headless) { header(game.title, ""); ui_text(24, 60, "Загрузка...", TEXT, 40); ui_show(); }

    char boot[PATH_LEN + 40];
    snprintf(boot, sizeof(boot), "%s/lynxboot.img", bios);
    if (!strcmp(con->core, "handy") && access(boot, R_OK)) {
        notice("Нужен BIOS", "Игры Atari Lynx не запускаются без файла BIOS.\nПоложите lynxboot.img в папку roms/bios.");
        return -1;
    }

    static const struct core_hooks hooks = {on_video, audio_write, on_input, say};
    if (core_load(so, bios, save, opt, &hooks)) { notice("Не получилось", "Ядро для этой приставки не установлено или не загрузилось."); return -1; }
    int zip = !strcasecmp(ext_of(path), "zip"), ok = 0;
    char inner[PATH_LEN] = "", name[PATH_LEN];
    snprintf(name, sizeof(name), "%s", path);
    if (!core_needs_path() || (zip && !core_blocks_extract())) {
        ok = rom_read(path, &rom) == 0;
        if (ok && zip) {                /* the cores tell the console by the extension */
            snprintf(name, sizeof(name), "/tmp/xreal-retro-%s", rom.name);
            if (core_needs_path()) {
                ok = file_write(name, rom.data, rom.size) == 0;
                snprintf(inner, sizeof(inner), "%s", name);
            }
        }
    } else ok = 1;
    if (ok) ok = core_game(name, rom.data, rom.size) == 0;
    free(rom.data);
    if (!ok) {
        core_unload();
        if (inner[0]) unlink(inner);
        notice("Игра не запустилась", "Файл повреждён, не поддерживается или ему нужен BIOS.\nФайлы BIOS (Mega-CD, FDS, PC Engine CD) кладите в папку roms/bios.");
        return -1;
    }
    snprintf(conf.last, sizeof(conf.last), "%s", path);
    conf_save();
    core_sram_load(sram);
    save_open(sram, place);
    if (!headless && core_state_load(place) == 0) say("Продолжаем");
    audio_open(headless ? "" : AUDIO_SOCK, core_rate());
    audio_volume(conf.volume);
    video_view(view);
    input_forget();
    play(frames);
    audio_close();
    core_unload();
    if (inner[0]) unlink(inner);
    return 0;
}

/* ---- the list of games ---- */

static struct entry *list;
static int nlist, has_last;

static struct row *list_row(int i) {
    static struct row r;
    r.value[0] = 0;
    if (has_last && i == 0) {
        char stem[256];
        stem_of(conf.last, stem, sizeof(stem));
        snprintf(r.name, sizeof(r.name), "%s", stem);
        snprintf(r.value, sizeof(r.value), "продолжить");
        return &r;
    }
    const struct entry *e = &list[i - has_last];
    snprintf(r.name, sizeof(r.name), "%s", e->name);
    if (e->dir) snprintf(r.value, sizeof(r.value), ">");
    else { char *dot = strrchr(r.name, '.'); if (dot) { snprintf(r.value, sizeof(r.value), "%.6s", dot + 1); *dot = 0; } }
    return &r;
}

static void browse(void) {
    char dir[PATH_LEN], name[256] = "";
    snprintf(dir, sizeof(dir), "%s", dir_roms);
    while (!quit) {
        free(list);
        nlist = rom_dir(dir, &list);
        int root = !strcmp(dir, dir_roms), kept = 0;
        for (int i = 0; i < nlist; i++) if (!(root && list[i].dir && !strcasecmp(list[i].name, "bios"))) list[kept++] = list[i];
        nlist = kept;
        has_last = root && conf.last[0] && access(conf.last, R_OK) == 0;
        int count = nlist + has_last, at = 0, seen = -1, act = 0;
        for (int i = 0; i < nlist; i++) if (!strcmp(list[i].name, name)) at = i + has_last;
        input_forget();
        for (int redraw = 1; !quit && !act;) {
            input_poll();
            if (input_pads_seen() != seen) { seen = input_pads_seen(); redraw = 1; }
            if (redraw) {
                const char *hint = seen ? "OK - играть   в игре: Select+Start или кнопка очков - меню"
                                        : "Геймпад: на телефоне XREAL Stream - Геймпад для игр";
                if (count) draw_rows(root ? "Retro Games" : strrchr(dir, '/') + 1, hint, list_row, count, at);
                else {
                    header(root ? "Retro Games" : strrchr(dir, '/') + 1, hint);
                    ui_text(24, 60, "Здесь пока нет игр.", TEXT, 70);
                    ui_text(24, 84, "Положите файлы игр в папку roms на очках:", TEXT, 70);
                    ui_text(24, 108, dir_roms, HEAD, 70);
                    ui_text(24, 140, "Подойдут nes, md, gen, sms, gg, sfc, gb, gba, pce, zip и другие.", DIM, 74);
                    ui_show();
                }
            }
            redraw = 1;
            switch (input_nav(0)) {
            case NAV_UP: if (count) at = (at + count - 1) % count; break;
            case NAV_DOWN: if (count) at = (at + 1) % count; break;
            case NAV_LEFT: at = at > ROWS ? at - ROWS : 0; break;
            case NAV_RIGHT: at = at + ROWS < count ? at + ROWS : count ? count - 1 : 0; break;
            case NAV_OK: act = count ? 1 : 0; break;
            case NAV_BACK: act = 2; break;
            default: redraw = 0; nap(15);
            }
        }
        if (act == 2) {
            if (root) return;
            char *slash = strrchr(dir, '/');
            snprintf(name, sizeof(name), "%s", slash + 1);
            *slash = 0;
        } else if (act == 1) {
            char path[PATH_LEN + 256];
            if (has_last && at == 0) { snprintf(path, sizeof(path), "%s", conf.last); run_game(path, 0); continue; }
            const struct entry *e = &list[at - has_last];
            snprintf(path, sizeof(path), "%s/%s", dir, e->name);
            if (strlen(path) >= sizeof(dir)) continue;
            if (e->dir) { memcpy(dir, path, strlen(path) + 1); name[0] = 0; }
            else { snprintf(name, sizeof(name), "%s", e->name); run_game(path, 0); }
        }
    }
}

int main(int argc, char **argv) {
    const char *file = NULL, *dump = NULL;
    int frames = 0, rc = 0, press = 0;
    for (int i = 1; i < argc; i++) {
        const char *next = i + 1 < argc ? argv[i + 1] : "";
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--roms")) { snprintf(dir_roms, sizeof(dir_roms), "%s", next); i++; }
        else if (!strcmp(argv[i], "--data")) { snprintf(dir_data, sizeof(dir_data), "%s", next); i++; }
        else if (!strcmp(argv[i], "--cores")) { snprintf(dir_cores, sizeof(dir_cores), "%s", next); i++; }
        else if (!strcmp(argv[i], "--dump")) { dump = next; i++; }
        else if (!strcmp(argv[i], "--frames")) { frames = atoi(next); i++; }
        else if (!strcmp(argv[i], "--press")) { press = atoi(next); i++; }
        else file = argv[i];
    }
    struct sigaction sa = {.sa_handler = on_signal};
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (video_open(headless)) return 1;
    if (!headless) { make_dirs(dir_data); make_dirs(dir_roms); input_open(); }
    conf_load();
    game.press = (uint16_t)press;
    if (headless) {
        /* half of the frames without, half with the buttons held is up to the caller */
        int64_t t = now_us();
        rc = file && run_game(file, frames ? frames : 600) == 0 ? 0 : 1;
        if (!file) { nlist = rom_dir(dir_roms, &list); draw_rows("Retro Games", "", list_row, nlist, 0); rc = 0; }
        video_wait();
        if (file && !rc)
            printf("%s: %d frames, %.2f ms each, drawing %.2f ms\n", game.console->core, game.frames,
                   (double)(now_us() - t) / 1000.0 / (game.frames ? game.frames : 1), video_draw_ms());
        if (dump) rc |= video_dump(dump);
    } else {
        if (file) run_game(file, 0); else browse();
        input_close();
    }
    video_close();
    fflush(NULL);
    _exit(rc);      /* the firmware's display library can hang in its exit destructors */
}
