/* The settings: SELECT opens them, but in a Chao garden, where that is the Chao menu's; L with SELECT anywhere. The game and its sound stand still
 * behind them, and its last picture is drawn again and again, so a change shows at once. Part of main.c. Kept beside the saves, in .speed */
static struct { Uint8 count, fast, smooth, clock, trying; } speed; /* clock: in 100 MHz, 0 the usual; trying: a run with a faster one has not ended well yet */
static int menu_asked; /* in so many pictures: the Chao menu sees the button after this, and may take it */
#define CLOCK_USUAL 12
#define CLOCK_MOST 18
static void speed_write(void) { os_card_write(".speed", &speed, sizeof speed); }
static void speed_load(void)
{
    static int once;
    int32_t bytes;
    if (once++) return;
    bytes = os_card_size(".speed"); /* an older one has 3 */
    if (bytes >= 3) os_card_read(".speed", &speed, 0, bytes < (int32_t)sizeof speed ? bytes : (int32_t)sizeof speed);
    speed.count &= 1; if (speed.fast > 2) speed.fast = 0; if (speed.smooth > 2) speed.smooth = 0;
    if (speed.clock <= CLOCK_USUAL || speed.clock > CLOCK_MOST) speed.clock = 0;
    if (os_env("SA2_SMOOTH")) speed.smooth = (Uint8)atoi(os_env("SA2_SMOOTH"));
    if (os_env("SA2_RATE")) speed.count = 1;
    if (os_env("SA2_FAST")) speed.fast = (Uint8)atoi(os_env("SA2_FAST"));
}
static void clock_set(int to)
{
    if (to) { speed.clock = (Uint8)to; speed.trying = 1; speed_write(); } /* on the card first: if the machine stops now, the next start knows */
    if (!os_clock((to ? to : CLOCK_USUAL) * 100)) speed.clock = 0;
    if (!to || !speed.clock) { speed.clock = speed.trying = 0; speed_write(); }
}
/* the file's word, not that of a kept place, which was written while its own run was still going */
static void clock_start(void)
{
    Uint8 file[5] = {0};
    speed_load();
    if (os_card_size(".speed") == sizeof file) os_card_read(".speed", file, 0, sizeof file);
    speed.clock = file[3] > CLOCK_USUAL && file[3] <= CLOCK_MOST ? file[3] : 0;
    speed.trying = file[4];
    if (speed.trying) {
        os_log("clock: the last run at %d00 MHz did not end well; the usual one again", speed.clock);
        clock_set(0);
        pvr_say("CLOCK BACK TO NORMAL");
    } else if (speed.clock) clock_set(speed.clock);
}
static void clock_end(void) { if (speed.trying) { speed.trying = 0; speed_write(); } }

static const Uint8 paces[3] = {2, 0, 1}, paces_back[3] = {1, 2, 0}; /* steady 30, steady 60, fast */
void port_speed_buttons(unsigned held, int taken)
{
    static unsigned were;
    static int alone;
    const unsigned press = held & ~were;
    were = held;
    speed_load();
    if (taken) { alone = 0; return; }
    if (press & B_SELECT) alone = held == B_SELECT;
    else if (held & ~B_SELECT) alone = 0;
    if (!held && alone) { alone = 0; menu_asked = 3; } /* let go: with START it leaves the game */
    if (!(press & B_SELECT) || held & B_START) return;
    if (held & (B_L1 | B_L2)) menu_asked = 1;
    else if (held & (B_R1 | B_R2)) { speed.fast = paces[speed.fast]; speed.count = 1; speed_write(); }
}
void port_rate(void) { speed_load(); pvr_smooth(speed.smooth); pvr_counter(speed.count ? 1 + (speed.fast == 1) : 0); }

