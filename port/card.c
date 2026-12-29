/* card.c: a memory card in the first socket: 200 blocks of 512 bytes, its files kept in a folder as they are on a real card (.VMS). */
#include <sg_bup.h>
#include <shinobi.h>
#include <string.h>
#include "os/os.h"
#define BLOCK 512
#define CARD_BLOCKS 200

static BU_COMPLETECALLBACK completed;
static BU_PROGRESSCALLBACK progressed;
static Uint32 parameter;
static int running, seen, mounted, listed;
static Sint32 last_error;
/* the one command under way */
static struct { volatile Sint32 op; int step; char name[16]; void *to; const void *from; Uint32 first, blocks; } job;

static Sint32 blocks_of(const char *name) { const Sint32 n = os_card_size(name); return n < 0 ? BUD_ERR_FILE_NOT_FOUND : (n + BLOCK - 1) / BLOCK; }
static Sint32 free_blocks(void)
{
    char name[16];
    Sint32 n = CARD_BLOCKS, i;
    for (i = 0; os_card_name(i, name, sizeof name); i++) n -= blocks_of(name);
    return n < 0 ? 0 : n;
}
static Sint32 no_card(Sint32 drive) { return drive || !mounted ? BUD_ERR_NO_DISK : job.op ? BUD_ERR_BUSY : 0; }
static Sint32 queue(Sint32 op, Sint32 drive, const char *name, void *to, const void *from, Uint32 first, Uint32 blocks)
{
    const Sint32 e = op == BUD_OP_MOUNT ? drive ? BUD_ERR_NO_DISK : 0 : no_card(drive);
    if (e) return e;
    memset(job.name, 0, sizeof job.name);
    if (name) strncpy(job.name, name, 12);
    job.to = to; job.from = from; job.first = first; job.blocks = blocks; job.step = 0;
    job.op = op;
    return 0;
}
static Sint32 perform(void)
{
    const Sint32 has = blocks_of(job.name);
    switch (job.op) {
    case BUD_OP_LOADFILE: case BUD_OP_LOADFILEEX:
        if (has < 0) return has;
        return os_card_read(job.name, job.to, job.first * BLOCK, job.blocks * BLOCK) ? 0 : BUD_ERR_FILE_BROKEN;
    case BUD_OP_SAVEFILE: case BUD_OP_SAVEEXECFILE:
        if ((Sint32)job.blocks > free_blocks() + (has > 0 ? has : 0)) return BUD_ERR_DISK_FULL;
        return os_card_write(job.name, job.from, job.blocks * BLOCK) ? 0 : BUD_ERR_WRITE_ERROR;
    case BUD_OP_REWRITEEXECFILE: case BUD_OP_REWRITEFILE: {
        Uint8 *all;
        Sint32 e = BUD_ERR_WRITE_ERROR;
        if (has < 0) return has;
        if ((Sint32)(job.first + job.blocks) > has) return BUD_ERR_INVALID_PARAM;
        all = syMalloc(has * BLOCK);
        if (!all) return BUD_ERR_GENERIC;
        if (os_card_read(job.name, all, 0, has * BLOCK)) {
            memcpy(all + job.first * BLOCK, job.from, job.blocks * BLOCK);
            if (os_card_write(job.name, all, has * BLOCK)) e = 0;
        }
        syFree(all);
        return e;
    }
    case BUD_OP_DELETEFILE: return has < 0 ? has : os_card_delete(job.name) ? 0 : BUD_ERR_CANNOT_DELETE;
    default: return 0;
    }
}
/* from the blank: a card comes in, and a command goes on: first its progress, then its work and its end */
void card_blank(void)
{
    if (!running) return;
    if (!seen && completed) { seen = 1; completed(0, BUD_OP_CONNECT, BUD_CAPACITY_1MB, parameter); return; }
    if (!job.op) return;
    if (job.op != BUD_OP_MOUNT && job.step < 8) { if (progressed) progressed(0, job.op, job.step, 8); job.step++; return; }
    {
        const Sint32 op = job.op;
        last_error = perform();
        if (op == BUD_OP_MOUNT) mounted = 1;
        job.op = BUD_OP_NOP;
        if (completed) completed(0, op, last_error, parameter);
    }
}

