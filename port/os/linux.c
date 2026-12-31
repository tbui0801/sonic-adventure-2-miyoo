/* linux.c: memory, time, files, buttons and the screen. */
#define _GNU_SOURCE
#include "os.h"
#include <arm_neon.h>
#include <dirent.h>
#include <errno.h>
#include <execinfo.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#define PROGRAM_BYTES 0x08000000u
#define PROGRAM_AT(which) (0x20000000u + (uint32_t)(which) * PROGRAM_BYTES)
static volatile int asked;
static int screen = -1, pad = -1, pad_state = -1, screen_w, screen_h, screen_stride, screen_page, screen_pages, screen_turned = 1;
static uint8_t *screen_at;
static struct fb_var_screeninfo screen_info;
static volatile uint32_t buttons;

void os_log(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);
}
const char *os_env(const char *name) { return getenv(name); }
uint64_t os_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint32_t)t.tv_nsec / 1000u;
}
static uint64_t shift;
uint64_t os_game_us(void) { return os_us() + shift; }
void os_game_time(uint64_t now) { shift = now - os_us(); }
void os_sleep_us(uint32_t us)
{
    struct timespec t = {us / 1000000u, (long)(us % 1000000u) * 1000};
    nanosleep(&t, NULL);
}
/* ---- where the time goes ---- */
/* thread 0 is the game's, 1 the other core's. SA2_PROFILE=1, for tests: the place in the program at every tick of the processor time of each, to
 * the log at the end; tools/profile.py counts them. Unlike instructions counted in qemu, these know of slow memory. */
#define SAMPLES 40000
static clockid_t thread_clock[2];
static uint32_t *samples;
static atomic_int sample_count;
static void on_sample(int s, siginfo_t *info, void *context)
{
    const int n = atomic_fetch_add(&sample_count, 1);
    (void)s;
    if (n < SAMPLES) samples[n] = (uint32_t)((ucontext_t *)context)->uc_mcontext.arm_pc << 1 | (uint32_t)info->si_value.sival_int;
}
void os_watch_thread(int which)
{
    pthread_getcpuclockid(pthread_self(), &thread_clock[which]);
    if (!getenv("SA2_PROFILE")) return;
    if (!samples) {
        struct sigaction a = {.sa_sigaction = on_sample, .sa_flags = SA_SIGINFO | SA_RESTART};
        samples = calloc(SAMPLES, 4);
        sigaction(SIGPROF, &a, NULL);
    }
    struct sigevent e = {.sigev_notify = SIGEV_THREAD_ID, .sigev_signo = SIGPROF, .sigev_value.sival_int = which};
    const struct itimerspec every = {{0, 3000000}, {0, 3000000}};
    int t; /* the kernel's own calls: the Miyoo's C library has these elsewhere */
    e._sigev_un._tid = (pid_t)syscall(SYS_gettid);
    if (syscall(SYS_timer_create, CLOCK_THREAD_CPUTIME_ID, &e, &t) || syscall(SYS_timer_settime, t, 0, &every, NULL)) os_log("no profile: %s", strerror(errno));
}
uint32_t os_thread_us(int which)
{
    struct timespec t;
    if (!thread_clock[which] || clock_gettime(thread_clock[which], &t)) return 0;
    return (uint32_t)t.tv_sec * 1000000u + (uint32_t)t.tv_nsec / 1000u;
}
void os_profile_again(void) { atomic_store(&sample_count, 0); }
static void write_profile(void)
{
    int i, n = atomic_load(&sample_count);
    char line[200], name[128];
    FILE *const maps = samples ? fopen("/proc/self/maps", "r") : NULL;
    if (!samples) return;
    if (n > SAMPLES) n = SAMPLES;
    while (maps && fgets(line, sizeof line, maps)) if (strstr(line, "r-xp") && sscanf(line, "%*s %*s %*s %*s %*s %127s", name) == 1) fprintf(stderr, "MAP %s", line);
    for (i = 0; i < n; i++) fprintf(stderr, "%s%x", i % 16 ? " " : "\nPC ", (unsigned)samples[i]);
    fputc('\n', stderr);
}

