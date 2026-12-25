/* input.h - pads (phone, USB), temple buttons and the Bluetooth remote. */
#ifndef XR_INPUT_H
#define XR_INPUT_H
#include <stddef.h>
#include <stdint.h>

#define MAX_PADS 2
/* Buttons of an XPAD packet, as XREAL Stream numbers them. */
enum { XP_A, XP_B, XP_X, XP_Y, XP_L1, XP_R1, XP_SELECT, XP_START, XP_L3, XP_R3, XP_L2, XP_R2, XP_GUIDE = 16 };

struct pad { uint32_t buttons; int16_t lx, ly, rx, ry, l2, r2; uint8_t hat, right_ok; };   /* hat: 1 up 2 right 4 down 8 left */

/* "XPAD", u32 buttons, 6 x i16 axes, u8 hat [, u8 player]. Little endian. Bit 7 of the player byte sets
 * right_ok: a Dendy-like pad on the phone's screen, whose right button (B here) confirms in menus. Returns the player or -1.
 * *repeats: the sender repeats its state while a button is held (packets with a player byte). */
int pad_parse(const uint8_t *p, size_t n, struct pad *out, int *repeats);
void pad_add(struct pad *to, const struct pad *p);   /* two devices of one player */
/* Bits by RETRO_DEVICE_ID_JOYPAD_*; the left stick doubles as the D-pad. */
uint16_t pad_retro(const struct pad *p, int stick_is_dpad);

/* Menu events, from any device. */
enum nav { NAV_NONE, NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_OK, NAV_BACK, NAV_MENU, NAV_VOL_UP, NAV_VOL_DOWN };

void input_open(void);
void input_close(void);
void input_poll(void);
/* Next pending event. in_game: +/- are the volume, pad buttons belong to the game. */
enum nav input_nav(int in_game);
void input_forget(void);               /* drops pending events and held repeats */
const struct pad *input_pad(int i);
int input_pads_seen(void);
int input_worn(void);                  /* 0 only while the glasses are off the head */
#endif
