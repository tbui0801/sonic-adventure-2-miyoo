/* movie.c: Sofdec, the player of the disc's films (.SFD, .M1V), which this port has not. A scene with a film in it asks for a player again and
 * again until it gets one, so there is one: its films are at their end as soon as they start, and the scene goes on without them. */
#include <ninja.h>
#include <sfdfx_mw.h>
#include <sg_mwply.h>
#include "os/os.h"

static MWE_PLY_STAT stat = MWE_PLY_STAT_STOP;
static void nop(MWPLY p) {}
static void none(void) {}
static void start(MWPLY p, Sint8 *name) { os_log("film %s left out", (const char *)name); stat = MWE_PLY_STAT_PLAYEND; }
static void start_mem(MWPLY p, void *data, Sint32 bytes) { stat = MWE_PLY_STAT_PLAYEND; }
static void start_sj(MWPLY p, SJ sj) { stat = MWE_PLY_STAT_PLAYEND; }
static void stop(MWPLY p) { stat = MWE_PLY_STAT_STOP; }
static MWE_PLY_STAT get_stat(MWPLY p) { return stat; }
static void get_time(MWPLY p, Sint32 *count, Sint32 *scale) { *count = 0; *scale = 60; }
static void set(MWPLY p, Sint32 value) {}
static Sint32 get(MWPLY p) { return 0; }
static void set_pan(MWPLY p, Sint32 channel, Sint32 pan) {}
static Sint32 get_pan(MWPLY p, Sint32 channel) { return 0; }
static MWD_IF calls = {none, none, none, nop, nop, stop, start, stop, get_stat, get_time, set, set, get, set_pan, get_pan, start_sj, start_mem};
static MW_PLY_OBJ player = {&calls};
MWPLY mwPlyCreateSofdec(MWS_PLY_CPRM_SFD *parameters) { stat = MWE_PLY_STAT_STOP; return &player; }