/* ---- the clock ---- */
/* cpuclock writes to the chip itself, as Linux here knows of nothing above 1200 MHz. Called where a crash is told of too: nothing but system calls */
#include <sys/wait.h>
static volatile int clock_mhz;
static const char *clock_tool(void) { const char *const t = getenv("SA2_CLOCK_TOOL"); return t ? t : "/mnt/SDCARD/.tmp_update/bin/cpuclock"; }
static int clock_run(int mhz)
{
    static char number[8];
    static char *const with[] = {"LD_LIBRARY_PATH=/lib:/mnt/SDCARD/miyoo/lib:/customer/lib", NULL};
    char *const args[] = {"cpuclock", number, NULL};
    int state = -1;
    pid_t child;
    number[0] = (char)('0' + mhz / 1000 % 10); number[1] = (char)('0' + mhz / 100 % 10); number[2] = (char)('0' + mhz / 10 % 10); number[3] = (char)('0' + mhz % 10); number[4] = 0;
    child = vfork();
    if (child == 0) { execve(clock_tool(), args, with); _exit(127); }
    if (child < 0 || waitpid(child, &state, 0) != child) return 0;
    return WIFEXITED(state) && WEXITSTATUS(state) != 127;
}
/* how fast it truly is: a row of steps that each wait for the one before; the least of five, as others work too */
static unsigned clock_steps_us(void)
{
    unsigned best = ~0u, i;
    for (i = 0; i < 5; i++) {
        uint32_t n = 300000, a = 1;
        const uint64_t from = os_us();
        __asm__ volatile("1: add %1, %1, %1\n add %1, %1, %1\n add %1, %1, %1\n add %1, %1, %1\n add %1, %1, %1\n add %1, %1, %1\n add %1, %1, %1\n add %1, %1, %1\n subs %0, %0, #1\n bne 1b" : "+r"(n), "+r"(a) : : "cc");
        const unsigned took = (unsigned)(os_us() - from);
        if (took < best) best = took;
    }
    return best;
}
int os_clock(int mhz)
{
    unsigned before, after;
    if (access(clock_tool(), X_OK)) return 0;
    if (!mhz) return 1;
    before = clock_steps_us();
    if (!clock_run(mhz)) { os_log("clock: the tool failed"); return 0; }
    clock_mhz = mhz;
    after = clock_steps_us();
    os_log("clock: %d MHz asked; the same work took %u us before, %u after; %d C", mhz, before, after, os_heat());
    return 1;
}
int os_heat(void)
{
    char text[40];
    const int f = open("/sys/devices/virtual/mstar/msys/TEMP_R", O_RDONLY | O_CLOEXEC);
    const ssize_t n = f < 0 ? 0 : read(f, text, sizeof text - 1);
    if (f >= 0) close(f);
    if (n <= 0) return 0;
    text[n] = 0;
    return atoi(text + strcspn(text, "0123456789"));
}

void os_exit(int code)
{
    if (clock_mhz > 1200) { clock_mhz = 0; clock_run(1200); }
    write_profile();
    fflush(NULL);
    _exit(code);
}
int os_asked(void)
{
    /* held for a second, as each has uses of its own */
    static uint64_t since;
    if ((buttons & (B_SELECT | B_START)) != (B_SELECT | B_START)) since = 0;
    else if (!since) since = os_us();
    else if (os_us() - since > 1000000) { alarm(0); return __sync_fetch_and_and(&asked, 0) | ASK_LEAVE; }
    { const int all = __sync_fetch_and_and(&asked, 0); if (all & ASK_END) alarm(0); return all; }
}
/* one that is stuck does not end by itself: after four seconds it tells where it stands, as a crash does */
static void on_term(int s) { (void)s; __sync_fetch_and_or(&asked, ASK_END); alarm(4); }
void os_again(void) { execl("/proc/self/exe", "sa2", (char *)NULL); os_exit(5); }

/* say where it stopped; tools/where_crash.sh turns the addresses into source lines */
static void on_crash(int s, siginfo_t *info, void *context)
{
    const mcontext_t *m = &((ucontext_t *)context)->uc_mcontext;
    uint32_t i, found = 0;
    const uint32_t *sp = (const uint32_t *)m->arm_sp;
    extern char __executable_start, etext;
    fprintf(stderr, "CRASH signal %d address %p pc %08lx lr %08lx\n", s, info->si_addr, m->arm_pc, m->arm_lr);
    fprintf(stderr, "r0-r10 %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx %08lx\nstack:", m->arm_r0, m->arm_r1, m->arm_r2, m->arm_r3,
            m->arm_r4, m->arm_r5, m->arm_r6, m->arm_r7, m->arm_r8, m->arm_r9, m->arm_r10);
    extern void *__libc_stack_end;
    const uint32_t *const top = (const uint32_t *)__libc_stack_end;
    for (i = 0; i < 2000 && found < 24 && (sp > top || &sp[i] < top); i++) {
        if ((((uint32_t)&sp[i] & 4095) == 0 || i == 0) && msync((void *)((uint32_t)&sp[i] & ~4095u), 4096, MS_ASYNC)) break;
        if (sp[i] > (uint32_t)&__executable_start && sp[i] < (uint32_t)&etext) { fprintf(stderr, " %08x", sp[i]); found++; }
    }
    fputc('\n', stderr);
    os_exit(128 + s);
}

