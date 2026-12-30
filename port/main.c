/* main.c: starts the game, straight in a stage. The game's own loop is main() in src/main.c; this is the same, less the menus. */
#include <ninja.h>
#include <shinobi.h>
#include <stdlib.h>
#include "camera/camera.h"
#include "main.h"
#include "os/os.h"
#include "sound/sound.h"
#include "stage/stage.h"
#include "player/player.h"
#include "system/sequence.h"
#include "system/flags.h"
#include <string.h>
#include "system/frame.h"
#include "system/game_state.h"
#include "system/loader.h"
#include "system/pad.h"
#include "system/snapshot.h"
#include "system/task.h"
#include "system/timer.h"
void game_init(void);
int game_mode_step(void);
void hardware_start(void);
int compare_run(const char *path);
extern unsigned pictures;
extern unsigned draw_us; /* time spent in the software renderer */

void audio_start(void);
/* ---- the pace ---- */
#define BLANK 16683
static struct { Uint8 count, fast, smooth; } speed = {0, 0, 0}; /* kept beside the saves, in .speed */
int port_overlap;
static unsigned waited_us, late; /* late: pictures that stood for more than two sixtieths */
static void speed_load(void)
{
    static int once;
    if (once++) return;
    if (os_card_size(".speed") == sizeof speed) os_card_read(".speed", &speed, 0, sizeof speed);
    speed.count &= 1; speed.fast &= 1; if (speed.smooth > 2) speed.smooth = 0;
    if (os_env("SA2_SMOOTH")) speed.smooth = (Uint8)atoi(os_env("SA2_SMOOTH"));
    if (os_env("SA2_RATE")) speed.count = 1;
    if (os_env("SA2_FAST")) speed.fast = (Uint8)atoi(os_env("SA2_FAST"));
}
/* SELECT shows the picture rate, or not; with R held, it changes the pace, with L the smoothing. In Chao World SELECT is the Chao options' */
void port_speed_buttons(unsigned held, int taken)
{
    static unsigned were;
    const unsigned press = held & ~were;
    were = held;
    speed_load();
    if (taken || !(press & B_SELECT) || held & B_START) return;
    if (held & (B_R1 | B_R2)) { speed.fast ^= 1; speed.count = 1; }
    else if (held & (B_L1 | B_L2)) {
        static const Uint8 next[3] = {2, 0, 1}; /* plain, edges, soft */
        static const char *const name[3] = {"SMOOTHING OFF", "SMOOTHING SOFT", "SMOOTHING EDGES"};
        speed.smooth = next[speed.smooth];
        pvr_say(name[speed.smooth]);
    }
    else if (stage_current_id() == STAGE_CHAO && game_state.mode == GAME_MODE_STAGE) return;
    else speed.count ^= 1;
    os_card_write(".speed", &speed, sizeof speed);
}
void port_rate(void) { speed_load(); pvr_smooth(speed.smooth); pvr_counter(speed.count ? 1 + speed.fast : 0); }
/* How many sixtieths of a second a picture of play stands for. The game reckons it from the console's timers, where the graphics chip draws
 * beside the processor; here the drawing is part of the wait, and it came out a third too fast. So: what the clock says, at most 4.
 * The usual pace is even: a picture every two sixtieths, as unequal ones look jumpy even where there are more of them. The game's step begins on a
 * beat. Its picture is not shown on the next one but a sixtieth later (SA2_LATER, in hundredths of one): so the cores always have the next step to
 * work on while the last ones of a picture's bands are drawn, and one that takes a little longer is still in time. A step that begins too late for
 * that stands for three sixtieths, and its picture is shown as much later. */
