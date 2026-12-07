#ifndef AUDIO_H
#define AUDIO_H
#include <stdbool.h>
#include <stdint.h>

enum { TONE_440, TONE_880, TONE_MELODY, TONE_SILENCE, TONE_COUNT };
extern const char *const audio_names[TONE_COUNT];
extern uint32_t audio_sample_rate;
extern volatile uint32_t audio_error;
extern unsigned audio_volume, audio_frequency;
extern bool audio_playing;
bool audio_init(void);
void audio_start(unsigned tone, uint32_t now);
void audio_stop(void);
void audio_set_volume(unsigned percent);
void audio_update(uint32_t now);
#endif
