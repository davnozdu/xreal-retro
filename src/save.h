/* save.h - the game's memory and the exact place in it, written without holding the game up. */
#ifndef XR_SAVE_H
#define XR_SAVE_H
/* sram: the cartridge's battery memory; place: a state of the whole console to go on from. */
void save_open(const char *sram, const char *place);
void save_tick(void);       /* often, while the game runs: writes both in the background if the game has saved */
void save_all(void);        /* the pause menu, leaving, glasses off: writes both now */
#endif
