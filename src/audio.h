/* audio.h - int16 stereo of any rate -> s32le stereo 48 kHz for xreal_audiod. */
#ifndef XR_AUDIO_H
#define XR_AUDIO_H
#include <stddef.h>
#include <stdint.h>
#define AUDIO_SOCK "/tmp/xreal-audiod.sock"

void audio_open(const char *sock_path, double rate);
void audio_write(const int16_t *stereo, size_t frames);
void audio_flush(void);              /* once per emulated frame */
void audio_pause(void);              /* lets the glasses' other sound through */
void audio_close(void);
void audio_rate(double rate);           /* the core changed it in mid-game */
void audio_volume(int percent);

/* Resampler alone, for tests: returns the number of output frames. step = in / out rate. */
struct resampler { double pos; int16_t last[2]; };
size_t resample(struct resampler *r, const int16_t *in, size_t frames, double step, int gain, int32_t *out, size_t cap);
#endif
