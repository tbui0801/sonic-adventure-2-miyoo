/* adx.c: the music (ADX, CRI's ADPCM) and the voices (AHX, MPEG Layer II without its filling), read and decoded by one thread some way ahead,
 * and mixed when the sound goes out. */
#include "os.h"
#include "sound.h"
#include <math.h>
#include <pthread.h>
#include <string.h>
#define MINIMP3_IMPLEMENTATION
#include "../../external/minimp3/minimp3.h"

#define RING 16384 /* pictures of sound, 0.37 to 0.74 seconds */
#define CHUNK 2304 /* the most one step decodes */
struct stream {
    /* asked for: under the lock */
    char name[40];
    int32_t at, bytes;
    unsigned asked;
    int state, paused, volume, ended;
    int32_t rate, heard;
    uint32_t r, w, frac;
    int16_t (*ring)[2];
    /* the decoder's own */
    unsigned doing;
    int file, kind, channels, own_rate, coef[2], history[2][2];
    int32_t from, end, pos;     /* bytes in the file */
    int32_t done, total, loop, loop_from, loop_to, loop_at; /* samples; loop_at bytes */
    mp3dec_t mpeg;
};
static struct stream streams[STREAMS];
static int16_t rings[STREAMS][RING][2];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static int started, hold, decoding; /* under the lock */

static uint32_t be(const uint8_t *p, int n) { uint32_t v = 0; while (n--) v = v << 8 | *p++; return v; }

static int open_stream(struct stream *s, const char *name, int32_t at, int32_t bytes)
{
    uint8_t h[64];
    int32_t size;
    if (s->file >= 0) os_close(s->file);
    s->file = os_open("SONIC2", name, &size);
    if (s->file < 0) { os_log("no sound %s", name); return 0; }
    if (bytes <= 0) bytes = size - at;
    if (os_read(s->file, at, h, sizeof h) != sizeof h || h[0] != 0x80) { os_log("%s is no sound", name); return 0; }
    s->from = at;
    s->end = at + bytes;
    s->pos = at + (int32_t)be(h + 2, 2) + 4;
    s->kind = h[4];
    s->channels = h[7];
    s->own_rate = (int)be(h + 8, 4);
    s->total = (int32_t)be(h + 12, 4);
    s->done = s->loop = 0;
    memset(s->history, 0, sizeof s->history);
    if (s->kind >= 0x10) mp3dec_init(&s->mpeg);
    else {
        const double z = cos(6.283185307179586 * be(h + 16, 2) / s->own_rate), a = 1.4142135623730951 - z, b = 0.41421356237309515;
        const double c = (a - sqrt((a + b) * (a - b))) / b;
        s->coef[0] = (int)floor(c * 8192);
        s->coef[1] = (int)floor(c * c * -4096);
        if (h[18] == 3 && s->pos - at >= 0x2c && be(h + 0x18, 4) == 1) {
            s->loop = 1;
            s->loop_from = (int32_t)be(h + 0x1c, 4);
            s->loop_at = at + (int32_t)be(h + 0x20, 4);
            s->loop_to = (int32_t)be(h + 0x24, 4);
        }
        if (s->kind != 3 || h[5] != 18 || h[6] != 4 || s->channels < 1 || s->channels > 2) { os_log("%s: a kind of ADX not known here", name); return 0; }
    }
    return s->own_rate > 0;
}
/* the next samples: how many, 0 at the end */
static int decode_adx(struct stream *s, int16_t (*out)[2])
{
    uint8_t in[36 * 64];
    const int size = 18 * s->channels;
    int blocks = 64, n = 0, b, c, i, got;
    const int32_t last = s->loop ? s->loop_to : s->total;
    if (s->loop && s->done >= last) { s->done = s->loop_from; s->pos = s->loop_at; }
    if (s->done >= last) return 0;
    got = os_read(s->file, s->pos, in, blocks * size < s->end - s->pos ? blocks * size : s->end - s->pos);
    if (got < size) return 0;
    blocks = got / size;
    for (b = 0; b < blocks && s->done < last; b++) {
        for (c = 0; c < s->channels; c++) {
            const uint8_t *p = in + b * size + c * 18;
            const int scale = (int)(be(p, 2) & 0x1fff) + 1;
            int h1 = s->history[c][0], h2 = s->history[c][1];
            for (i = 0; i < 32; i++) {
                const int d = (p[2 + (i >> 1)] >> (i & 1 ? 0 : 4) & 15);
                int v = ((d ^ 8) - 8) * scale + ((s->coef[0] * h1 + s->coef[1] * h2) >> 12);
                v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
                h2 = h1;
                h1 = v;
                out[n + i][c] = (int16_t)v;
            }
            s->history[c][0] = h1;
            s->history[c][1] = h2;
        }
        if (s->channels == 1) for (i = 0; i < 32; i++) out[n + i][1] = out[n + i][0];
        i = s->done + 32 > last ? last - s->done : 32;
        n += i;
        s->done += i;
        s->pos += size;
    }
    return n;
}
static int decode_ahx(struct stream *s, int16_t (*out)[2])
{
    static uint8_t in[2048];
    static float granule[2][576], work[33 + 15 + 32][64];
    static mp3d_sample_t pcm[1152];
    L12_scale_info info;
    bs_t bits;
    int i = 0, igr, got, n = 0;
    if (s->done >= s->total) return 0;
    got = os_read(s->file, s->pos, in, (int32_t)sizeof in < s->end - s->pos ? (int32_t)sizeof in : s->end - s->pos);
    if (got < 8 || in[0] != 0xff || in[1] != 0xf5) return 0;
    memset(in + got, 0, sizeof in - (size_t)got);
    bs_init(&bits, in + 4, (int)sizeof in - 4);
    L12_read_scale_info(in, &bits, &info);
    memset(granule, 0, sizeof granule);
    for (igr = 0; igr < 3; igr++) {
        i += L12_dequantize_granule(granule[0] + i, &bits, &info, 3);
        if (i == 12) {
            i = 0;
            L12_apply_scf_384(&info, info.scf + igr, granule[0]);
            mp3d_synth_granule(s->mpeg.qmf_state, granule[0], 12, 1, pcm + n, work[0]);
            memset(granule, 0, sizeof granule);
            n += 384;
        }
    }
    s->pos += 4 + (bits.pos + 7) / 8;
    if (n > s->total - s->done) n = s->total - s->done;
    s->done += n;
    for (i = 0; i < n; i++) out[i][0] = out[i][1] = pcm[i];
    return n;
}

