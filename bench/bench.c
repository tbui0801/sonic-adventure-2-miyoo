/* bench.c: draws the frames kept by SA2_KEEP with the first renderer (pvr_ref.c, slow and simple) and with the port's, compares
 * the pictures and measures both. The same program runs in qemu (instructions counted by miyoo-lab's plugin) and on a Miyoo (time). */
#define _GNU_SOURCE
#include "../port/os/os.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
void ref_draw(const struct pvr_frame *f);
void ref_written(uint32_t offset, uint32_t bytes);
static uint32_t shown[320 * 240], first[320 * 240];
void os_show(const uint32_t *p, int w, int h) { if (w <= 320) memcpy(shown, p, (size_t)w * h * 4); }
void os_show_start(int w, int h) { (void)w; (void)h; }
int os_zoom(int w, int h) { (void)h; return getenv("COARSE") ? 0 : 640 / w; }
/* what the screen would show, 640x480; a sum of it tells whether two builds draw the same */
static uint32_t panel[640 * 480];
void os_show_rows(const uint32_t *p, int w, int h, int from, int to)
{
    const int z = 640 / w;
    int y, x;
    (void)h;
    for (y = from; y < to; y++) {
        const uint32_t *const in = p + y * w;
        uint32_t *const out = panel + y * z * 640;
        if (z == 1) memcpy(out, in, 640 * 4);
        else { for (x = 0; x < w; x++) out[x * 2] = out[x * 2 + 1] = in[x]; memcpy(out + 640, out, 640 * 4); }
    }
}
void os_show_end(const uint32_t *p, int w, int h) { os_show(p, w, h); }
void os_log(const char *f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); fputc('\n', stderr); }
const char *os_env(const char *n) { return getenv(n); }
uint64_t os_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }
static void mark(int section) { syscall(9999, 4, section); syscall(9999, 1); }
static void save(const char *folder, const char *frame, const char *which, const uint32_t *p)
{
    char name[256]; FILE *f; int i;
    const char *base = strrchr(frame, '/');
    snprintf(name, sizeof name, "%s/%.5s-%s.ppm", folder, base ? base + 1 : frame, which);
    if (!(f = fopen(name, "wb"))) return;
    fprintf(f, "P6 320 240 255\n");
    for (i = 0; i < 320 * 240; i++) { const uint8_t c[3] = {(uint8_t)(p[i] >> 16), (uint8_t)(p[i] >> 8), (uint8_t)p[i]}; fwrite(c, 1, 3, f); }
    fclose(f);
}
__attribute__((weak)) void pvr_finish(void);
static void begin(const struct pvr_frame *f) { pvr_draw(f); if (pvr_finish) pvr_finish(); } /* older ones end it themselves */
int main(int n, char **a)
{
    const int times = getenv("TIMES") ? atoi(getenv("TIMES")) : 1, both = !getenv("NEW_ONLY");
    uint64_t sum = 0;
    int i, k;
    if (mmap((void *)DC_VRAM, DC_VRAM_BYTES, 3, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("memory"); return 1; }
    for (i = 1; i < n; i++) {
        uint32_t head[16], *words = NULL, total = 0, at = 0, far = 0, off = 0; uint64_t t0, t1, t2 = 0, t3 = 0, apart = 0;
        struct pvr_frame f;
        FILE *in = fopen(a[i], "rb");
        if (!in || fread(head, 4, 16, in) != 16) { printf("%s?\n", a[i]); return 1; }
        for (k = 0; k < LISTS; k++) total += head[9 + k];
        words = aligned_alloc(32, ((total + 1152) * 4 + 31) & ~31u);
        if (fread(words, 4, total + 1152, in) != total + 1152 || fread((void *)DC_VRAM, 1, DC_VRAM_BYTES, in) != DC_VRAM_BYTES) return 1;
        fclose(in);
        f.back_color = head[3]; f.fog_color = head[4]; f.fog_density = head[5]; f.palette_format = head[6]; f.texture_control = head[7]; f.alpha_test = head[8];
        for (k = 0; k < LISTS; k++) { f.list[k] = words + at; at += head[9 + k]; f.end[k] = words + at; }
        f.fog_table = words + total; f.palette = words + total + 128;
        ref_written(0, DC_VRAM_BYTES); pvr_texture_written(0, DC_VRAM_BYTES);
        if (both) {
            ref_draw(&f); mark(2 * i);
            t2 = os_us(); ref_draw(&f); t3 = os_us(); mark(0);
            memcpy(first, shown, sizeof first);
        }
        begin(&f); mark(2 * i + 1);
        t0 = os_us(); for (k = 0; k < times; k++) begin(&f); t1 = os_us(); mark(0);
        sum += t1 - t0;
        for (k = 0; both && k < 320 * 240; k++) {
            int c, most = 0;
            for (c = 0; c < 24; c += 8) { int d = abs((int)(first[k] >> c & 255) - (int)(shown[k] >> c & 255)); apart += d; if (d > most) most = d; }
            off += most > 8; far += most > 48;
        }
        if (getenv("SHOTS")) { save(getenv("SHOTS"), a[i], "new", shown); if (both) save(getenv("SHOTS"), a[i], "ref", first); }
        printf("%.5s  ref %.1f ms  new %.1f ms", strrchr(a[i], '/') ? strrchr(a[i], '/') + 1 : a[i], (t3 - t2) / 1e3, (t1 - t0) / 1e3 / times);
        if (both) printf("  average difference %.2f, pixels off by more than 8: %.2f%%, 48: %.2f%%", apart / (320 * 240 * 3.0), off / 768.0, far / 768.0);
        if (getenv("PANELS")) { char name[256]; snprintf(name, sizeof name, "%s-%d", getenv("PANELS"), i); FILE *o = fopen(name, "wb"); if (o) { fwrite(panel, 4, 640 * 480, o); fclose(o); } }
        putchar('\n'); fflush(stdout);
        free(words);
    }
    printf("new: %.1f ms a picture\n", sum / 1e3 / times / (n - 1));
    return 0;
}