Sint32 buInit(Sint32 capacity, Sint32 drives, void *workspace, void (*initialized)(void))
{
    seen = mounted = workspace != NULL; /* with room for its lists a card is read at once; without, the game gives it when the card comes in */
    job.op = BUD_OP_NOP;
    running = 1;
    if (initialized) initialized();
    return 0;
}
Sint32 buExit(void) { if (job.op) return BUD_ERR_BUSY; return buExitForce(); }
Sint32 buExitForce(void) { running = seen = mounted = 0; job.op = BUD_OP_NOP; completed = NULL; progressed = NULL; return 0; }
void buExecServer(void) {}
void buSetCompleteCallback(BU_COMPLETECALLBACK call) { completed = call; }
void buSetProgressCallback(BU_PROGRESSCALLBACK call) { progressed = call; }
void buSetCallbackParam(Uint32 argument) { parameter = argument; }
Sint32 buIsReady(Sint32 drive) { return drive == 0 && mounted; }
Sint32 is_multi_bank(Sint32 drive) { return 0; }
/* the game waits by asking this. A command is over only when the game's own callback, in the blank, is: the blank holds the mask till then */
Sint32 buStat(Sint32 drive)
{
    const int mask = get_imask();
    int busy;
    set_imask(IMASK_ALL);
    busy = drive == 0 && job.op;
    set_imask(mask);
    if (busy && !mask) os_sleep_us(200);
    return busy ? BUD_STAT_BUSY : 0;
}
Sint32 buGetLastError(Sint32 drive) { return drive ? BUD_ERR_NO_DISK : last_error; }
Sint32 buMountDisk(Sint32 drive, void *workspace, Sint32 size) { return queue(BUD_OP_MOUNT, drive, NULL, NULL, NULL, 0, 0); }
Sint32 buUnmount(Sint32 drive) { if (drive) return BUD_ERR_NO_DISK; if (job.op) return BUD_ERR_BUSY; mounted = 0; return 0; }
Sint32 buDeleteFile(Sint32 drive, const char *name) { return queue(BUD_OP_DELETEFILE, drive, name, NULL, NULL, 0, 0); }
Sint32 buDefragDisk(Sint32 drive, void *workspace) { return queue(BUD_OP_DEFRAGDISK, drive, NULL, NULL, NULL, 0, 0); }
Sint32 buLoadFile(Sint32 drive, const char *name, void *to, Uint32 blocks) { return queue(BUD_OP_LOADFILE, drive, name, to, NULL, 0, blocks); }
Sint32 buLoadFileEx(Sint32 drive, const char *name, void *to, Uint32 first, Uint32 blocks) { return queue(BUD_OP_LOADFILEEX, drive, name, to, NULL, first, blocks); }
Sint32 buSaveFile(Sint32 drive, const char *name, const void *from, Uint32 blocks, BUS_TIME *time, Uint32 flags) { return queue(BUD_OP_SAVEFILE, drive, name, NULL, from, 0, blocks); }
Sint32 buSaveExecFile(Sint32 drive, const char *name, const void *from, Uint32 blocks, BUS_TIME *time, Uint32 flags) { return queue(BUD_OP_SAVEEXECFILE, drive, name, NULL, from, 0, blocks); }
Sint32 buRewriteExecFile(Sint32 drive, const char *name, const void *from, Uint32 first, Uint32 blocks) { return queue(BUD_OP_REWRITEEXECFILE, drive, name, NULL, from, first, blocks); }
Sint32 buGetDiskFree(Sint32 drive, Sint32 kind) { const Sint32 e = no_card(drive); return e ? e : free_blocks(); }
Sint32 buGetDiskInfo(Sint32 drive, BUS_DISKINFO *info)
{
    const Sint32 e = no_card(drive);
    if (e) return e;
    memset(info, 0, sizeof *info);
    info->total_blocks = 256;
    info->total_user_blocks = CARD_BLOCKS;
    info->free_blocks = info->free_user_blocks = (Uint16)free_blocks();
    info->total_exe_blocks = 128;
    info->free_exe_blocks = info->free_blocks < 128 ? info->free_blocks : 128;
    info->block_size = BLOCK;
    return 0;
}
static Sint32 list(Sint32 drive, char *name)
{
    char found[16];
    const Sint32 e = no_card(drive);
    if (e) return e;
    if (!os_card_name(listed, found, sizeof found)) return BUD_ERR_FILE_NOT_FOUND;
    listed++;
    strcpy(name, found);
    return 0;
}
Sint32 buFindFirstFile(Sint32 drive, char *name) { listed = 0; return list(drive, name); }
Sint32 buFindNextFile(Sint32 drive, char *name) { return list(drive, name); }
Sint32 buFindExecFile(Sint32 drive, char *name) { const Sint32 e = no_card(drive); return e ? e : BUD_ERR_FILE_NOT_FOUND; }
Sint32 buIsExistFile(Sint32 drive, const char *name) { const Sint32 e = no_card(drive), n = e ? e : blocks_of(name); return n < 0 ? n : 0; }
Sint32 buGetFileSize(Sint32 drive, const char *name) { const Sint32 e = no_card(drive); return e ? e : blocks_of(name); }
Sint32 buGetFileInfo(Sint32 drive, const char *name, BUS_FILEINFO *info)
{
    const Sint32 n = buGetFileSize(drive, name);
    if (n < 0) return n;
    memset(info, 0, sizeof *info);
    info->blocks = (Uint16)n;
    info->filesize = (Uint32)n * BLOCK;
    return 0;
}

