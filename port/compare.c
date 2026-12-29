/* compare.c: SA2_COMPARE=FILE runs this build's copy of functions on written inputs, for tools/compare.py to set beside
 * the disc's own. Each record: the function's name, its integers, floats, matrix and 256 bytes of memory at SCRATCH. */
#include "miyoo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "compare.h"
#include "os/os.h"
#include "sh4c.h"
#define SCRATCH 0x0c600000u
struct record { char name[40]; u32 i[6]; float f[8]; float xf[16]; u32 memory[64]; };
typedef u32 (*int_function)(u32, u32, u32, u32, u32, u32, float, float, float, float, float, float, float, float);
typedef float (*float_function)(u32, u32, u32, u32, u32, u32, float, float, float, float, float, float, float, float);
void njInitMatrix(void *, int, int);
int compare_run(const char *path)
{
    FILE *in = fopen(path, "rb"), *out = fopen("build/compare.out", "wb");
    struct record r;
    if (!in || !out) return 1;
    while (fread(&r, sizeof r, 1, in) == 1) {
        int n;
        for (n = 0; compare_table[n].name && strcmp(compare_table[n].name, r.name); n++) { }
        if (!compare_table[n].name) { os_log("no %s", r.name); return 1; }
        if (!compare_table[n].at) { memset(r.xf, 0xff, sizeof r.xf); r.name[39] = 1; fwrite(&r, sizeof r, 1, out); continue; } /* only ever inlined here */
        njInitMatrix((void *)(SCRATCH + 0x1000), 16, 0);
        memcpy((void *)SCRATCH, r.memory, sizeof r.memory);

        memcpy(sh_xf(), r.xf, sizeof r.xf);
        if (compare_table[n].kind == 'f') r.f[0] = ((float_function)compare_table[n].at)(r.i[0], r.i[1], r.i[2], r.i[3], r.i[4], r.i[5], r.f[0], r.f[1], r.f[2], r.f[3], r.f[4], r.f[5], r.f[6], r.f[7]);
        else r.i[0] = ((int_function)compare_table[n].at)(r.i[0], r.i[1], r.i[2], r.i[3], r.i[4], r.i[5], r.f[0], r.f[1], r.f[2], r.f[3], r.f[4], r.f[5], r.f[6], r.f[7]);
        memcpy(r.memory, (void *)SCRATCH, sizeof r.memory);
        memcpy(r.xf, sh_xf(), sizeof r.xf);
        fwrite(&r, sizeof r, 1, out);
        fflush(out);
    }
    fclose(in); fclose(out);
    return 0;
}
