/* hardware.c: the console's libraries as the game calls them, on top of port/os. */
#include <stdlib.h>
#include <kamui.h>
#include <kamui_buffer.h>
#include <kamui_internal.h>
#include <kamui_texture.h>
#include <kamui_vertex.h>
#include <ninja.h>
#include <sg_bup.h>
#include <sg_chain.h>
#include <sg_syrtc.h>
#include <shinobi.h>
#include <string.h>
#include "os/os.h"
#include "chao_file.h"
#include "system/loader.h"

/* ---- the graphics chip's library, Kamui ---- */
volatile struct kmi_device_extension kmiDeviceExtension;
volatile struct kmi_device_extension *volatile kmiHardwareResource = &kmiDeviceExtension;
KMCURRENTLISTSTATE kmiCurrentListState;
KMDWORD kmiCurrentListType;
static KMDWORD *cursor[LISTS];
KMDWORD **kmiCurrentVertexBuff = cursor;
KMDWORD **kmiDstVertexBuffer = cursor;
static struct kmi_list_bases bases, *base_pointers[2] = {&bases, &bases};
static KMDWORD back_color;
uint32_t pictures;
unsigned sh_nowhere;

#define REGISTER(n) (*(volatile KMDWORD *)(DC_REGS + 0x8000 + (n)))
KMDWORD kmiReadRegister(KMDWORD reg) { return REGISTER(reg); }
KMINT32 kmiWriteRegister(KMDWORD reg, KMDWORD value) { REGISTER(reg) = value; return 0; }
KMDWORD kmiGetProfileInt(const char *section, const char *key, KMDWORD otherwise) { return strcmp(key, "EnableTexture16MB") ? otherwise : 1; } /* the library knows of such a board; some stages started on their own need it */
void kmiPurgeCache(void *address) {}
void kmiMemCopy8(KMDWORD *to, const KMDWORD *from, KMDWORD size) { memcpy(to, from, size & ~3u); }

static void rewind_lists(void)
{
    int i;
    for (i = 0; i < LISTS; i++) cursor[i] = (KMDWORD *)(LISTS_AT + i * LIST_BYTES);
    bases.opaque = cursor[0]; bases.opaque_modifier = cursor[1]; bases.translucent = cursor[2]; bases.translucent_modifier = cursor[3]; bases.punch_through = cursor[4];
}
void kmResetPointer(void) { rewind_lists(); }
KMDWORD kmGetCurrentVertexOffset(KMINT32 list) { return cursor[list] - (KMDWORD *)(LISTS_AT + list * LIST_BYTES); }
KMSTATUS kmSetSystemConfiguration(PKMSYSTEMCONFIGSTRUCT setup)
{
    static int once;
    if (!once) { kmiFBinit(); once = 1; }
    rewind_lists();
    setup->pBufferDesc->pCurrentPtr = cursor;
    setup->pBufferDesc->pGlobalParam = (KMDWORD *)kmiGlobalWork;
    setup->pBufferDesc->pCurrentListState = &kmiCurrentListState;
    setup->pBufferDesc->ppBuffer = base_pointers;
    kmiSystemConfig.texture_words = setup->nTextureMemorySize;
    return KMSTATUS_SUCCESS;
}
struct kmi_system_config kmiSystemConfig;
KMSTATUS kmDiscardVertexBuffer(PKMVERTEXBUFFDESC d) { return KMSTATUS_SUCCESS; }
KMSTATUS kmInitDevice(KMVIDEOMODE mode)
{
    kmiDeviceExtension.video_mode = mode;
    kmiDeviceExtension.display_mode = mode;
    kmiDeviceExtension.texture_memory_size = DC_VRAM_BYTES;
    kmiDeviceExtension.memory_alignment = 0x10000;
    kmiDeviceExtension.strip_length = 3;
    REGISTER(0x11c) = 0xff;
    return KMSTATUS_SUCCESS;
}
static void add(KMDWORD list, const void *from, KMDWORD bytes)
{
    memcpy(cursor[list], from, bytes);
    cursor[list] += bytes / 4;
}
KMSTATUS kmStartVertexStrip(PKMVERTEXBUFFDESC d) { add(kmiCurrentListState.ListType, d->pGlobalParam, kmiCurrentListState.GlobalParamSize); return KMSTATUS_SUCCESS; }
KMSTATUS kmSetVertex(PKMVERTEXBUFFDESC d, void *vertex, KMINT32 type, KMINT32 bytes) { add(kmiCurrentListState.ListType, vertex, bytes); return KMSTATUS_SUCCESS; }
KMSTATUS kmSetUserClipping(PKMVERTEXBUFFDESC d, KMINT32 list, KMINT32 x0, KMINT32 y0, KMINT32 x1, KMINT32 y1)
{
    const KMDWORD clip[8] = {1u << 29, 0, 0, 0, x0, y0, x1, y1};
    add(list, clip, sizeof clip);
    return KMSTATUS_SUCCESS;
}
KMSTATUS kmSetBackGroundPlane(void *vertices[3], KMINT32 type, KMINT32 size) { back_color = ((KMVERTEX0 *)vertices[2])->dwBaseRGB; return KMSTATUS_SUCCESS; }

