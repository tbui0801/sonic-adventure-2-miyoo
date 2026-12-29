/* adx_test.c: the stream player alone, on the computer: every file of the disc's voices and music, decoded to its end.
 * cc -fsanitize=address,undefined tests/adx_test.c -o build/adx_test && build/adx_test disc/files/SONIC2 [STEP] */
#include <assert.h>
#include <fcntl.h>
#include <glob.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../port/os/adx.c"
static const char *root;
void os_log(const char *f, ...) { va_list a; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
int os_open(const char *dir, const char *name, int32_t *size) { char p[512]; int f; (void)dir; snprintf(p, sizeof p, "%s/%s", root, name); f = open(p, O_RDONLY); if (f >= 0) *size = (int32_t)lseek(f, 0, SEEK_END); return f; }
int32_t os_read(int f, int32_t at, void *to, int32_t n) { return (int32_t)pread(f, to, (size_t)n, at); }
void os_close(int f) { close(f); }
static int bad;
static void whole(const char *name, int at, int bytes, const char *keep)
{
    static int16_t out[CHUNK][2];
    struct stream *s = &streams[0];
    int n, total = 0;
    double sum = 0;
    FILE *f = keep ? fopen(keep, "wb") : NULL;
    s->file = s->file ? s->file : -1;
    if (!open_stream(s, name, at, bytes)) { bad++; return; }
    s->loop = 0;
    while ((n = s->kind >= 0x10 ? decode_ahx(s, out) : decode_adx(s, out)) > 0) { total += n; for (int i = 0; i < n; i++) sum += (double)out[i][0] * out[i][0]; if (f) fwrite(out, 4, (size_t)n, f); }
    if (f) fclose(f);
    if (total != s->total) { bad++; if (bad < 20) printf("%s at %d: %d of %d samples\n", name, at, total, s->total); }
    if (keep) printf("%s: %d Hz, %.1f s, loudness %.0f\n", name, s->own_rate, (double)total / s->own_rate, sqrt(sum / (total + 1)));
}
int main(int argc, char **argv)
{
    const int step = argc > 2 ? atoi(argv[2]) : 1;
    int32_t size, head[2], (*table)[2];
    int f, i;
    glob_t g;
    root = argv[1];
    f = os_open("", "EVENT_ADX_E.AFS", &size);
    os_read(f, 0, head, 8);
    table = malloc((size_t)head[1] * 8);
    os_read(f, 8, table, head[1] * 8);
    whole("EVENT_ADX_E.AFS", table[0][0], table[0][1], "build/voice.raw");
    for (i = 0; i < head[1]; i += step) whole("EVENT_ADX_E.AFS", table[i][0], table[i][1], NULL);
    printf("%d voices, %d wrong\n", (head[1] + step - 1) / step, bad);
    { char p[512]; snprintf(p, sizeof p, "%s/*.ADX", root); glob(p, 0, NULL, &g); }
    for (i = 0; i < (int)g.gl_pathc; i += step) whole(strrchr(g.gl_pathv[i], '/') + 1, 0, 0, NULL);
    printf("%d music files, %d wrong in all\n", (int)g.gl_pathc, bad);
    return bad != 0;
}
