/* sound.c: Sega's sound library (sdk/sound) talks to the sound chip here, and the game's streams (CRI's ADXT) to our own player. */
#include <cri_adxf.h>
#include <cri_adxt.h>
#include <machine.h>
#include <ninja.h>
#include <sd_work.h>
#include <sg_syg2.h>
#include <shinobi.h>
#include <string.h>
#include "os/os.h"
#include "os/sound.h"

/* ---- the bus ---- */
static inline Sint32 stride(SYE_G2_ADR_MODE mode, Sint32 width) { return mode == SYE_G2_ADR_MODE_ADD ? width : mode == SYE_G2_ADR_MODE_SUB ? -width : 0; }
static void copy(Uint8 *to, const Uint8 *from, Sint32 width, Sint32 count, SYE_G2_ADR_MODE from_mode, SYE_G2_ADR_MODE to_mode)
{
    const Sint32 to_step = stride(to_mode, width), from_step = stride(from_mode, width);
    __sync_synchronize();
    if (to_step == width && from_step == width) memcpy(to, from, width * count);
    else for (; count > 0; count--, to += to_step, from += from_step) {
        if (width == 4) *(volatile Uint32 *)to = *(const volatile Uint32 *)from;
        else memcpy(to, from, width);
    }
    __sync_synchronize();
}
/* where an address of the bus is in the chip's memory, NULL elsewhere */
static Uint8 *in_memory(const void *address)
{
    const Uint32 at = (Uint32)address & 0x1fffffff;
    return at >= 0x00800000 && at < 0x00800000 + AICA_RAM ? aica_ram + (at - 0x00800000) : NULL;
}
#define IS_RESET(address) (((Uint32)(address) & 0x1fffffff) == 0x00702c00)
SYE_G2_ERR syG2Read(void *from, void *to, SYE_G2_DATA_WIDTH width, Sint32 count, SYE_G2_ADR_MODE from_mode, SYE_G2_ADR_MODE to_mode)
{
    const Uint8 *const at = in_memory(from);
    if (at) copy(to, at, width, count, from_mode, to_mode);
    else {
        memset(to, 0, width);
        if (IS_RESET(from)) *(Uint8 *)to = (Uint8)aica_held();
    }
    return SYE_G2_ERR_NOTHING;
}
SYE_G2_ERR syG2Write(void *from, void *to, SYE_G2_DATA_WIDTH width, Sint32 count, SYE_G2_ADR_MODE from_mode, SYE_G2_ADR_MODE to_mode)
{
    Uint8 *const at = in_memory(to);
    if (at) copy(at, from, width, count, from_mode, to_mode);
    else if (IS_RESET(to)) aica_reset(*(Uint8 *)from & 1);
    return SYE_G2_ERR_NOTHING;
}
/* one transfer at a time: its bytes move at once, and its end is told at the next blank or by the library's server */
static struct { void *to, *from; Sint32 size; SYE_G2_CALLBACK_FUNC call; void *arg; volatile int ended; } dma;
SYE_G2_ERR syG2DmaOpen(SYG2DMA *handle, SYE_G2_DMA_TYPE type) { *handle = (SYG2DMA)&dma; return SYE_G2_ERR_NOTHING; }
SYE_G2_ERR syG2DmaClose(SYG2DMA handle) { return SYE_G2_ERR_NOTHING; }
SYE_G2_ERR syG2DmaSetPrm(SYG2DMA handle, void *to, void *from, Sint32 size, SYE_G2_DMA_DIR dir, Bool transfer, Bool suspend, SYE_G2_CALLBACK_FUNC call, void *arg)
{
    dma.to = to; dma.from = from; dma.size = size; dma.call = call; dma.arg = arg;
    return SYE_G2_ERR_NOTHING;
}
SYE_G2_ERR syG2DmaTrigger(SYG2DMA handle, SYE_G2_DMA_TRIGGER trigger)
{
    if (dma.ended) return SYE_G2_ERR_DMA_BUSY;
    syG2Write(dma.from, dma.to, SYE_G2_DATA_WIDTH_8BIT, dma.size, SYE_G2_ADR_MODE_ADD, SYE_G2_ADR_MODE_ADD);
    dma.ended = 1;
    return SYE_G2_ERR_NOTHING;
}
SYE_G2_ERR syG2DmaIsBusy(SYG2DMA handle, Bool *busy) { *busy = FALSE; return SYE_G2_ERR_NOTHING; }
void syG2DmaEndIntrruptHandler(void *arg)
{
    if (!dma.ended) return;
    dma.ended = 0;
    if (dma.call) dma.call(dma.arg);
}
void sound_blank(void) { syG2DmaEndIntrruptHandler(NULL); }

/* ---- the streams ---- */
#define STREAM(a) ((int)(a) - 0x5000)
static int made;
static struct { Sint32 at, bytes; } *voices;
static Sint32 voice_count;
static char voice_file[32];
static int levels[STREAMS];
Sint32 ADXF_LoadPartition(Sint32 id, char *name, void *info, Sint32 files)
{
    Sint32 size, head[2];
    const int file = os_open("SONIC2", name, &size);
    if (file < 0) { os_log("no voices: %s", name); return ADXF_ERR_FATAL; }
    os_read(file, 0, head, 8);
    if (voices) syFree(voices);
    voices = syMalloc(head[1] * 8);
    voice_count = voices ? head[1] : 0;
    if (voices) os_read(file, 8, voices, voice_count * 8);
    os_close(file);
    strncpy(voice_file, name, sizeof voice_file - 1);
    return ADXF_ERR_OK;
}
void ADXT_Init(void) { made = 0; }
void ADXT_Finish(void) {}
void ADXT_EntryErrFunc(void (*call)(void *, char *), void *arg) {}
void ADXT_SetAutoRcvr(ADXT a, Sint32 mode) {}
void ADXT_SetSvrFreq(ADXT a, Sint32 frequency) {}
ADXT ADXT_Create(Sint32 channels, void *work, Sint32 size) { const int n = made++ % STREAMS; levels[n] = 0; adx_volume(n, 0); return (ADXT)(0x5000 + n); }
void ADXT_Destroy(ADXT a) { if (a) adx_stop(STREAM(a)); }
void ADXT_StartFname(ADXT a, char *name) { os_log("music %s", name); adx_play(STREAM(a), name, 0, 0); }
void ADXT_StartAfs(ADXT a, Sint32 partition, Sint32 file)
{
    if (file < 0 || file >= voice_count) { adx_stop(STREAM(a)); return; }
    adx_play(STREAM(a), voice_file, voices[file].at, voices[file].bytes);
}
void ADXT_Stop(ADXT a) { adx_stop(STREAM(a)); }
void ADXT_Pause(ADXT a, Sint32 on) { adx_pause(STREAM(a), on); }
Sint32 ADXT_GetStat(ADXT a)
{
    static const Sint32 stat[4] = {ADXT_STAT_STOP, ADXT_STAT_PREP, ADXT_STAT_PLAYING, ADXT_STAT_PLAYEND};
    return stat[adx_state(STREAM(a)) & 3];
}
void ADXT_GetTime(ADXT a, Sint32 *count, Sint32 *scale) { adx_time(STREAM(a), count, scale); }
void ADXT_SetOutVol(ADXT a, Sint32 volume) { levels[STREAM(a)] = volume; adx_volume(STREAM(a), volume); }
Sint32 ADXT_GetOutVol(ADXT a) { return levels[STREAM(a)]; }