static void call_back(int which)
{
    if (kmiDeviceExtension.callback[which].function) kmiDeviceExtension.callback[which].function(kmiDeviceExtension.callback[which].argument);
}
void kmiDefaultInterruptHandler(KMINT32 which) { os_log("graphics callback %d", (int)which); call_back(which); }
#define CALLBACK(name, which) KMSTATUS name(PKMCALLBACKFUNC f, void *a) { kmiDeviceExtension.callback[which].argument = a; kmiDeviceExtension.callback[which].function = f; return KMSTATUS_SUCCESS; }
CALLBACK(kmSetEORCallback, END_RENDER_CALLBACK)
CALLBACK(kmSetEndOfVertexCallback, END_VERTEX_CALLBACK)
CALLBACK(kmSetWaitVsyncCallback, WAIT_VSYNC_CALLBACK)
CALLBACK(kmSetPALEXTCallback, PAL_EXTENSION_CALLBACK)
KMSTATUS kmfSetFatalErrorCallback(PKMCALLBACKFUNC f) { return KMSTATUS_SUCCESS; }

unsigned draw_us;
void port_rate(void);
KMSTATUS kmRender(void)
{
    struct pvr_frame f;
    int i;
    call_back(END_VERTEX_CALLBACK);
    for (i = 0; i < LISTS; i++) {
        f.list[i] = (const uint32_t *)(LISTS_AT + i * LIST_BYTES);
        f.end[i] = (const uint32_t *)cursor[i];
    }
    f.back_color = back_color;
    f.fog_color = REGISTER(0xb0);
    f.fog_density = REGISTER(0xb8);
    f.fog_table = (const uint32_t *)(DC_REGS + 0x8200);
    f.palette = (const uint32_t *)(DC_REGS + 0x9000);
    f.palette_format = REGISTER(0x108);
    f.texture_control = REGISTER(0xe4);
    f.alpha_test = REGISTER(0x11c) & 255;
    static int skip = -1;
    if (skip < 0) skip = os_env("SA2_SKIP") ? atoi(os_env("SA2_SKIP")) : 0;
    if (!skip || pictures % skip == 0) {
        extern int port_overlap; /* main.c: in a stage the other core draws on while the game works out the next picture */
        const uint64_t began = os_us();
        port_rate();
        pvr_draw(&f);
        if (!port_overlap) pvr_finish();
        port_overlap = 0;
        draw_us += (unsigned)(os_us() - began);
    }
    pictures++;
    rewind_lists();
    call_back(END_RENDER_CALLBACK);
    return KMSTATUS_SUCCESS;
}
KMSTATUS kmSetFogTable(PKMFLOAT table)
{
    int i;
    for (i = 0; i < 128; i++) {
        const KMDWORD here = (KMDWORD)(long)(table[i] * 255.0F) & 255, next = (KMDWORD)(long)(table[i < 127 ? i + 1 : i] * 255.0F) & 255;
        REGISTER(0x200 + i * 4) = here << 8 | next;
    }
    return KMSTATUS_SUCCESS;
}
KMSTATUS kmSetFogDensity(KMDWORD density) { REGISTER(0xb8) = density; return KMSTATUS_SUCCESS; }
KMSTATUS kmSetFogTableColor(KMPACKEDARGB color) { REGISTER(0xb0) = color.dwPacked; return KMSTATUS_SUCCESS; }
KMSTATUS kmSetPaletteMode(KMINT32 mode) { kmiDeviceExtension.palette_mode = mode; REGISTER(0x108) = mode; return KMSTATUS_SUCCESS; }
KMSTATUS kmfGetInternalSystemMetrics(PKMISYSTEMMETRICS m) { memset(m, 0, sizeof *m); return KMSTATUS_SUCCESS; }