static int even_steps(void)
{
    static uint64_t beat;
    static int refreshes; /* for so many pictures yet: the screen has made one wait */
    static int later = -1;
    uint64_t now = os_game_us();
    int n = 2;
    if (later < 0) later = BLANK / 100 * (os_env("SA2_LATER") ? atoi(os_env("SA2_LATER")) : 100);
    if (!beat || now > beat + 500000 || now + 100000 < beat) { pvr_finish(); beat = now = os_game_us(); } /* after a pause or a load */
    else {
        const int before = os_turn_us(); /* how long the screen's refresh was after a picture shown in time */
        beat += 2 * BLANK;
        if (before >= 0 && !os_env("SA2_LOOSE")) {
            /* the beat keeps a third of a refresh ahead of the screen's own; on its edge, pictures fall now before it and now behind */
            const int off = (before - BLANK / 3) / 8;
            if (before > 2000) refreshes = 60; else if (refreshes) refreshes--;
            if (refreshes) beat = (uint64_t)((int64_t)beat + (off > 500 ? 500 : off < -500 ? -500 : off));
        }
        while (now < beat && pvr_help()) now = os_game_us();
        if (now < beat) {
            const uint64_t from = os_us();
            while ((now = os_game_us()) < beat) os_sleep_us((uint32_t)(beat - now));
            waited_us += (unsigned)(os_us() - from);
        }
        while (n < 4 && now > beat + BLANK * 3 / 4) { n++; beat += BLANK; }
        while (now > beat + BLANK) beat += BLANK;
        late += n > 2;
    }
    os_show_at(os_us() + (beat + 2 * BLANK + (unsigned)later - now));
    return n;
}
int port_steps(void)
{
    static uint64_t last;
    static float owed;
    port_overlap = 1;
    if (os_env("SA2_SKIP")) return 2;
    if (!speed.fast) return even_steps();
    const uint64_t now = os_game_us();
    const float passed = (float)(now - last) * (59.94f / 1e6f);
    int n;
    last = now;
    if (passed > 30) owed = 1; else owed += passed; /* after a pause or a load */
    n = (int)owed;
    if (n < 1) n = 1;
    if (n > 4) n = 4;
    owed -= (float)n;
    if (owed > 1) owed = 1;
    if (owed < -1) owed = -1;
    return n;
}
static void (*wait_for_frame)(void) = frame_wait;
/* SA2_SKIP=N, for tests: as fast as it goes, and only every Nth picture is drawn */
extern volatile int frame_countdown;
static void no_wait(void) { frame_countdown = 0; frame_wait(); }
void game_set_frame_wait(void (*wait)(void)) { (void)wait; } /* only the kindergarten asks, to give its modem the wait: there is none */

/* where no picture is under way and nothing of the game's is on the stack */
static int keep_place(void)
{
    uint32_t lists[LISTS];
    int i, ok;
    pvr_finish(); /* the Switcher keeps what is on the screen */
    set_imask(IMASK_ALL);
    for (i = 0; i < LISTS; i++) lists[i] = kmGetCurrentVertexOffset(i) * 4;
    ok = os_state_save(lists);
    set_imask(0);
    return ok;
}
void hardware_restored(void);

