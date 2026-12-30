/* audio.c: the way out: SDL 1.2, which the Miyoo's system has; without it the sound still runs, as the game's driver must, and goes nowhere.
 * SA2_WAV=FILE keeps what is heard. */
#include "os.h"
#include "sound.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define OUT_RATE 48000
#define MOST 1024
static FILE *wav;
static uint32_t wav_bytes;
static uint64_t spent, out_frames;

static pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;
/* the chip and the streams stand still while a state is written */
void audio_hold(int on) { if (on) pthread_mutex_lock(&held); else pthread_mutex_unlock(&held); }
static volatile int quiet;
void audio_quiet(int on) { quiet = on; }
static void mix(int16_t *to, int frames)
{
    if (quiet) { memset(to, 0, (size_t)frames * 4); return; }
    static float chip[2048][2], all[MOST][2];
    const float *const flat = &all[0][0];
    static uint32_t frac, have; /* of chip, at 44,100 a second */
    const uint32_t step = (uint32_t)((44100ull << 16) / OUT_RATE);
    const uint64_t start = os_us();
    uint32_t need = ((frac + step * (uint32_t)frames) >> 16) + 2, at = 0;
    int i;
    pthread_mutex_lock(&held);
    if (need > have) { aica_render(chip[have], (int)(need - have)); have = need; }
    for (i = 0; i < frames; i++) {
        const float f = (float)frac * (1.0f / 65536);
        all[i][0] = chip[at][0] + (chip[at + 1][0] - chip[at][0]) * f;
        all[i][1] = chip[at][1] + (chip[at + 1][1] - chip[at][1]) * f;
        frac += step;
        at += frac >> 16;
        frac &= 0xffff;
    }
    have -= at;
    memmove(chip, chip[at], have * sizeof *chip);
    adx_mix(all[0], frames, OUT_RATE);
    pthread_mutex_unlock(&held);
    __asm__ volatile("" : : "r"(all) : "memory"); /* read below as one row of numbers */
    for (i = 0; i < frames * 2; i++) {
        const float v = flat[i];
        to[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (wav) {
        const uint32_t n = (uint32_t)frames * 4;
        uint32_t riff;
        fwrite(to, 1, n, wav);
        wav_bytes += n;
        riff = wav_bytes + 36;
        fseek(wav, 4, SEEK_SET); fwrite(&riff, 4, 1, wav);
        fseek(wav, 40, SEEK_SET); fwrite(&wav_bytes, 4, 1, wav);
        fseek(wav, 0, SEEK_END);
    }
    spent += os_us() - start;
    out_frames += (uint64_t)frames;
    if (out_frames % (OUT_RATE * 10) < (uint64_t)frames)
        os_log("sound: %.1f%% of a core, %d voices, %.2f M instructions of the driver a second", (double)spent * 100 / ((double)out_frames * 1e6 / OUT_RATE), aica_voices(),
               (double)aica_instructions / 1e6 / ((double)out_frames / OUT_RATE));
}
static void callback(void *unused, uint8_t *to, int bytes)
{
    (void)unused;
    while (bytes >= 4) {
        const int n = bytes / 4 < MOST ? bytes / 4 : MOST;
        mix((int16_t *)(void *)to, n);
        to += n * 4;
        bytes -= n * 4;
    }
}
/* no way out: at the pace of the clock */
static void *silent(void *unused)
{
    static int16_t to[512 * 2];
    uint64_t due = os_us();
    (void)unused;
    for (;;) {
        const uint64_t now = os_us();
        mix(to, 512);
        due += 512ull * 1000000 / OUT_RATE;
        if (due > now) os_sleep_us((uint32_t)(due - now));
        else if (now - due > 500000) due = now;
    }
    return NULL;
}
struct spec { int freq; uint16_t format; uint8_t channels, silence; uint16_t samples, padding; uint32_t size; void (*callback)(void *, uint8_t *, int); void *arg; };

void audio_start(void)
{
    const char *keep = os_env("SA2_WAV");
    void *sdl = os_env("SA2_SILENT") ? NULL : dlopen("libSDL-1.2.so.0", RTLD_NOW | RTLD_GLOBAL);
    pthread_t t;
    if (keep && (wav = fopen(keep, "wb"))) {
        static const uint32_t head[11] = {0x46464952, 36, 0x45564157, 0x20746d66, 16, 0x00020001, OUT_RATE, OUT_RATE * 4, 0x00100004, 0x61746164, 0};
        fwrite(head, sizeof head, 1, wav);
    }
    if (sdl) {
        int (*init)(uint32_t) = (int (*)(uint32_t))dlsym(sdl, "SDL_Init");
        int (*open_audio)(struct spec *, struct spec *) = (int (*)(struct spec *, struct spec *))dlsym(sdl, "SDL_OpenAudio");
        void (*pause)(int) = (void (*)(int))dlsym(sdl, "SDL_PauseAudio");
        const char *(*error)(void) = (const char *(*)(void))dlsym(sdl, "SDL_GetError");
        struct spec want = {OUT_RATE, 0x8010, 2, 0, MOST, 0, 0, callback, NULL};
        if (init && open_audio && pause && init(0x00100010) == 0 && open_audio(&want, NULL) == 0) { pause(0); os_log("sound: on"); return; }
        os_log("sound: %s", error ? error() : "SDL is not whole");
    } else os_log("sound: no SDL (%s)", dlerror() ? dlerror() : "");
    pthread_create(&t, NULL, silent, NULL);
    pthread_detach(t);
}