KMINT32 kmiCopyToFrameBuffer(KMDWORD offset, KMDWORD *from, KMDWORD size)
{
    offset &= DC_VRAM_BYTES - 1;
    if (size > DC_VRAM_BYTES - offset) size = DC_VRAM_BYTES - offset;
    memcpy((void *)(DC_VRAM + offset), from, size);
    pvr_texture_written(offset, size);
    return 0;
}
KMINT32 kmiCopyFromFrameBuffer(KMDWORD *to, KMDWORD offset, KMDWORD size) { memcpy(to, (void *)(DC_VRAM + (offset & (DC_VRAM_BYTES - 1))), size); return 0; }
KMINT32 kmiCopyFromPVRMemory(void *to, void *from, KMDWORD size) { memset(to, 0, size); return 0; }

/* ---- time and interrupts ---- */
static SYS_CHAIN_ISR chain[16];
SYCHAIN syChainAddHandler(SY_CHAIN_EVENT event, void (*call)(void *), Uint32 priority, void *arg)
{
    int i;
    if (event != SYD_CHAIN_EVENT_IML6_VBLANK) return 0;
    for (i = 0; i < 16; i++)
        if (!chain[i].usrIsr) {
            chain[i].arg = arg;
            chain[i].usrIsr = call;
            return (SYCHAIN)&chain[i];
        }
    return 0;
}
void syChainDeleteHandler(SYCHAIN which) { if (which) ((SYS_CHAIN_ISR *)which)->usrIsr = NULL; }
/* the interrupt mask: while one side has it raised, the other waits */
static __thread int mask;
int get_imask(void) { return mask; }
void set_imask(int to) { if (to && !mask) os_lock(1); if (!to && mask) os_lock(0); mask = to; }
void sound_blank(void);
void card_blank(void);
static void blank(void)
{
    int i;
    set_imask(IMASK_ALL);
    sound_blank();
    card_blank();
    for (i = 0; i < 16; i++) {
        void (*const call)(void *) = chain[i].usrIsr;
        if (call) call(chain[i].arg);
    }
    set_imask(0);
    kmiDeviceExtension.vsync_count++;
}
void hardware_start(void) { os_blanks(blank); }

Uint32 syTmrGetCount(void) { return (Uint32)(os_game_us() * 25 / 32); }
Uint32 syTmrDiffCount(Uint32 from, Uint32 to) { return to - from; }
Uint32 syTmrCountToMicro(Uint32 count) { return (Uint32)((unsigned long long)count * 32 / 25); }
Uint32 syTmrMicroToCount(Uint32 micro) { return (Uint32)((unsigned long long)micro * 25 / 32); }
static Uint32 general_count, general_running;
static unsigned long long general_from;
static Uint32 general(void) { return general_running ? general_count + (Uint32)((os_game_us() - general_from) * 25 / 2) : general_count; }
Uint32 syTmrGenGetCount(void) { return general(); }
void syTmrGenSetClock(SY_TMR_CLOCK clock) {}
void syTmrGenSetCount(Uint32 count) { general_count = count; general_from = os_game_us(); }
void syTmrGenStart(void) { general_from = os_game_us(); general_running = 1; }
void syTmrGenStop(void) { general_count = general(); general_running = 0; }
Sint32 syRtcGetDate(SYS_RTC_DATE *date)
{
    int d[6];
    os_date(d);
    memset(date, 0, sizeof *date);
    date->year = d[0]; date->month = d[1]; date->day = d[2]; date->hour = d[3]; date->minute = d[4]; date->second = d[5];
    return 0;
}
void port_stop(const char *what, const char *name, Uint32 number);
Sint32 syCfgGetLanguage(Sint32 *language) { *language = SYD_CFG_ENGLISH; return 0; }
Sint32 syCfgGetSoundMode(Sint32 *mode) { *mode = 1; return 0; }
Sint32 syCfgGetIndividualID(Sint8 *id) { memset(id, 0, 6); return 0; }
SYE_CBL syCblCheck(void) { return SYE_CBL_VGA; }
SYE_CBL_CABLE syCblCheckCable(void) { return SYE_CBL_CABLE_VGA; }
void syBtExit(void) { os_exit(0); }

