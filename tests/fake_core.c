/* A libretro core for tests/test_save.c: 64 bytes of battery memory, all of it in the state too. */
#include "../third_party/libretro.h"
#include <string.h>
uint8_t fake_memory[64];
void retro_set_environment(retro_environment_t f) { (void)f; }
void retro_set_video_refresh(retro_video_refresh_t f) { (void)f; }
void retro_set_audio_sample(retro_audio_sample_t f) { (void)f; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { (void)f; }
void retro_set_input_poll(retro_input_poll_t f) { (void)f; }
void retro_set_input_state(retro_input_state_t f) { (void)f; }
void retro_get_system_info(struct retro_system_info *i) { memset(i, 0, sizeof(*i)); }
void retro_init(void) { memset(fake_memory, 0, sizeof(fake_memory)); }
void retro_deinit(void) {}
void retro_run(void) {}
void retro_reset(void) {}
bool retro_load_game(const struct retro_game_info *g) { (void)g; return true; }
void retro_unload_game(void) {}
size_t retro_serialize_size(void) { return sizeof(fake_memory); }
bool retro_serialize(void *d, size_t n) { memcpy(d, fake_memory, n); return true; }
bool retro_unserialize(const void *d, size_t n) { memcpy(fake_memory, d, n); return true; }
void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? fake_memory : NULL; }
size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? sizeof(fake_memory) : 0; }