static void *at(uint32_t address, uint32_t bytes, int protection, int fd)
{
    void *p = mmap((void *)address, bytes, protection, (fd < 0 ? MAP_PRIVATE | MAP_ANONYMOUS : MAP_SHARED) | MAP_NORESERVE | 0x100000 /* FIXED_NOREPLACE */, fd, 0);
    if (p != (void *)address) {
        os_log("no memory at %08x: %s", address, strerror(errno));
        os_exit(3);
    }
    return p;
}

static const struct { uint16_t key; uint16_t button; } keys[] = {
        {KEY_UP, B_UP}, {KEY_DOWN, B_DOWN}, {KEY_LEFT, B_LEFT}, {KEY_RIGHT, B_RIGHT}, {KEY_SPACE, B_A}, {KEY_LEFTCTRL, B_B}, {KEY_LEFTSHIFT, B_X},
        {KEY_LEFTALT, B_Y}, {KEY_E, B_L1}, {KEY_T, B_R1}, {KEY_TAB, B_L2}, {KEY_BACKSPACE, B_R2}, {KEY_RIGHTCTRL, B_SELECT}, {KEY_ENTER, B_START},
        {KEY_ESC, B_MENU}};
static void *read_pad(void *unused)
{
    struct input_event e;
    unsigned i;
    int alone = 0; /* MENU, and no other button since: with one it is the system's (brightness, screenshots) */
    (void)unused;
    while (read(pad, &e, sizeof e) == (ssize_t)sizeof e) {
        if (e.type != EV_KEY) continue;
        if (e.code == KEY_ESC) {
            if (e.value == 1) alone = 1;
            else if (e.value == 0 && alone) { alone = 0; __sync_fetch_and_or(&asked, ASK_SWITCH); }
        } else if (e.value == 1) {
            if (e.code == KEY_POWER && !(buttons & B_MENU)) __sync_fetch_and_or(&asked, ASK_SLEEP);
            alone = 0;
        }
        for (i = 0; i < sizeof keys / sizeof *keys; i++)
            if (keys[i].key == e.code) {
                if (e.value) __sync_fetch_and_or(&buttons, keys[i].button);
                else __sync_fetch_and_and(&buttons, ~(uint32_t)keys[i].button);
            }
    }
    return NULL;
}
/* a button let go while nobody told us (asleep, or another program had the pad to itself) would stay down: twice up by the kernel's own list, and it is up.
 * Asked through a file of its own, as asking throws away what waits to be read there. */
uint32_t os_buttons(void)
{
    static uint32_t up_before;
    uint8_t down[KEY_MAX / 8 + 1];
    uint32_t up = 0;
    unsigned i;
    if (pad_state < 0 || !buttons || ioctl(pad_state, EVIOCGKEY(sizeof down), down) <= 0) { up_before = 0; return buttons; }
    for (i = 0; i < sizeof keys / sizeof *keys; i++) if (!(down[keys[i].key / 8] >> keys[i].key % 8 & 1)) up |= keys[i].button;
    if (up & up_before & buttons) __sync_fetch_and_and(&buttons, ~(up & up_before));
    up_before = up;
    return buttons;
}

/* a gap nothing may touch between the program's data and the C library's heap */
__attribute__((constructor)) static void gap(void)
{
    char *const at = sbrk(0x41000);
    if (at != (char *)-1) mprotect((void *)(((uintptr_t)at + 4095) & ~4095u), 0x40000, PROT_NONE);
}