/* ---- a file as cards keep it: comments, an icon, the data ---- */
struct image { char vms_comment[16], btr_comment[32]; Uint8 game_name[16]; Uint16 icon_num, icon_speed, visual_type, crc; Uint32 save_size; Uint8 zero[20]; Uint8 palette[32]; };
static const Uint16 visuals[4] = {0, 8064, 4544, 2048};
Uint16 buCalcCRC(const void *buffer, Uint32 size)
{
    const Uint8 *p = buffer;
    Uint32 crc = 0;
    int i;
    while (size--) { crc ^= (Uint32)*p++ << 8; for (i = 0; i < 8; i++) crc = crc & 0x8000 ? crc << 1 ^ 0x1021 : crc << 1; }
    return (Uint16)crc;
}
static Uint32 whole(Uint32 icons, Uint32 visual, Uint32 save) { return (Uint32)sizeof(struct image) + icons * 512 + visuals[visual] + save; }
Sint32 buCalcBackupFileSize(Uint32 icons, Uint32 visual, Uint32 save)
{
    return icons < 1 || icons > 3 || visual > 3 ? BUD_ERR_INVALID_PARAM : (Sint32)((whole(icons, visual, save) + BLOCK - 1) / BLOCK);
}
Sint32 buMakeBackupFileImage(void *buffer, const BUS_BACKUPFILEHEADER *h)
{
    struct image *const m = buffer;
    Uint8 *p = (Uint8 *)(m + 1);
    const Sint32 blocks = buCalcBackupFileSize(h->icon_num, h->visual_type, h->save_size);
    if (blocks < 0 || !h->icon_palette || !h->icon_data || (h->visual_type && !h->visual_data)) return BUD_ERR_INVALID_PARAM;
    memset(buffer, 0, blocks * BLOCK);
    memset(m->vms_comment, ' ', sizeof m->vms_comment + sizeof m->btr_comment);
    memcpy(m->vms_comment, h->vms_comment, strnlen(h->vms_comment, 16));
    memcpy(m->btr_comment, h->btr_comment, strnlen(h->btr_comment, 32));
    memcpy(m->game_name, h->game_name, strnlen((const char *)h->game_name, 16));
    m->icon_num = h->icon_num;
    m->icon_speed = h->icon_speed;
    m->visual_type = h->visual_type;
    m->save_size = h->save_data ? h->save_size : 0;
    memcpy(m->palette, h->icon_palette, 32);
    memcpy(p, h->icon_data, h->icon_num * 512);
    p += h->icon_num * 512;
    if (h->visual_type) memcpy(p, h->visual_data, visuals[h->visual_type]);
    p += visuals[h->visual_type];
    if (h->save_data) memcpy(p, h->save_data, h->save_size);
    m->crc = buCalcCRC(buffer, whole(m->icon_num, m->visual_type, m->save_size));
    return blocks;
}
Sint32 buAnalyzeBackupFileImageSized(BUS_BACKUPFILEHEADER *h, void *buffer, Uint32 bytes)
{
    struct image *const m = buffer;
    Uint8 *p = (Uint8 *)(m + 1);
    Uint16 crc;
    Uint32 size;
    if (bytes < sizeof *m || m->icon_num < 1 || m->icon_num > 3 || m->visual_type > 3 || m->save_size > 0xe1000) return BUD_ERR_BUPFILE_ILLEGAL;
    size = whole(m->icon_num, m->visual_type, m->save_size);
    if (size > bytes) return BUD_ERR_BUPFILE_ILLEGAL;
    memset(h, 0, sizeof *h);
    memcpy(h->vms_comment, m->vms_comment, 16);
    memcpy(h->btr_comment, m->btr_comment, 32);
    memcpy(h->game_name, m->game_name, 16);
    h->icon_num = m->icon_num;
    h->icon_speed = m->icon_speed;
    h->visual_type = m->visual_type;
    h->save_size = m->save_size;
    h->icon_palette = m->palette;
    h->icon_data = p;
    p += m->icon_num * 512;
    h->visual_data = m->visual_type ? p : NULL;
    p += visuals[m->visual_type];
    h->save_data = m->save_size ? p : NULL;
    crc = m->crc;
    if (!crc) return 0;
    m->crc = 0;
    size = buCalcCRC(buffer, size);
    m->crc = crc;
    return size == crc ? 0 : BUD_ERR_BUPFILE_CRC;
}
Sint32 buAnalyzeBackupFileImage(BUS_BACKUPFILEHEADER *h, void *buffer) { return buAnalyzeBackupFileImageSized(h, buffer, 0xffffffffu); }
