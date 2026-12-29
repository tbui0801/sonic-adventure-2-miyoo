/* sound.h: the sound chip (aica.c), the music and voices (adx.c), and the way out (audio.c) */
#ifndef SOUND_H
#define SOUND_H
#include <stdint.h>
#define AICA_RAM 0x200000
extern uint8_t aica_ram[];
extern unsigned long long aica_instructions;
void aica_reset(int hold);
int aica_held(void);
/* stereo at 44,100 Hz, full scale 32768 */
void aica_render(float *out, int frames);
int aica_voices(void);

/* the streams, 0 to STREAMS - 1 */
#define STREAMS 8
/* play the bytes of a file of the disc from at on (0 bytes: to its end) */
void adx_play(int stream, const char *name, int32_t at, int32_t bytes);
void adx_stop(int stream);
void adx_pause(int stream, int on);
/* in tenths of a dB, 0 to -999 */
void adx_volume(int stream, int volume);
/* 0 stopped, 1 starting, 2 playing, 3 at its end */
int adx_state(int stream);
/* the samples heard, and how many make a second */
void adx_time(int stream, int32_t *samples, int32_t *rate);
/* add the streams to stereo sound at rate */
void adx_mix(float *out, int frames, int rate);

/* for a state (state.c): stand still, and what the streams keep */
void adx_hold(int on);
void adx_state_put(void (*put)(const void *, uint32_t));
void adx_state_get(void (*get)(void *, uint32_t));
void audio_hold(int on);
void audio_start(void);
#endif