/* ---- the memory card, and the lock ---- */
static pthread_mutex_t mask_lock = PTHREAD_MUTEX_INITIALIZER;
void os_lock(int on) { if (on) pthread_mutex_lock(&mask_lock); else pthread_mutex_unlock(&mask_lock); }
#include <sys/stat.h>
static const char *card_folder(void)
{
    static const char *folder;
    if (!folder) { folder = os_env("SA2_CARD"); if (!folder) folder = "saves"; mkdir(folder, 0755); }
    return folder;
}
static void card_path(char *path, size_t most, const char *name) { snprintf(path, most, "%s/%.12s", card_folder(), strchr(name, '/') || (name[0] == '.' && strcmp(name, ".chao") && strcmp(name, ".speed")) ? "_" : name); }
int os_card_name(int i, char *name, int most)
{
    DIR *const d = opendir(card_folder());
    struct dirent *e;
    int found = 0;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) > 12) continue;
        if (i--) continue;
        snprintf(name, (size_t)most, "%s", e->d_name);
        found = 1;
        break;
    }
    if (d) closedir(d);
    return found;
}
int32_t os_card_size(const char *name)
{
    char path[512];
    struct stat st;
    card_path(path, sizeof path, name);
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) ? (int32_t)st.st_size : -1;
}
int os_card_read(const char *name, void *to, int32_t at, int32_t bytes)
{
    char path[512];
    int f, ok;
    card_path(path, sizeof path, name);
    f = open(path, O_RDONLY | O_CLOEXEC);
    if (f < 0) return 0;
    ok = pread(f, to, (size_t)bytes, at) == bytes;
    close(f);
    return ok;
}
/* first beside the old one, then in its place, so that a cut in the middle leaves the old one */
int os_card_write(const char *name, const void *from, int32_t bytes)
{
    char path[512], beside[520];
    int f, ok;
    card_path(path, sizeof path, name);
    snprintf(beside, sizeof beside, "%s/.new", card_folder());
    f = open(beside, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (f < 0) { os_log("cannot save %s: %s", path, strerror(errno)); return 0; }
    ok = write(f, from, (size_t)bytes) == bytes && fsync(f) == 0;
    close(f);
    ok = ok && rename(beside, path) == 0;
    os_log(ok ? "saved %s" : "cannot save %s", name);
    return ok;
}
int os_card_delete(const char *name) { char path[512]; card_path(path, sizeof path, name); return unlink(path) == 0; }

/* ---- programs ---- */
#include <elf.h>
static int program_file(const char *name)
{
    const char *folder = os_env("SA2_PROGRAMS");
    char path[256];
    snprintf(path, sizeof path, "%s/%s.elf", folder ? folder : "programs", name);
    return open(path, O_RDONLY | O_CLOEXEC);
}
int os_has_program(const char *name) { const int f = program_file(name); if (f >= 0) close(f); return f >= 0; }
static uint32_t end[2];
uint32_t os_program_at(int which) { return PROGRAM_AT(which); }
uint32_t os_program_end(int which) { return end[which]; }
/* room for one as a state has it */
int os_program_room(int which, uint32_t to)
{
    const uint32_t base = PROGRAM_AT(which);
    if (to <= base || to > base + PROGRAM_BYTES || (to & 4095)) return 0;
    if (mmap((void *)base, to - base, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return 0;
    end[which] = to;
    return 1;
}
const void *os_program(const char *name, int which)
{
    const uint32_t base = PROGRAM_AT(which);
    const int f = program_file(name);
    Elf32_Ehdr e;
    Elf32_Phdr h;
    int i;
    if (f < 0) return NULL;
    if (end[which]) mmap((void *)base, end[which] - base, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0);
    end[which] = 0;
    if (read(f, &e, sizeof e) != sizeof e) { close(f); return NULL; }
    for (i = 0; i < e.e_phnum; i++) {
        uint32_t at, file_end, all_end;
        if (pread(f, &h, sizeof h, (off_t)(e.e_phoff + (uint32_t)i * sizeof h)) != sizeof h) break;
        if (h.p_type != PT_LOAD || !h.p_memsz) continue;
        at = h.p_vaddr & ~4095u; file_end = h.p_vaddr + h.p_filesz; all_end = (h.p_vaddr + h.p_memsz + 4095) & ~4095u;
        if (at < base || all_end > base + PROGRAM_BYTES) { os_log("%s lies at %08x", name, at); break; }
        if (mmap((void *)at, all_end - at, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED
            || mmap((void *)at, file_end - at, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_FIXED, f, (off_t)(h.p_offset & ~4095u)) == MAP_FAILED) {
            os_log("no memory for %s: %s", name, strerror(errno));
            break;
        }
        if (file_end & 4095) memset((void *)file_end, 0, 4096 - (file_end & 4095));
        if (all_end > end[which]) end[which] = all_end;
    }
    close(f);
    return i == e.e_phnum && end[which] ? (const void *)base : NULL;
}

static void open_screen(void)
{
    struct fb_fix_screeninfo fixed;
    screen = open("/dev/fb0", O_RDWR);
    if (screen < 0 || ioctl(screen, FBIOGET_VSCREENINFO, &screen_info) || ioctl(screen, FBIOGET_FSCREENINFO, &fixed)) {
        os_log("no screen: %s", strerror(errno));
        screen = -1;
        return;
    }
    screen_w = (int)screen_info.xres;
    screen_h = (int)screen_info.yres;
    screen_stride = (int)fixed.line_length;
    screen_pages = (int)(screen_info.yres_virtual / screen_info.yres);
    if (screen_pages > 3) screen_pages = 3;
    if (os_env("SA2_PAGES") && atoi(os_env("SA2_PAGES")) < screen_pages) screen_pages = atoi(os_env("SA2_PAGES"));
    screen_at = mmap(NULL, (size_t)screen_stride * screen_h * screen_pages, PROT_READ | PROT_WRITE, MAP_SHARED, screen, 0);
    if (screen_at == MAP_FAILED || screen_info.bits_per_pixel != 32) {
        os_log("cannot use the screen (%d bits)", screen_info.bits_per_pixel);
        screen = -1;
    }
    if (os_env("SA2_UPRIGHT")) screen_turned = 0;
    os_log("screen %dx%d, %d pages", screen_w, screen_h, screen_pages);
}

/* ---- the turn of the page ---- */
/* The Miyoo's screen takes a new page at its next refresh, and the call waits for that, up to a sixtieth of a second. So a thread of its own
 * waits there. The screen has three pages: one is on it, one may wait for its turn, and one is drawn on; so at 60 pictures a second neither core
 * stands before a page that is not free yet. With only two, drawing has to wait for the turn. */
static pthread_mutex_t turn_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t turn_begin = PTHREAD_COND_INITIALIZER, turn_done = PTHREAD_COND_INITIALIZER;
static struct { int page; uint64_t due; } turns[2]; /* in order; the first is under way. due: when it is to be shown, 0 at once */
static int turning, refresh = -1; /* turning: how many. refresh: SA2_REFRESH=16700, for tests: without a screen, one that takes pages every so many us */
static volatile int turn_us = -1;
static uint64_t next_due, page_due; /* when a picture is to be shown: the coming one's, the one's under way */
void os_show_at(uint64_t us) { next_due = us; }
static void *turner(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&turn_lock);
    for (;;) {
        while (!turning) pthread_cond_wait(&turn_begin, &turn_lock);
        const uint64_t due = turns[0].due;
        const int to = turns[0].page;
        pthread_mutex_unlock(&turn_lock);
        uint64_t from = os_us();
        const int early = due && from < due;
        while (from < due) { os_sleep_us((uint32_t)(due - from)); from = os_us(); }
        if (screen >= 0) { screen_info.yoffset = (uint32_t)(to * screen_h); ioctl(screen, FBIOPAN_DISPLAY, &screen_info); }
        else if (refresh) os_sleep_us((uint32_t)refresh - (uint32_t)(from % (uint32_t)refresh));
        if (early) turn_us = (int)(os_us() - from);
        pvr_shown();
        pthread_mutex_lock(&turn_lock);
        turns[0] = turns[1];
        __atomic_store_n(&turning, turning - 1, __ATOMIC_RELEASE);
        pthread_cond_broadcast(&turn_done); /* both cores may wait for the page */
    }
    return NULL;
}
/* till no more than so many turns are to come */
static void turn_wait(int most)
{
    pthread_mutex_lock(&turn_lock);
    while (turning > most) pthread_cond_wait(&turn_done, &turn_lock);
    pthread_mutex_unlock(&turn_lock);
}
static int pages(void) { return screen >= 0 ? screen_pages : 3; }
static void turn_page(void)
{
    static int started;
    if (refresh < 0) refresh = os_env("SA2_REFRESH") ? atoi(os_env("SA2_REFRESH")) : 0;
    if (screen < 0 && !refresh && !page_due) { pvr_shown(); return; }
    turn_wait(pages() > 2 ? 1 : 0);
    if (!started) { pthread_t t; started = 1; pthread_create(&t, NULL, turner, NULL); pthread_detach(t); }
    pthread_mutex_lock(&turn_lock);
    turns[turning].page = screen_page;
    turns[turning].due = page_due;
    __atomic_store_n(&turning, turning + 1, __ATOMIC_RELEASE);
    pthread_cond_signal(&turn_begin);
    pthread_mutex_unlock(&turn_lock);
}
int os_turn_us(void) { return __sync_lock_test_and_set(&turn_us, -1); }
int os_page_busy(void) { return pages() == 2 && __atomic_load_n(&turning, __ATOMIC_ACQUIRE); }
void os_page_wait(void) { if (pages() == 2) turn_wait(0); }

static uint8_t *page;
static int zoom; /* for the size given at the start; rows may come finer than that */
int os_zoom(int w, int h) { return screen < 0 ? 0 : screen_w / w < screen_h / h ? screen_w / w : screen_h / h; }
static int start_w;
void os_show_start(int w, int h)
{
    page_due = next_due;
    next_due = 0;
    if (pages() != 2) turn_wait(pages() > 2 ? 1 : 0); /* else os_page_wait */
    if (screen < 0) return;
    zoom = os_zoom(w, h);
    start_w = w;
    screen_page = (screen_page + 1) % screen_pages;
    page = screen_at + screen_page * screen_h * screen_stride;
}
void os_show_rows(const uint32_t *pixels, int w, int h, int from, int to)
{
    uint32_t line[1024];
    int y, i;
    if (screen < 0 || zoom < 1) return;
    const int by = zoom * start_w / w;
    if (by < 1 || w * by > 1024) return;
    for (y = from; y < to; y++) {
        const uint32_t *in = pixels + y * w;
        const int left = (screen_w - w * by) / 2, step = screen_turned ? -1 : 1;
        const int first = (screen_h - h * by) / 2 + y * by, row = screen_turned ? screen_h - 1 - first : first;
        uint32_t *out = line;
        int x;
        if (screen_turned) in += w - 1;
        /* the whole row first, so that the screen's slow memory is written once and in order */
        if (by == 2 && !(w & 3)) {
            const uint32x4_t solid = vdupq_n_u32(0xff000000u);
            in = pixels + y * w;
            for (x = 0; x < w; x += 4, out += 8) {
                uint32x4_t v = vorrq_u32(vld1q_u32(screen_turned ? in + w - 4 - x : in + x), solid);
                uint32x4x2_t two;
                if (screen_turned) { v = vrev64q_u32(v); v = vcombine_u32(vget_high_u32(v), vget_low_u32(v)); }
                two = vzipq_u32(v, v);
                vst1q_u32(out, two.val[0]); vst1q_u32(out + 4, two.val[1]);
            }
        } else if (by == 2) for (x = 0; x < w; x++, in += step, out += 2) out[0] = out[1] = *in | 0xff000000u;
        else for (x = 0; x < w; x++, in += step) for (i = 0; i < by; i++) *out++ = *in | 0xff000000u;
        for (i = 0; i < by; i++) memcpy(page + (row + i * step) * screen_stride + left * 4, line, (size_t)w * by * 4);
    }
}
void os_show_end(const uint32_t *pixels, int w, int h)
{
    /* SA2_SHOTS=folder keeps every SA2_EACH'th picture */
    static int count, each;
    const char *folder = os_env("SA2_SHOTS");
    if (folder) {
        if (!each) { const char *e = os_env("SA2_EACH"); each = e ? atoi(e) : 30; if (each < 1) each = 1; }
        if (count++ % each == 0) {
            char name[256];
            FILE *f;
            int x;
            snprintf(name, sizeof name, "%s/%05d.ppm", folder, count - 1);
            f = fopen(name, "wb");
            if (f) {
                fprintf(f, "P6 %d %d 255\n", w, h);
                for (x = 0; x < w * h; x++) { const uint8_t c[3] = {(uint8_t)(pixels[x] >> 16), (uint8_t)(pixels[x] >> 8), (uint8_t)pixels[x]}; fwrite(c, 1, 3, f); }
                fclose(f);
            }
        }
    }
    turn_page();
}

/* ---- the Game Switcher ---- */
static uint32_t crc(uint32_t c, const uint8_t *p, size_t n) { int i; c = ~c; while (n--) { c ^= *p++; for (i = 0; i < 8; i++) c = c >> 1 ^ (0xedb88320u & -(c & 1)); } return ~c; }
static void big(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void png_part(FILE *f, const char *name, uint8_t *with, uint32_t bytes) /* with: 8 bytes of room before the data, 4 behind */
{
    big(with, bytes); memcpy(with + 4, name, 4); big(with + 8 + bytes, crc(0, with + 4, bytes + 4));
    fwrite(with, 1, bytes + 12, f);
}
/* what is on the screen now, as a PNG, packed no further: half the size each way, which is what the 3D is drawn at */
static int screen_png(const char *path)
{
    enum { W = 320, H = 240, ROW = W * 3 + 1 };
    static uint8_t part[8 + 7 + H * (ROW + 5) + 4 + 4];
    const uint8_t *const from = screen_at + screen_page * screen_h * screen_stride;
    uint8_t *p = part + 8;
    uint32_t a = 1, b = 0;
    FILE *f;
    int x, y, ok;
    if (screen < 0 || screen_w < 2 * W || screen_h < 2 * H || !(f = fopen(path, "wb"))) return 0;
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    big(p, W); big(p + 4, H); memcpy(p + 8, "\x08\x02\0\0\0", 5);
    png_part(f, "IHDR", part, 13);
    *p++ = 0x78; *p++ = 1;
    for (y = 0; y < H; y++) {
        const int sy = screen_turned ? screen_h - 2 - 2 * y : 2 * y;
        const uint8_t *const r0 = from + sy * screen_stride, *const r1 = r0 + screen_stride;
        uint8_t *row;
        *p++ = y == H - 1; *p++ = ROW & 255; *p++ = ROW >> 8; *p++ = ~ROW & 255; *p++ = (~ROW >> 8) & 255;
        row = p;
        *p++ = 0;
        for (x = 0; x < W; x++) {
            const int sx = screen_turned ? screen_w - 2 - 2 * x : 2 * x;
            int c;
            for (c = 2; c >= 0; c--) *p++ = (uint8_t)((r0[sx * 4 + c] + r0[sx * 4 + 4 + c] + r1[sx * 4 + c] + r1[sx * 4 + 4 + c] + 2) >> 2);
        }
        for (; row < p; row++) { a = (a + *row) % 65521; b = (b + a) % 65521; }
    }
    big(p, b << 16 | a); p += 4;
    png_part(f, "IDAT", part, (uint32_t)(p - part) - 8);
    png_part(f, "IEND", part, 0);
    ok = !ferror(f);
    fclose(f);
    return ok;
}
/* the Switcher looks for a picture by this sum of the game's path (Onion's src/common/utils/hash.h) */
static uint32_t onion_hash(const char *s)
{
    char room[600] = "";
    const size_t n = strlen(s);
    uint64_t h = 14695981039346656037ull, v;
    const char *p = room;
    uint32_t h32;
    snprintf(room, sizeof room - 8, "%s", s);
    if (n > 8) {
        size_t times = ((n - 1) >> 4) + 1;
        const size_t head = n - (times << 3);
        for (; times--; p += 8) {
            memcpy(&v, p, 8); h = (h ^ v) * 591798841u;
            memcpy(&v, p + head, 8); h = (h ^ v) * 591798841u;
        }
    } else { memcpy(&v, p, 8); h = (h ^ (v << ((8 - n) << 3) >> ((8 - n) << 3))) * 591798841u; }
    h32 = (uint32_t)(h ^ (h >> 32));
    return h32 ^ (h32 >> 16);
}
/* the path as the system's list of recent games has it: this game is its first */
static int recent(char *path, size_t most)
{
    static const char *const lists[] = {"/mnt/SDCARD/Roms/recentlist-hidden.json", "/mnt/SDCARD/Roms/recentlist.json"};
    char line[2048], *p, *to;
    unsigned i;
    for (i = 0; i < 2; i++) {
        FILE *const f = fopen(lists[i], "r");
        const int got = f && fgets(line, sizeof line, f);
        if (f) fclose(f);
        if (!got || !(p = strstr(line, "\"rompath\":\""))) continue;
        to = path;
        for (p += 11; *p && *p != '"' && (size_t)(to - path) + 1 < most; p++) {
            if (*p == '\\' && p[1]) p++;
            if (*p == ':') to = path; else *to++ = *p;
        }
        *to = 0;
        return 1;
    }
    return 0;
}
void os_switcher(void)
{
    const char *const turn = os_env("WRAPPER_SWITCHER"); /* set where the game was started from Ports: Onion's Switcher knows no others */
    char rom[512], path[128];
    int f;
    if (!turn) return;
    if (recent(rom, sizeof rom) && strcasestr(rom, "/PORTS/")) {
        snprintf(path, sizeof path, "/mnt/SDCARD/Saves/CurrentProfile/romScreens/%u.png", (unsigned)onion_hash(rom));
        os_log(screen_png(path) ? "switcher: %s" : "switcher: no %s", path);
    }
    f = open(turn, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (f >= 0) close(f);
}

static void (*blank_call)(void);
/* till the beam's next return, by the clock alone: the game waits so with the interrupts masked, when the thread below stands still */
void os_wait_blank(void) { os_sleep_us(16683 - (uint32_t)(os_us() % 16683)); }
static void *blanks(void *unused)
{
    volatile uint32_t *const line = (volatile uint32_t *)(DC_REGS + 0x810c);
    uint64_t next = os_us();
    (void)unused;
    for (;;) {
        /* the game waits for the beam to leave and reach the top */
        *line = 100;
        next += 16683;
        const uint64_t now = os_us();
        if (now + 1000 < next) os_sleep_us((uint32_t)(next - now) - 1000);
        else if (now > next + 100000) next = now;
        *line = 0;
        os_sleep_us(1000);
        if (blank_call) blank_call();
    }
    return NULL;
}
void os_blanks(void (*blank)(void)) { blank_call = blank; }

static void thread(void *(*run)(void *))
{
    pthread_t t;
    pthread_create(&t, NULL, run, NULL);
    pthread_detach(t);
}

void os_start(void)
{
    static uint8_t crash_stack[65536];
    const stack_t other = {.ss_sp = crash_stack, .ss_size = sizeof crash_stack};
    struct sigaction action = {.sa_sigaction = on_crash, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    int memory;
    unsigned i;
    sigaltstack(&other, NULL);
    sigaction(SIGSEGV, &action, NULL);
    sigaction(SIGBUS, &action, NULL);
    sigaction(SIGILL, &action, NULL);
    sigaction(SIGTRAP, &action, NULL);
    sigaction(SIGFPE, &action, NULL);
    sigaction(SIGABRT, &action, NULL);
    sigaction(SIGALRM, &action, NULL);
    signal(SIGTERM, on_term);
    setvbuf(stderr, NULL, _IOLBF, 0);
    /* the console sees its memory at three addresses */
    memory = memfd_create("sa2-ram", MFD_CLOEXEC); /* needs no folder: the Miyoo may have no /dev/shm, and may refuse code from /tmp */
    if (memory < 0 || ftruncate(memory, DC_RAM_BYTES)) {
        os_log("no shared memory");
        os_exit(3);
    }
    at(DC_RAM, DC_RAM_BYTES, PROT_READ | PROT_WRITE | PROT_EXEC, memory);
    at(DC_RAM - 0x80000000u, DC_RAM_BYTES, PROT_READ | PROT_WRITE, memory);
    at(DC_RAM + 0x20000000u, DC_RAM_BYTES, PROT_READ | PROT_WRITE, memory);
    at(DC_VRAM, DC_VRAM_BYTES, PROT_READ | PROT_WRITE, -1);
    at(DC_REGS, 0x10000, PROT_READ | PROT_WRITE, -1);
    at(0xa0700000u, 0x10000, PROT_READ | PROT_WRITE, -1);
    for (i = 0; i < LISTS; i++) at(LISTS_AT + i * LIST_BYTES, LIST_BYTES, PROT_READ | PROT_WRITE, -1);
    at(PROGRAM_AT(0), PROGRAM_BYTES * 2, PROT_NONE, -1); /* kept for the programs: the C library must not settle there */
    *(volatile uint32_t *)(DC_REGS + 0x689c) = 11; /* the bus chip's version */
    open_screen();
    pad = open("/dev/input/event0", O_RDONLY);
    pad_state = open("/dev/input/event0", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (pad >= 0) thread(read_pad);
    thread(blanks);
}

/* the disc */
static int find(char *path, size_t room, const char *name)
{
    const size_t length = strlen(path);
    DIR *d;
    struct dirent *e;
    int found = 0;
    if (length + strlen(name) + 2 > room) return 0;
    snprintf(path + length, room - length, "/%s", name);
    if (access(path, F_OK) == 0) return 1;
    path[length] = 0;
    d = opendir(path);
    if (!d) return 0;
    while (!found && (e = readdir(d)))
        if (strcasecmp(e->d_name, name) == 0) {
            snprintf(path + length, room - length, "/%s", e->d_name);
            found = 1;
        }
    closedir(d);
    return found;
}
int os_open(const char *dir, const char *name, int32_t *size)
{
    char path[512], part[128];
    const char *root = os_env("SA2_DISC"), *from;
    int file, which;
    snprintf(path, sizeof path, "%s", root ? root : "disc");
    for (which = 0; which < 2; which++)
        for (from = which ? name : dir; *from;) {
            size_t n = strcspn(from, "/\\");
            if (n && !(n == 1 && *from == '.')) {
                if (n >= sizeof part) return -1;
                memcpy(part, from, n);
                part[n] = 0;
                if (!find(path, sizeof path, part)) return -1;
            }
            from += n;
            if (*from) from++;
        }
    file = open(path, O_RDONLY | O_CLOEXEC);
    if (file >= 0) *size = (int32_t)lseek(file, 0, SEEK_END);
    return file;
}
int os_has_folder(const char *dir) { int32_t size; const int f = os_open(dir, "", &size); if (f >= 0) close(f); return f >= 0; }
int32_t os_read(int file, int32_t from, void *to, int32_t bytes)
{
    int32_t done = 0;
    while (done < bytes) {
        const ssize_t n = pread(file, (char *)to + done, (size_t)(bytes - done), from + done);
        if (n <= 0) break;
        done += (int32_t)n;
    }
    return done;
}
void os_close(int file) { close(file); }
void os_date(int *d)
{
    const time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    d[0] = t.tm_year + 1900; d[1] = t.tm_mon + 1; d[2] = t.tm_mday; d[3] = t.tm_hour; d[4] = t.tm_min; d[5] = t.tm_sec;
}
void os_jump(void *where, void *target)
{
    ((uint32_t *)where)[0] = 0xe51ff004u; /* ldr pc, [pc, #-4] */
    ((void **)where)[1] = target;
    __builtin___clear_cache((char *)where, (char *)where + 8);
}