/* the game reads a stage, a menu or a Chao area from the disc, as SH-4 code, into one of two places in memory. The same program built for
 * this processor (build/programs) is loaded beside it, and its head goes over the disc's. */
#define AREA_SLOT ((Uint8 *)0x8c9c0000)
static char program[32]; /* the last one read, as its file is called here */
void syCacheOCWB(void *address, Uint32 size)
{
    const int area = address == AREA_SLOT;
    const void *head;
    if ((!area && address != STAGE_SLOT) || !program[0]) return;
    head = os_program(program, area);
    if (!head) port_stop("NO PROGRAM", program, 0);
    if (memcmp(address, head, 8) != 0) port_stop("OTHER PROGRAM", program, 0);
    memcpy(address, head, area ? sizeof(struct chao_area_head) : sizeof(struct stage_overlay));
    os_log("program %s", program);
    program[0] = 0;
}
/* whether a file of the disc is such a program; its name goes to program */
static int is_program(const char *name)
{
    char lower[32];
    unsigned n;
    for (n = 0; name[n] && name[n] != '.' && n < sizeof lower - 1; n++) lower[n] = (char)(name[n] >= 'A' && name[n] <= 'Z' ? name[n] + 32 : name[n]);
    lower[n] = 0;
    if (!os_has_program(lower)) return 0;
    strcpy(program, lower);
    return 1;
}
void syCacheICI_P2_(void) {}

/* ---- the disc ---- */
struct open_file { int file; Sint32 size, sector; char path[96]; };
static struct open_file handles[16];
static char folder[64];
Sint32 gdFsInit(Sint32 files, void *work, Sint32 entries, void *directory) { folder[0] = 0; return GDD_ERR_OK; }
Sint32 gdFsChangeDir(const char *name)
{
    char to[sizeof folder];
    if (strcmp(name, "..") == 0) {
        char *const last = strrchr(folder, '/');
        if (last) *last = 0; else folder[0] = 0;
        return GDD_ERR_OK;
    }
    if (strlen(folder) + strlen(name) + 2 > sizeof folder) return GDD_ERR_NOTFOUND;
    if (name[0] == '/') strcpy(to, name + 1);
    else { strcpy(to, folder); if (to[0]) strcat(to, "/"); strcat(to, name); }
    if (!os_has_folder(to)) return GDD_ERR_NOTFOUND;
    strcpy(folder, to);
    return GDD_ERR_OK;
}
GDFS gdFsOpen(const char *name, GDFS_DIRREC directory)
{
    int i, file;
    Sint32 size;
    file = os_open(folder, name, &size);
    if (os_env("SA2_FILES") || file < 0) os_log("%s %s", file < 0 ? "no file" : "file", name);
    if (file < 0) return NULL;
    is_program(name);
    for (i = 0; i < 16; i++)
        if (!handles[i].file) {
            handles[i].file = file;
            handles[i].size = size;
            handles[i].sector = 0;
            snprintf(handles[i].path, sizeof handles[i].path, "%s/%s", folder, name);
            return (GDFS)&handles[i];
        }
    os_close(file);
    return NULL;
}
/* after a state came back: its files are open no more */
void hardware_restored(void)
{
    int i;
    Sint32 size;
    for (i = 0; i < 16; i++) if (handles[i].file) { handles[i].file = os_open("", handles[i].path, &size); if (handles[i].file < 0) handles[i].file = 0; }
}
void gdFsClose(GDFS g) { struct open_file *h = (struct open_file *)g; if (h && h->file) { os_close(h->file); h->file = 0; } }
Bool gdFsGetFileSize(GDFS g, Sint32 *size) { struct open_file *h = (struct open_file *)g; if (!h) return FALSE; *size = h->size; return TRUE; }
Bool gdFsGetFileSctSize(GDFS g, Sint32 *size) { struct open_file *h = (struct open_file *)g; if (!h) return FALSE; *size = (h->size + 2047) / 2048; return TRUE; }
Sint32 gdFsRead(GDFS g, Sint32 sectors, void *to)
{ struct open_file *h = (struct open_file *)g;
    const Sint32 left = h ? (h->size + 2047) / 2048 - h->sector : 0;
    Sint32 got;
    if (!h) return GDD_ERR_ILLHNDL;
    if (sectors > left) sectors = left;
    if (sectors <= 0) return GDD_ERR_OK;
    got = os_read(h->file, h->sector * 2048, to, sectors * 2048);
    if (got < sectors * 2048) memset((char *)to + got, 0, sectors * 2048 - got);
    h->sector += sectors;
    return GDD_ERR_OK;
}
Sint32 gdFsSeek(GDFS g, Sint32 sector, Sint32 type)
{ struct open_file *h = (struct open_file *)g;
    if (!h) return GDD_ERR_ILLHNDL;
    h->sector = type == 0 ? sector : type == 1 ? h->sector + sector : (h->size + 2047) / 2048 + sector;
    return GDD_ERR_OK;
}
Sint32 gdFsTell(GDFS g) { struct open_file *h = (struct open_file *)g; return h ? h->sector : 0; }
Sint32 gdFsGetStat(GDFS g) { struct open_file *h = (struct open_file *)g; return h ? GDD_STAT_COMPLETE : GDD_ERR_ILLHNDL; }

