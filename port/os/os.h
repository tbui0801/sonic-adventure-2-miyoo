/* os.h: what the port asks of Linux. No header of the game's is read on this side, and none of Linux's on the other. */
#ifndef OS_H
#define OS_H
#include <stdint.h>
/* where the Dreamcast has its memory; the game has these addresses in its code */
#define DC_RAM 0x8c000000u
#define DC_RAM_BYTES 0x1000000u
#define DC_VRAM 0xa4000000u
#define DC_VRAM_BYTES 0x1000000u
#define DC_REGS 0xa05f0000u
/* the lists for the graphics chip: five, LIST_BYTES each */
#define LISTS 5
#define LISTS_AT 0x90000000u
#define LIST_BYTES 0x400000u

enum { B_UP = 1, B_DOWN = 2, B_LEFT = 4, B_RIGHT = 8, B_A = 16, B_B = 32, B_X = 64, B_Y = 128, B_L1 = 256, B_R1 = 512, B_L2 = 1024, B_R2 = 2048,
       B_SELECT = 4096, B_START = 8192, B_MENU = 16384 };

void os_start(void);
uint64_t os_us(void);
uint64_t os_game_us(void); /* the same, but it stands still between a state and its return */
void os_game_time(uint64_t now);
void os_sleep_us(uint32_t us);
/* call blank 60 times a second from its own thread */
void os_wait_blank(void);
void os_blanks(void (*blank)(void));
uint32_t os_buttons(void);
/* the processor time of the game's thread (0) and the other core's (1), for the log and SA2_PROFILE */
void os_watch_thread(int which);
uint32_t os_thread_us(int which);
void os_profile_again(void);
/* what the player or the system asks for, once each: leave (SELECT and START), leave for the Game Switcher and keep the place (MENU), keep the place
 * for the sleep that comes (POWER), end now (SIGTERM) */
enum { ASK_LEAVE = 1, ASK_SWITCH = 2, ASK_SLEEP = 4, ASK_END = 8 };
int os_asked(void);
int os_clock(int mhz); /* the processor's, by Onion's own tool; put back when the program ends. 0: only whether it can. 0 where it cannot */
int os_heat(void); /* in degrees C; 0 unknown */
void audio_quiet(int on); /* the sound stands still, and nothing is heard */
unsigned port_held(void); /* hardware.c: the buttons, the tests' too */
void os_switcher(void); /* the picture for the Game Switcher, and its turn next */
/* state.c: the whole game to a file and back; lists: the bytes in use of each */
int os_state_save(const uint32_t lists[LISTS]);
int os_state_load(void);
void os_state_forget(void);
void os_again(void) __attribute__((noreturn)); /* start the program anew */
void os_exit(int code) __attribute__((noreturn));
void os_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
const char *os_env(const char *name);
/* a file of the disc, the name in any case. -1 where there is none */
int os_open(const char *dir, const char *name, int32_t *size);
int os_has_folder(const char *dir);
int32_t os_read(int file, int32_t at, void *to, int32_t bytes);
void os_close(int file);
void os_date(int *d6);
/* programs/NAME.elf: whether it is there; put it in its place (which: 0 or 1), in the stead of the last one there, and give its start */
int os_has_program(const char *name);
const void *os_program(const char *name, int which);
uint32_t os_program_at(int which);
uint32_t os_program_end(int which);
int os_program_room(int which, uint32_t end);
/* the one lock behind the interrupt mask */
void os_lock(int on);
/* the memory card's files, whole in SA2_CARD: the i-th name (0 where there is none), the size, all of it in and out */
int os_card_name(int i, char *name, int most);
int32_t os_card_size(const char *name);
int os_card_read(const char *name, void *to, int32_t at, int32_t bytes);
int os_card_write(const char *name, const void *from, int32_t bytes);
int os_card_delete(const char *name);
/* make code of the 8 bytes at at: a jump to target */
void os_jump(void *at, void *target);
/* show a picture of w x h words of 0x00RRGGBB: its rows may come from two threads */
int os_zoom(int w, int h); /* how many times the screen holds such a picture; 0 without a screen */
void os_show_start(int w, int h);
void os_show_rows(const uint32_t *pixels, int w, int h, int from, int to);
void os_show_end(const uint32_t *pixels, int w, int h);
void os_show_at(uint64_t us); /* the next picture that starts is to be on the screen at the first refresh after this; else as soon as it is done */
int os_turn_us(void); /* how long the refresh was in coming after that, once for each picture that was in time; else -1 */
int os_page_busy(void); /* the page to draw on is on the screen yet, */
void os_page_wait(void); /* till it is not */
void pvr_shown(void); /* from there: it is on the screen */

/* pvr.c: the graphics chip */
struct pvr_frame {
    const uint32_t *list[LISTS];
    const uint32_t *end[LISTS];
    uint32_t back_color;
    uint32_t fog_color, fog_density;
    const uint32_t *fog_table; /* 128 words of the chip's */
    const uint32_t *palette;   /* 1024 */
    uint32_t palette_format, texture_control, alpha_test;
};
void pvr_draw(const struct pvr_frame *frame); /* begins it */
int pvr_help(void);
void pvr_finish(void); /* ends and shows it */
void pvr_smooth(int how); /* the 3D at twice the size: 0 plain, 1 soft, 2 along edges */
void pvr_say(const char *what); /* for two seconds; capitals, digits */
/* the settings over the picture; the chosen row, the last one only to be read */
struct pvr_panel { int rows, at; const char *label[6], *value[6]; };
int pvr_again(const struct pvr_panel *panel); /* the last picture once more; NULL: only whether there is one */
void pvr_counter(int on); /* the picture rate on the screen: 0 no, 1 yes, 2 with an F */
void pvr_counts(uint32_t *unpacked, uint32_t *bytes, uint32_t *differ);
void pvr_texture_written(uint32_t offset, uint32_t bytes);
#endif