enum { ROW_COUNT, ROW_SMOOTH, ROW_PACE, ROW_CLOCK, ROW_HEAT, ROWS };
/* gives what the system asked for meanwhile, for the main loop */
static int settings_menu(void)
{
    static const char *const smooths[3] = {"OFF", "SOFT", "EDGES"};
    const uint64_t game_time = os_game_us();
    const int can = os_clock(0);
    unsigned were = port_held();
    int row = 0, open = 1, asked = 0, clock = speed.clock ? speed.clock : CLOCK_USUAL;
    menu_asked = 0;
    if (!pvr_again(NULL)) return 0; /* nothing was drawn yet */
    audio_quiet(1);
    os_log("settings: open");
    while (!asked && (open || port_held())) { /* the game must not see the button that closed it */
        const uint64_t from = os_us();
        const unsigned now = port_held(), press = now & ~were;
        struct pvr_panel p;
        int by = press & B_LEFT ? -1 : press & (B_RIGHT | B_A) ? 1 : 0;
        were = now;
        memset(&p, 0, sizeof p);
        if (open) {
            if (press & (B_B | B_SELECT)) { open = 0; by = 0; }
            if (press & B_UP) row = (row + ROW_HEAT - 1) % ROW_HEAT;
            if (press & B_DOWN) row = (row + 1) % ROW_HEAT;
            if (by && row == ROW_COUNT) speed.count ^= 1;
            if (by && row == ROW_SMOOTH) { static const Uint8 next[3] = {2, 0, 1}, back[3] = {1, 2, 0}; speed.smooth = (by > 0 ? next : back)[speed.smooth]; } /* off, edges, soft */
            if (by && row == ROW_PACE) speed.fast = (by > 0 ? paces : paces_back)[speed.fast];
            if (by && row == ROW_CLOCK && can) {
                clock += by;
                if (clock > CLOCK_MOST) clock = press & B_A ? CLOCK_USUAL : CLOCK_MOST;
                if (clock < CLOCK_USUAL) clock = CLOCK_USUAL;
            }
        }
        if (open) {
            const int heat = os_heat();
            p.rows = ROWS; p.at = row;
            p.label[ROW_COUNT] = "FRAME RATE"; p.value[ROW_COUNT] = speed.count ? "ON" : "OFF";
            p.label[ROW_SMOOTH] = "SMOOTHING"; p.value[ROW_SMOOTH] = smooths[speed.smooth];
            p.label[ROW_PACE] = "PACE"; p.value[ROW_PACE] = speed.fast == 1 ? "FAST" : speed.fast ? "STEADY 60" : "STEADY 30";
            p.label[ROW_CLOCK] = "CLOCK SPEED";
            static char mhz[24], hot[12];
            if (can) snprintf(mhz, sizeof mhz, "%d MHZ%s", clock * 100, clock == CLOCK_USUAL ? " NORMAL" : ""); else strcpy(mhz, "NOT HERE");
            p.value[ROW_CLOCK] = mhz;
            p.label[ROW_HEAT] = "TEMPERATURE";
            if (heat > 0) snprintf(hot, sizeof hot, "%d C", heat); else strcpy(hot, "-");
            p.value[ROW_HEAT] = hot;
        }
        port_rate();
        pvr_again(&p);
        pvr_finish();
        pictures++;
        asked = os_asked();
        if (!os_env("SA2_SKIP")) { const uint64_t took = os_us() - from; if (took < 33000) os_sleep_us((uint32_t)(33000 - took)); }
    }
    { static const struct pvr_panel none; pvr_again(&none); pvr_finish(); } /* the Switcher keeps what is on the screen */
    if (clock != (speed.clock ? speed.clock : CLOCK_USUAL)) clock_set(clock == CLOCK_USUAL ? 0 : clock);
    else speed_write();
    os_log("settings: rate %d, smoothing %d, fast %d, clock %d00", speed.count, speed.smooth, speed.fast, speed.clock ? speed.clock : CLOCK_USUAL);
    audio_quiet(0);
    os_game_time(game_time);
    return asked;
}