/* ---- the controller ---- */
static PDS_PERIPHERAL pads[24];
static PDS_PERIPHERALINFO pad_infos[24];
/* SA2_KEYS=up:200-900,a:400-410 presses buttons by itself, from one picture to another, for tests; a:400-900/50 presses it again and again, every 50 */
extern unsigned pictures;
static unsigned keys_written(void)
{
    static const struct { const char *name; unsigned bit; } names[] = {{"up", B_UP}, {"down", B_DOWN}, {"left", B_LEFT}, {"right", B_RIGHT}, {"a", B_A}, {"b", B_B}, {"x", B_X}, {"y", B_Y},
        {"start", B_START}, {"l1", B_L1}, {"r1", B_R1}, {"l2", B_L2}, {"r2", B_R2}, {"select", B_SELECT}};
    static struct { unsigned bit, from, to, every; } keys[64];
    static int count = -1;
    unsigned on = 0;
    int i, k;
    if (count < 0) {
        const char *p = os_env("SA2_KEYS");
        for (count = 0; p && *p && count < 64;) {
            char name[8] = "";
            unsigned from, to, every = 0;
            if (sscanf(p, "%7[a-z0-9]:%u-%u/%u", name, &from, &to, &every) < 3) break;
            for (k = 0; k < (int)(sizeof names / sizeof *names); k++) if (!strcmp(name, names[k].name)) { keys[count].bit = names[k].bit; keys[count].from = from; keys[count].every = every; keys[count++].to = to; }
            p = strchr(p, ',');
            if (p) p++;
        }
    }
    for (i = 0; i < count; i++) if (pictures >= keys[i].from && pictures < keys[i].to && (!keys[i].every || (pictures - keys[i].from) % keys[i].every < 4)) on |= keys[i].bit;
    return on;
}

/* A thumb leaving the cross from a slant lifts one way a moment before the other, and the game would turn the player to the way that is left.
 * So the slant holds until the other way has stayed on its own for a while; if that goes too, the player never turned. */
#define SLANT_US 70000u
static unsigned cross(unsigned now)
{
    static unsigned slant, waiting;
    static uint64_t since;
    static int test = -1;
    if (test < 0) test = os_env("SA2_SKIP") != NULL; /* runs faster than the clock: a picture for a thirtieth */
    const unsigned ways = now & (B_UP | B_DOWN | B_LEFT | B_RIGHT);
    const uint64_t time = test ? pictures * 33333ull : os_us();
    if (ways & (B_UP | B_DOWN) && ways & (B_LEFT | B_RIGHT)) { slant = ways; waiting = 0; return now; }
    if (!ways || !slant || (ways & slant) != ways) { slant = waiting = 0; return now; }
    if (!waiting) { waiting = 1; since = time; }
    if (time - since < SLANT_US) return now | slant;
    slant = waiting = 0;
    return now;
}

