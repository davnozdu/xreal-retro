#include "cpu.h"

#include <stdio.h>

/* The governor is "performance": the clock is the ceiling. Up to 792 MHz the core voltage is the
 * lowest one (625 mV), so going below saves next to nothing; 1584 is the vendor's own maximum. */
#define CEILING "/sys/devices/system/cpu/cpu0/cpufreq/scaling_max_freq"
static const int step[] = {792000, 1008000, 1272000, 1584000};
enum { STEPS = 4, WINDOW = 30, CALM = 10 };

static int at = -1, before, frames, calm;
static double sum;

static int get(void) {
    int khz = 0;
    FILE *f = fopen(CEILING, "r");
    if (f) { if (fscanf(f, "%d", &khz) != 1) khz = 0; fclose(f); }
    return khz;
}

static void set(int khz) {
    FILE *f = fopen(CEILING, "w");
    if (f) { fprintf(f, "%d\n", khz); fclose(f); }
}

/* Right after power-on a high clock browned out the phone's USB port. */
static int top(void) {
    double up = 1000;
    FILE *f = fopen("/proc/uptime", "r");
    if (f) { if (fscanf(f, "%lf", &up) != 1) up = 1000; fclose(f); }
    return up < 90 ? 2 : STEPS - 1;
}

void cpu_game(int on) {
    if (on && at < 0 && (before = get()) > 0) { at = 1; set(step[at]); }
    if (!on && at >= 0) { set(before); at = -1; }
    frames = calm = 0;
    sum = 0;
}

void cpu_load(double busy) {
    if (at < 0) return;
    sum += busy;
    if (++frames < WINDOW) return;
    double mean = sum / frames;
    int want = at;
    if (mean > 0.72 && at < top()) want++;
    /* down only after five calm seconds and with room to spare at the lower clock */
    double lower = at ? mean * step[at] / step[at - 1] : 9;
    calm = lower < 0.55 ? calm + 1 : 0;
    if (calm >= CALM && at) { want--; calm = 0; }
    if (want != at || get() != step[at]) { at = want; set(step[at]); }
    frames = 0;
    sum = 0;
}

int cpu_mhz(void) { return at < 0 ? 0 : step[at] / 1000; }
