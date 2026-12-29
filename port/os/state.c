/* state.c: the whole game in a file, to go on from later: the console's memory, the programs in it, and the data of the game's code in build/sa2.
 * All of that lies at the same addresses in every run of the same build, so it is written and read back as it is. What belongs to Linux (this
 * folder's code but aica.c, the chip) lies in sections of its own (Makefile: HOST) and stays out; adx.c hands over what a stream needs. */
#define _GNU_SOURCE
#include "os.h"
#include "sound.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAGIC 0x31324153u /* SA21 */
#define CHUNK 65536u
extern char state_data[], state_data_end[], state_bss[], state_bss_end[]; /* from the linker */
struct head { uint32_t magic, build[2], ends[2], lists[LISTS]; uint64_t time; };

/* ---- LZ4's block format, the plain fast way ---- */
#define HASH(v) ((v) * 2654435761u >> 19)
static inline uint32_t word(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint8_t *length(uint8_t *to, uint32_t n) { for (; n >= 255; n -= 255) *to++ = 255; *to++ = (uint8_t)n; return to; }
/* how many bytes, 0 where it came out no smaller */
static uint32_t squeeze(const uint8_t *from, uint32_t bytes, uint8_t *to)
{
    static uint16_t seen[8192];
    const uint8_t *p = from + 1, *kept = from, *const end = from + bytes, *const last = end - 12;
    uint8_t *out = to, *const most = to + bytes - 300;
    uint32_t misses = 0;
    memset(seen, 0, sizeof seen);
    while (p < last) {
        const uint32_t v = word(p), h = HASH(v);
        const uint8_t *match = from + seen[h], *q;
        uint32_t run, same;
        uint8_t *mark;
        seen[h] = (uint16_t)(p - from);
        if (word(match) != v || match >= p) { p += 1 + (misses++ >> 5); continue; }
        misses = 0;
        while (p > kept && match > from && p[-1] == match[-1]) { p--; match--; }
        q = p + 4;
        { const uint8_t *m = match + 4; while (q < end - 9 && word(q) == word(m)) { q += 4; m += 4; } while (q < end - 5 && *q == *m) { q++; m++; } }
        run = (uint32_t)(p - kept); same = (uint32_t)(q - p) - 4;
        if (out + run + run / 255 + same / 255 + 16 > most) return 0;
        mark = out++;
        *mark = (uint8_t)((run < 15 ? run : 15) << 4 | (same < 15 ? same : 15));
        if (run >= 15) out = length(out, run - 15);
        memcpy(out, kept, run); out += run;
        { const uint32_t back = (uint32_t)(p - match); *out++ = (uint8_t)back; *out++ = (uint8_t)(back >> 8); }
        if (same >= 15) out = length(out, same - 15);
        p = kept = q;
        if (p < last) seen[HASH(word(p - 2))] = (uint16_t)(p - 2 - from);
    }
    {
        const uint32_t run = (uint32_t)(end - kept);
        if (out + run + run / 255 + 16 > most) return 0;
        *out++ = (uint8_t)((run < 15 ? run : 15) << 4);
        if (run >= 15) out = length(out, run - 15);
        memcpy(out, kept, run); out += run;
    }
    return (uint32_t)(out - to);
}
static int unsqueeze(const uint8_t *in, uint32_t bytes, uint8_t *to, uint32_t room)
{
    const uint8_t *const in_end = in + bytes;
    uint8_t *out = to, *const end = to + room;
    while (in < in_end) {
        const uint8_t mark = *in++;
        uint32_t n = mark >> 4, back;
        if (n == 15) { uint8_t b; do { if (in >= in_end) return 0; b = *in++; n += b; } while (b == 255); }
        if (n > (uint32_t)(in_end - in) || n > (uint32_t)(end - out)) return 0;
        memcpy(out, in, n); out += n; in += n;
        if (in >= in_end) break;
        if (in_end - in < 2) return 0;
        back = in[0] | (uint32_t)in[1] << 8; in += 2;
        n = mark & 15;
        if (n == 15) { uint8_t b; do { if (in >= in_end) return 0; b = *in++; n += b; } while (b == 255); }
        n += 4;
        if (!back || back > (uint32_t)(out - to) || n > (uint32_t)(end - out)) return 0;
        if (back >= n) { memcpy(out, out - back, n); out += n; }
        else for (; n; n--, out++) *out = out[-(int32_t)back];
    }
    return out == end;
}

/* ---- the file: pieces of up to 64 KB, each with its size as kept (0: all zeros) and a sum ---- */
static int file = -1, good;
static uint8_t gather[1 << 20], squeezed[CHUNK + 1024];
static uint32_t gathered, taken, total;
static uint32_t sum(const uint8_t *p, uint32_t n) { uint32_t s = 2166136261u; for (; n >= 4; n -= 4, p += 4) s = (s ^ word(p)) * 16777619u; while (n--) s = (s ^ *p++) * 16777619u; return s; }
static void flush(void)
{
    uint32_t at = 0;
    while (good && at < gathered) {
        const ssize_t n = write(file, gather + at, gathered - at);
        if (n <= 0) { if (n < 0 && errno == EINTR) continue; good = 0; break; }
        at += (uint32_t)n;
    }
    total += at;
    gathered = 0;
}
static void put_raw(const void *from, uint32_t bytes)
{
    if (gathered + bytes > sizeof gather) flush();
    memcpy(gather + gathered, from, bytes);
    gathered += bytes;
}
static int zeros(const uint8_t *p, uint32_t n)
{
    for (; n >= 16; n -= 16, p += 16) if (word(p) | word(p + 4) | word(p + 8) | word(p + 12)) return 0;
    while (n--) if (*p++) return 0;
    return 1;
}
static void put(const void *from, uint32_t bytes)
{
    const uint8_t *p = from;
    while (bytes && good) {
        const uint32_t n = bytes < CHUNK ? bytes : CHUNK;
        uint32_t head[2] = {0, 0};
        if (!zeros(p, n)) {
            const uint32_t small = n > 1024 ? squeeze(p, n, squeezed) : 0;
            const uint8_t *const kept = small ? squeezed : p;
            head[0] = small ? small : n;
            head[1] = sum(kept, head[0]);
            put_raw(head, 8);
            put_raw(kept, head[0]);
        } else put_raw(head, 8);
        p += n;
        bytes -= n;
    }
}
static void get_raw(void *to, uint32_t bytes)
{
    uint8_t *p = to;
    while (bytes && good) {
        uint32_t n = gathered - taken;
        if (!n) {
            const ssize_t got = read(file, gather, sizeof gather);
            if (got <= 0) { good = 0; return; }
            gathered = (uint32_t)got;
            taken = 0;
            continue;
        }
        if (n > bytes) n = bytes;
        memcpy(p, gather + taken, n);
        taken += n; p += n; bytes -= n;
    }
}
static void get(void *to, uint32_t bytes)
{
    uint8_t *p = to;
    while (bytes && good) {
        const uint32_t n = bytes < CHUNK ? bytes : CHUNK;
        uint32_t head[2];
        get_raw(head, 8);
        if (!good) return;
        if (!head[0]) memset(p, 0, n);
        else {
            if (head[0] > n) { good = 0; return; }
            get_raw(head[0] == n ? p : squeezed, head[0]);
            if (!good || sum(head[0] == n ? p : squeezed, head[0]) != head[1] || (head[0] < n && !unsqueeze(squeezed, head[0], p, n))) { good = 0; return; }
        }
        p += n;
        bytes -= n;
    }
}
/* everything, one way or the other */
static void all(void (*move)(void *, uint32_t), const struct head *h)
{
    int i;
    move((void *)DC_RAM, DC_RAM_BYTES);
    move((void *)DC_VRAM, DC_VRAM_BYTES);
    move((void *)DC_REGS, 0x10000);
    move((void *)0xa0700000u, 0x10000);
    for (i = 0; i < LISTS; i++) move((void *)(LISTS_AT + (uint32_t)i * LIST_BYTES), h->lists[i]);
    for (i = 0; i < 2; i++) if (h->ends[i]) move((void *)os_program_at(i), h->ends[i] - os_program_at(i));
    move(state_data, (uint32_t)(state_data_end - state_data));
    move(state_bss, (uint32_t)(state_bss_end - state_bss));
}
static void put_all(void *from, uint32_t bytes) { put(from, bytes); }

/* this very build: a state fits no other */
static void build_of(uint32_t out[2])
{
    const int f = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
    ssize_t n;
    out[0] = 2166136261u; out[1] = 0;
    while (f >= 0 && (n = read(f, squeezed, CHUNK)) > 0) { out[0] = (out[0] * 31) ^ sum(squeezed, (uint32_t)n); out[1] += (uint32_t)n; }
    if (f >= 0) close(f);
}
static const char *place(const char *name)
{
    static char path[2][300];
    static int which;
    const char *const folder = os_env("SA2_STATE");
    if (!folder) return NULL;
    which = !which;
    mkdir(folder, 0755);
    snprintf(path[which], sizeof path[which], "%s/%s", folder, name);
    return path[which];
}
void os_state_forget(void) { const char *const at = place("state"); if (at) unlink(at); }
/* the caller holds the interrupts' lock, and no picture is under way */
int os_state_save(const uint32_t lists[LISTS])
{
    const uint64_t began = os_us();
    struct head h = {.magic = MAGIC, .time = os_game_us()};
    const char *const beside = place("state.new");
    uint64_t written;
    if (!beside) return 0;
    file = open(beside, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (file < 0) { os_log("state: cannot write %s: %s", beside, strerror(errno)); return 0; }
    good = 1;
    gathered = total = 0;
    build_of(h.build);
    memcpy(h.lists, lists, sizeof h.lists);
    h.ends[0] = os_program_end(0); h.ends[1] = os_program_end(1);
    audio_hold(1);
    adx_hold(1);
    put_raw(&h, sizeof h);
    all(put_all, &h);
    adx_state_put(put);
    put_raw(&h, sizeof h);
    flush();
    adx_hold(0);
    audio_hold(0);
    written = os_us();
    good = good && fsync(file) == 0;
    close(file);
    file = -1;
    good = good && rename(beside, place("state")) == 0;
    if (!good) { os_log("state: not saved: %s", strerror(errno)); unlink(beside); return 0; }
    os_log("state: saved, %u KB, %u ms and %u ms for the card", (unsigned)(total / 1024), (unsigned)((written - began) / 1000), (unsigned)((os_us() - written) / 1000));
    return 1;
}
/* 1: the game is as it was. Before any sound or picture. The file is put aside first: a state that cannot go on is tried once only */
int os_state_load(void)
{
    const uint64_t began = os_us();
    struct head h, tail;
    uint32_t build[2];
    const char *const at = place("state"), *aside;
    FILE *const err = stderr;
    int i;
    if (!at) return 0;
    file = open(at, O_RDONLY | O_CLOEXEC);
    if (file < 0) return 0;
    aside = place("state.used");
    if (rename(at, aside)) { os_log("state: cannot put it aside: %s", strerror(errno)); close(file); return 0; }
    good = 1;
    gathered = taken = 0;
    build_of(build);
    get_raw(&h, sizeof h);
    if (!good || h.magic != MAGIC || memcmp(h.build, build, sizeof build)) { os_log("state: of another build, left out"); close(file); return 0; }
    for (i = 0; i < LISTS; i++) if (h.lists[i] > LIST_BYTES) good = 0;
    for (i = 0; i < 2; i++) if (h.ends[i] && !os_program_room(i, h.ends[i])) good = 0;
    if (good) all(get, &h);
    stderr = err; /* the C library's own word among the game's */
    if (good) adx_state_get(get);
    if (good) get_raw(&tail, sizeof tail);
    close(file);
    file = -1;
    if (!good || memcmp(&h, &tail, sizeof h)) { /* the memory is half another's: from the start, without it */
        os_log("state: damaged, left out");
        os_again();
    }
    __builtin___clear_cache((char *)DC_RAM, (char *)DC_RAM + DC_RAM_BYTES);
    for (i = 0; i < 2; i++) if (h.ends[i]) __builtin___clear_cache((char *)os_program_at(i), (char *)h.ends[i]);
    os_game_time(h.time);
    os_log("state: loaded in %u ms", (unsigned)((os_us() - began) / 1000));
    return 1;
}