int main(void)
{
    const char *demo = os_env("SA2_DEMO"), *limit = os_env("SA2_PICTURES"), *stage = os_env("SA2_STAGE");
    const unsigned keep_at = os_env("SA2_KEEP_AT") ? (unsigned)atoi(os_env("SA2_KEEP_AT")) : 0; /* for tests: MENU at this picture */
    unsigned most = 0, steps = 0;
    while (limit && *limit >= '0' && *limit <= '9') most = most * 10 + (unsigned)(*limit++ - '0');
    os_start();
    os_watch_thread(0);
    const int back = os_state_load();
    if (back) hardware_restored();
    hardware_start();
    audio_start();
    if (os_env("SA2_COMPARE")) os_exit(compare_run(os_env("SA2_COMPARE")));
    if (!back) {
        game_init();
        os_log("game started");
        game_state.region = REGION_US;
    }
    if (!back && (demo || stage)) { /* straight into a stage */
        const int id = stage ? atoi(stage) : STAGE_CITY_ESCAPE;
        game_state.text_language = 1;
        game_state.voice_language = VOICE_ENGLISH;
        stage_set_current(id);
        stage_set_next(id);
        stage_set_character(0, os_env("SA2_CHARACTER") ? atoi(os_env("SA2_CHARACTER")) : PLAYER_SONIC);
        stage_set_character(1, -1);
        game_state.mission = MISSION_FIRST;
        game_state.mode = demo ? GAME_MODE_DEMO : GAME_MODE_STAGE;
        if (demo) game_state.demo = DEMO_ON;
    }
    if (os_env("SA2_SKIP")) wait_for_frame = no_wait;
    if (!back && os_env("SA2_STORY")) { /* SEQUENCE:STEP of src/system/sequence.c: 1 hero, 2 dark, 3 last */
        const char *step = strchr(os_env("SA2_STORY"), ':');
        game_state.text_language = 1;
        game_state.voice_language = VOICE_ENGLISH;
        sequence_start(atoi(os_env("SA2_STORY")));
        game_flags[FLAG_SEQUENCE_STEP] = step ? atoi(step + 1) : 0;
        game_state.mode = GAME_MODE_SEQUENCE;
    }
    if (!back && os_env("SA2_EVENT")) { /* one cutscene, then the title */
        game_state.text_language = 1;
        game_state.voice_language = VOICE_ENGLISH;
        sequence_start(SEQUENCE_LAST);
        sequence_events[0] = atoi(os_env("SA2_EVENT"));
        sequence_events[1] = sequence_events[2] = sequence_events[3] = -1;
        game_state.mode = GAME_MODE_EVENT;
        game_state.next_mode = GAME_MODE_TO_MENU;
    }
    uint64_t start = os_us(), last = start;
    unsigned busy = 0, worst = 0, pictures_then = 0;
    while (!most || pictures < most) {
        int asked = os_asked();
        if (keep_at && pictures == keep_at && !back) asked = ASK_SWITCH;
        if (asked & ASK_LEAVE) { os_state_forget(); break; }
        if (asked) {
            const int kept = keep_place();
            if (asked & ASK_END) break;
            if (asked & ASK_SWITCH && kept) { os_switcher(); break; }
        }
        uint64_t began = os_us();
        timer_frame_start();
        if (demo || stage) camera_draw_restart(); /* the menus, which are left out, would have moved its count on */
        if (game_mode_step() == -1) break;
        if (stage && os_env("SA2_AGAIN") && game_state.mode == GAME_MODE_TO_MENU) { os_log("again"); stage_set_current(atoi(stage)); stage_set_next(atoi(stage)); game_state.mode = GAME_MODE_STAGE; } /* for tests: over and over */
        if ((demo || stage) && (game_state.mode == GAME_MODE_TO_MENU || game_state.mode == GAME_MODE_MENU)) break;
        timer_mark();
        sound_update();
        timer_lap();
        game_state.total_steps += frame_step_count;
        snapshot_current->total_steps += frame_step_count;
        snapshots_swap();
        timer_frame_end();
        { unsigned us = (unsigned)(os_us() - began) - waited_us; waited_us = 0; busy += us; if (us > worst) worst = us; }
        wait_for_frame();
        if (os_env("SA2_MOVES") && player_records[0] && player_work[0] && steps > 110) { /* what moves the player, a line a picture */
            const struct player *r = player_records[0]; const struct task_work *w = player_work[0];
            os_log("%u at %.1f %.1f %.1f ang %x %x %x spd %.3f %.3f %.3f accel %.3f %.3f %.3f gravity %.3f normal %.2f %.2f %.2f flags %x ground %x lock %d mode %d", steps, w->pos.x, w->pos.y, w->pos.z,
                   w->ang.x & 0xffff, w->ang.y & 0xffff, w->ang.z & 0xffff, r->spd.x, r->spd.y, r->spd.z, r->accel.x, r->accel.y, r->accel.z, r->consts.gravity, r->ground_normal.x, r->ground_normal.y, r->ground_normal.z,
                   w->flags & 0xffff, (unsigned)r->ground_flags, r->stick_lock, w->mode);
            os_log("camera %x stick %x", camera_views[0]->ang.y & 0xffff, pad_sticks[0].ang & 0xffff);
        }
        if (os_env("SA2_CLEAR") && steps > (unsigned)atoi(os_env("SA2_CLEAR")) && !game_state.cleared && player_work[0]) { /* for tests: the stage is won, with 123 rings */
            static int once;
            if (!once++) { game_state.rings[0] = 123; stage_clear(0); }
        }
        if (os_env("SA2_PEEK")) { /* for tests: tell when a word of the memory changes */
            static uint32_t was;
            const uint32_t is = *(const uint32_t *)strtoul(os_env("SA2_PEEK"), NULL, 16);
            if (is != was) os_log("step %u: %s holds %08x", steps, os_env("SA2_PEEK"), (unsigned)is);
            was = is;
        }
        if (++steps % 60 == 0) {
            const uint64_t now = os_us();
            /* the renderer's part may run inside or outside the busy part, so it is given on its own */
            os_log("speed: %.1f pictures a second; busy %.1f ms a picture, worst %.1f; renderer %.1f ms", (pictures - pictures_then) * 1e6 / (double)(now - last), busy / 60e3, worst / 1e3, draw_us / 60e3);
            { uint32_t unpacked, bytes, differ; pvr_counts(&unpacked, &bytes, &differ); os_log("textures: %u unpacked, %u KB held; waits differ by %.1f ms", (unsigned)unpacked, (unsigned)(bytes / 1024), differ / 60e3); }
            { /* what each core worked; 33 ms of each are there for a picture */
                static uint32_t before[2];
                const uint32_t a = os_thread_us(0), b = os_thread_us(1);
                os_log("cores: %.1f and %.1f ms a picture; %u late", (a - before[0]) / 60e3, (b - before[1]) / 60e3, late);
                before[0] = a; before[1] = b; late = 0;
                if (steps == 120) os_profile_again(); /* the loading is not of interest */
            }
            last = now; busy = worst = draw_us = 0; pictures_then = pictures;
            const struct task_work *w = player_work[0];
            os_log("step %u, picture %u, stage steps %u, mini event %d, clock %d:%02d stopped %d, %d steps a picture, mode %d, at %d %d %d", steps, pictures, (unsigned)game_state.steps,
                   game_state.mini_event_running, game_state.minute, game_state.second, game_state.clock_stopped, frame_step_count, w ? w->mode : -1,
                   w ? (int)w->pos.x : 0, w ? (int)w->pos.y : 0, w ? (int)w->pos.z : 0);
        }
    }
    os_log("%u pictures in %.1f s", pictures, (os_us() - start) / 1e6);
    os_log("the end, mode %d", (int)game_state.mode);
    os_exit(0);
}