/* for a menu of our own over the game: what is held, and whether the game is to see none of it */
unsigned port_buttons, port_pad_taken;
unsigned port_held(void) { return os_buttons() | keys_written(); }
void port_speed_buttons(unsigned held, int taken);
void pdExecPeripheralServer(void)
{
    /* by letter, as the game shows them on the screen: A jumps, B acts */
    static const struct { unsigned from; Uint32 to; } map[] = {{B_A, PDD_DGT_TA}, {B_B, PDD_DGT_TB}, {B_X, PDD_DGT_TX}, {B_Y, PDD_DGT_TY}, {B_START, PDD_DGT_ST},
        {B_L1, PDD_DGT_TL}, {B_L2, PDD_DGT_TL}, {B_R1, PDD_DGT_TR}, {B_R2, PDD_DGT_TR}};
    const unsigned held = os_buttons() | keys_written(), now = cross(port_pad_taken ? 0 : held);
    PDS_PERIPHERAL *p = &pads[0];
    Uint32 on = 0;
    unsigned i;
    port_buttons = held;
    port_speed_buttons(held, port_pad_taken);
    for (i = 0; i < 24; i++) { pads[i].info = &pad_infos[i]; pads[i].name = ""; }
    for (i = 0; i < sizeof map / sizeof *map; i++) if (now & map[i].from) on |= map[i].to;
    p->support = PDD_DEV_SUPPORT_AY1 | PDD_DEV_SUPPORT_AX1 | PDD_DEV_SUPPORT_AL | PDD_DEV_SUPPORT_AR | PDD_DEV_SUPPORT_TX | PDD_DEV_SUPPORT_TY |
                 PDD_DEV_SUPPORT_ST | PDD_DEV_SUPPORT_TA | PDD_DEV_SUPPORT_TB | 0xf0;
    p->id = PDD_DEVTYPE_CONTROLLER;
    pad_infos[0].type = PDD_DEVTYPE_CONTROLLER;
    pads[PDD_PORT_A1].id = pad_infos[PDD_PORT_A1].type = PDD_DEVTYPE_STORAGE | PDD_DEVTYPE_LCD | PDD_DEVTYPE_TIMER; /* card.c's */
    p->old = p->on;
    p->on = on;
    p->off = ~on;
    p->press = on & ~p->old;
    p->release = p->old & ~on;
    p->l = on & PDD_DGT_TL ? 255 : 0;
    p->r = on & PDD_DGT_TR ? 255 : 0;
    /* the cross is the stick; both ways at once must not push it past its reach */
    p->x1 = now & B_LEFT ? -127 : now & B_RIGHT ? 127 : 0;
    p->y1 = now & B_UP ? -127 : now & B_DOWN ? 127 : 0;
    if (p->x1 && p->y1) { p->x1 = p->x1 * 45 / 64; p->y1 = p->y1 * 45 / 64; }
}
const PDS_PERIPHERAL *pdGetPeripheral(Uint32 port) { if (!pads[0].info) pdExecPeripheralServer(); return &pads[port < 24 ? port : 23]; }
const PDS_PERIPHERALINFO *pdGetPeripheralInfo(Uint32 port) { if (!pads[0].info) pdExecPeripheralServer(); return &pad_infos[port < 24 ? port : 23]; }

/* a stage is cleared: its rings go to the Chao world's Black Market (chao_market.inc), and new things come in there */
void port_bank_rings(int rings)
{
    struct chao_file f;
    memset(&f, 0, sizeof f);
    if (!os_card_read(".chao", &f, 0, sizeof f)) { memset(&f, 0, sizeof f); os_card_read(".chao", &f, 0, 4); }
    if (f.mark != 'C') memset(&f, 0, sizeof f);
    f.mark = 'C'; f.stock++; f.sold = 0;
    if (rings > 0) f.rings += rings;
    if (f.rings > CHAO_RINGS_MOST) f.rings = CHAO_RINGS_MOST;
    os_log("%d rings banked: %d", rings, f.rings);
    os_card_write(".chao", &f, sizeof f);
}

/* ---- what the decompilation's own Dreamcast port adds ---- */
Float port_view_x(Float x) { return x; }
Float port_wide_x(Float x) { return x; }
Float port_wide_anchor, port_view_aspect = 1.0F;
int cart_chunk_streams_valid(const Uint8 *model, Uint32 size, Uint32 vertices, Uint32 polygons) { return 1; }
Int port_wide, port_pillarbox, port_wide_cover;
int present_first, readout_timing;
void task_timed(struct task *task, void (*call)(struct task *task), int draw) { call(task); }
void port_stop(const char *what, const char *name, Uint32 number)
{
    os_log("the game stops: %s %s %d", what ? what : "", name ? name : "", (int)number);
    os_exit(4);
}
