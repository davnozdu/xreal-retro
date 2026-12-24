/* cpu.h - the lowest CPU clock that keeps the game at full speed. */
#ifndef XR_CPU_H
#define XR_CPU_H
void cpu_game(int on);          /* 1: we choose the clock, 0: put back what was there */
void cpu_load(double busy);     /* once per frame: emulation time / frame time */
int cpu_mhz(void);
#endif