static void *reader(void *unused)
{
    static int16_t out[CHUNK][2];
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        int k, busy = 0;
        while (hold) pthread_cond_wait(&wake, &lock);
        for (k = 0; k < STREAMS; k++) {
            struct stream *s = &streams[k];
            char name[40];
            const unsigned asked = s->asked;
            const int32_t at = s->at, bytes = s->bytes;
            int n;
            if (hold) break;
            if (!s->state || s->ended || RING - (s->w - s->r) < CHUNK) continue;
            memcpy(name, s->name, sizeof name);
            decoding = 1;
            pthread_mutex_unlock(&lock);
            busy = 1;
            n = -1;
            if (s->doing != asked) { s->doing = asked; if (!open_stream(s, name, at, bytes)) n = 0; }
            if (n) n = s->kind >= 0x10 ? decode_ahx(s, out) : decode_adx(s, out);
            pthread_mutex_lock(&lock);
            decoding = 0;
            if (s->asked != asked) continue;
            s->rate = s->own_rate;
            if (!n) s->ended = 1;
            for (int i = 0; i < n; i++) memcpy(s->ring[(s->w + (uint32_t)i) % RING], out[i], 4);
            s->w += (uint32_t)n;
            if (s->state == 1 && (s->ended || s->w - s->r >= 4096)) s->state = 2;
        }
        if (!busy) {
            struct timespec t;
            clock_gettime(CLOCK_REALTIME, &t);
            t.tv_nsec += 30000000;
            if (t.tv_nsec >= 1000000000) { t.tv_nsec -= 1000000000; t.tv_sec++; }
            pthread_cond_timedwait(&wake, &lock, &t);
        }
    }
    return NULL;
}

