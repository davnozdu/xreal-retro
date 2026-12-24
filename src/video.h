/* video.h - hands pictures to the panel from a thread of its own, newest first. */
#ifndef XR_VIDEO_H
#define XR_VIDEO_H
#include "scale.h"

/* Panel through libxrealcomp.so (preloaded by the launcher); headless draws into plain memory. */
int video_open(int headless);
void video_close(void);
void video_view(const struct view *v);
/* Copies the picture. overlay (may be NULL) is drawn onto the copy, in its lower left corner. */
void video_show(const void *pixels, int w, int h, size_t pitch, enum pix_fmt fmt, float aspect, const char *overlay);
void video_again(const char *overlay);              /* the last picture, with the current view */
void video_wait(void);                              /* until everything handed in is drawn (tests) */
int video_dump(const char *ppm);                    /* headless: what the panel would show */
double video_draw_ms(void);                         /* average drawing time */
#endif