static void start(void)
{
    pthread_t t;
    if (started) return;
    started = 1;
    for (int i = 0; i < STREAMS; i++) { streams[i].file = -1; streams[i].ring = rings[i]; }
    pthread_create(&t, NULL, reader, NULL);
    pthread_detach(t);
}
/* ---- for a state: the reader stands still, and every stream goes on from the same sample ---- */
void adx_hold(int on)
{
    pthread_mutex_lock(&lock);
    hold = on;
    while (on && decoding) { pthread_mutex_unlock(&lock); os_sleep_us(500); pthread_mutex_lock(&lock); }
    if (!on) pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}
void adx_state_put(void (*put)(const void *, uint32_t))
{
    int k;
    put(streams, sizeof streams);
    for (k = 0; k < STREAMS; k++) if (streams[k].state) put(rings[k], sizeof rings[k]);
}
void adx_state_get(void (*get)(void *, uint32_t))
{
    int k;
    adx_hold(1);
    pthread_mutex_lock(&lock);
    start();
    pthread_mutex_unlock(&lock);
    get(streams, sizeof streams);
    for (k = 0; k < STREAMS; k++) {
        struct stream *const s = &streams[k];
        const int had = s->file >= 0;
        int32_t size;
        s->file = -1;
        s->ring = rings[k];
        if (!s->state) continue;
        get(rings[k], sizeof rings[k]);
        if (had && s->doing == s->asked) { s->name[sizeof s->name - 1] = 0; s->file = os_open("SONIC2", s->name, &size); if (s->file < 0) s->ended = 1; }
    }
    adx_hold(0);
}

void adx_play(int k, const char *name, int32_t at, int32_t bytes)
{
    struct stream *s = &streams[k];
    pthread_mutex_lock(&lock);
    start();
    strncpy(s->name, name, sizeof s->name - 1);
    s->at = at;
    s->bytes = bytes;
    s->asked++;
    s->state = 1;
    s->ended = s->paused = 0;
    s->heard = 0;
    s->r = s->w = s->frac = 0;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}
void adx_stop(int k) { pthread_mutex_lock(&lock); streams[k].state = 0; streams[k].asked++; pthread_mutex_unlock(&lock); }
void adx_pause(int k, int on) { streams[k].paused = on; }
void adx_volume(int k, int volume) { streams[k].volume = volume; }
int adx_state(int k) { return streams[k].state; }
void adx_time(int k, int32_t *samples, int32_t *rate) { *samples = streams[k].heard; *rate = streams[k].rate ? streams[k].rate : 44100; }

void adx_mix(float *out, int frames, int rate)
{
    int k, i;
    pthread_mutex_lock(&lock);
    for (k = 0; k < STREAMS; k++) {
        struct stream *s = &streams[k];
        float gain;
        uint32_t step;
        if (s->state != 2 || s->paused) continue;
        gain = s->volume <= -999 ? 0 : powf(10.0f, (float)s->volume / 200.0f);
        step = (uint32_t)(((uint64_t)(uint32_t)s->rate << 16) / (uint32_t)rate);
        for (i = 0; i < frames; i++) {
            const uint32_t have = s->w - s->r;
            const int16_t *a = s->ring[s->r % RING], *b = s->ring[(s->r + 1) % RING];
            const float f = (float)s->frac * (1.0f / 65536);
            if (have < 3) { if (s->ended) s->state = 3; break; }
            out[i * 2] += gain * ((float)a[0] + (float)(b[0] - a[0]) * f);
            out[i * 2 + 1] += gain * ((float)a[1] + (float)(b[1] - a[1]) * f);
            s->frac += step;
            s->r += s->frac >> 16;
            s->heard += (int32_t)(s->frac >> 16);
            s->frac &= 0xffff;
        }
    }
    pthread_mutex_unlock(&lock);
}
