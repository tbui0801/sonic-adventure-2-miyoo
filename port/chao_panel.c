/* The later versions' panel of a Chao's skills (Battle, PC), and the rules behind it: a level of 0 to 99, a bar of 100 to the next level, points that
 * grow with each level by the skill's grade (E to S). It belongs to the program CHAO; the Makefile puts the calls into the game's sources.
 * The Dreamcast's own points stay as they are underneath, and the races use those. The numbers here are kept in bytes of the Chao's record that no
 * source of the game names (unk_34, unk_64), so they are saved with it.
 * Bars: an animal gives twice the Dreamcast's points and a Chaos Drive three times (24), as the PC's tables have it; garden fruit 10 a bite. */
#include <ninja.h>
#include <sg_xpt.h>
#include <string.h>
#include "chao/animal_training.h"
#include "chao/fruit.h"
#include "chao/egg.h"
#include "chao/emotion.h"
#include "chao/garden.h"
#include "chao/work.h"
#include "chao/world.h"
#include "chao/residents.h"
#include "chao/genes.h"
#include "chao/palette.h"
#include "chao/actor.h"
#include "chao/drive.h"
#include "chao/minimal.h"
#include "hud/item_stock.h"
#include "player/player.h"
#include "system/areas.h"
#include "system/pad.h"
#include "chao/body.h"
#include "chao/parts.h"
#include "chao/parts_art.h"
#include "chao/tuning.h"
#include "camera/camera.h"
#include "camera/stack.h"
#include "chao/behavior.h"
#include "chao/idle.h"
#include "chao/face.h"
#include "chao/planting.h"
#include "object/chaos_drive.h"
#include "chao/motion.h"
#include "chao/seed.h"
#include "chao/sound.h"
#include "sound/sound.h"
#include "chao_file.h"
#include "system/task.h"
#include "system/texture.h"

extern const char *os_env(const char *name);
extern int atoi(const char *);
extern void os_log(const char *, ...);

enum { SHOWN = 5, MARK = 5, GRADE_S = 5, TOP = 99, POINTS_TOP = 3266 };
struct skill { int bar, level, points, grade; };
static const Uint8 skill_of[SHOWN] = { CHAO_SWIM, CHAO_FLY, CHAO_RUN, CHAO_POWER, CHAO_STAMINA };

/* ---- the record: bar 7 bits, level 7, points 12, grade 3, mark 3 */
static Uint8 *place_of(struct chao_parameters *p, int i) { return i < 2 ? p->unk_34 + i * 4 : p->unk_64 + (i - 2) * 4; }
static void put(struct chao_parameters *p, int i, const struct skill *s)
{
    const Uint32 w = (Uint32)s->bar | (Uint32)s->level << 7 | (Uint32)s->points << 14 | (Uint32)s->grade << 26 | (Uint32)MARK << 29;
    memcpy(place_of(p, i), &w, 4);
}
static int read(const struct chao_parameters *p, int i, struct skill *s)
{
    Uint32 w;
    memcpy(&w, place_of((struct chao_parameters *)p, i), 4);
    s->bar = w & 127; s->level = w >> 7 & 127; s->points = w >> 14 & 4095; s->grade = w >> 26 & 7;
    return w >> 29 == MARK && s->bar <= 99 && s->level <= TOP && s->grade <= GRADE_S;
}
static int per_level(int grade) { return grade * 3 + 11 + (int)(rand() % 5); }
/* a Chao from before the panel gets levels to match its points */
static void get(struct chao_parameters *p, int i, struct skill *s)
{
    if (read(p, i, s)) return;
    int all = p->stats[skill_of[i]] * 2, n;
    if (all > TOP * 100) all = TOP * 100;
    s->level = all / 100; s->bar = all % 100; s->grade = (int)(rand() % 5); s->points = 0;
    for (n = 0; n < s->level; n++) s->points += per_level(s->grade);
    put(p, i, s);
}

/* ---- the panel's own state. now[] goes after the record, one step at a time, so that the bars are seen to fill */
static struct task *manager, *who;
static struct { int total, points, from; } now[SHOWN];
static int alpha, hold, cheer, right;

static struct chao_parameters *of(struct task *chao) { return &CHAO_WORK(chao)->profile.parameters; }
static void open_for(struct task *chao, int frames)
{
    if (!manager || !chao) return;
    if (chao != who || !alpha) {
        int i;
        for (i = 0; i < SHOWN; i++) {
            struct skill s;
            get(of(chao), i, &s);
            now[i].total = now[i].from = s.level * 100 + s.bar; now[i].points = s.points;
        }
        who = chao; cheer = 0;
        /* on the side away from the Chao */
        NJS_POINT3 seen;
        njCalcPoint(NULL, &chao->work->pos, &seen);
        right = !(chao->work->flags & WORK_HELD_BY_PLAYER) && seen.x < 0.0F;
    }
    if (hold < frames) hold = frames;
}
void chao_panel_show(struct task *chao) { open_for(chao, 240); }

static void add(struct task *chao, int i, int gain)
{
    struct skill s;
    gain = chao_panel_growth(gain);
    get(of(chao), i, &s);
    s.bar += gain;
    if (s.bar < 0) s.bar = 0;
    while (s.bar > 99) {
        if (s.level >= TOP) { s.bar = 99; break; }
        s.bar -= 100; s.level++;
        s.points += per_level(s.grade);
        if (s.points > POINTS_TOP) s.points = POINTS_TOP;
    }
    put(of(chao), i, &s);
}
static void tell(struct task *chao, const char *what)
{
    int i;
    if (!os_env("SA2_CHAO_TEST")) return;
    for (i = 0; i < SHOWN; i++) {
        struct skill s;
        get(of(chao), i, &s);
        os_log("chao %s: skill %d level %d bar %d points %d grade %d, Dreamcast %d", what, i, s.level, s.bar, s.points, s.grade, of(chao)->stats[skill_of[i]]);
    }
}
/* an animal or a Drive taken in */
void chao_panel_feed(struct task *chao, int kind)
{
    const struct animal_training_points *r = &animal_training_rewards[kind];
    const int times = kind < ANIMAL_KINDS ? 2 : 3;
    chao_panel_show(chao);
    add(chao, 0, r->swim * times); add(chao, 1, r->fly * times); add(chao, 2, r->run * times); add(chao, 3, r->power * times);
    tell(chao, "fed");
}
void chao_panel_bite(struct task *chao)
{
    if (!chao) return;
    chao_panel_show(chao);
    add(chao, 4, 10);
    tell(chao, "ate");
}
void chao_panel_chao_fruit(struct task *chao)
{
    int i;
    chao_panel_show(chao);
    for (i = 0; i < SHOWN; i++) add(chao, i, 60);
    tell(chao, "had a Chao fruit");
}
/* the first change of shape raises that skill's grade */
void chao_panel_evolve(struct chao_parameters *p, int form)
{
    static const int kind[4] = { 0, 1, 2, 3 };
    static const int adult[4] = { CHAO_SWIM_ADULT, CHAO_FLY_ADULT, CHAO_RUN_ADULT, CHAO_POWER_ADULT };
    int i;
    if (p->type != CHAO_CHILD) return;
    for (i = 0; i < 4; i++) if (form >= adult[i] && form < adult[i] + 3) {
        struct skill s;
        get(p, kind[i], &s);
        if (s.grade < GRADE_S) s.grade++;
        put(p, kind[i], &s);
    }
}
/* out of an egg: reborn it keeps its grades and a tenth of its points, and starts at level 1; laid, it has its parents' grades */
void chao_panel_hatch(struct chao_parameters *born, const struct chao_parameters *egg)
{
    int i;
    for (i = 0; i < SHOWN; i++) {
        struct skill s, was;
        s.bar = s.level = s.points = 0; s.grade = (int)(rand() % 5);
        if (read(egg, i, &was)) {
            s.grade = was.grade;
            if (egg->reborn_egg) { s.points = was.points / 10; s.level = 1; }
        }
        put(born, i, &s);
    }
    os_log("chao hatched: color %d jewel %d", born->color, born->texture);
}
void chao_panel_breed(struct task *one, struct task *other, struct task *egg)
{
    int i;
    if (!egg) return;
    for (i = 0; i < SHOWN; i++) {
        struct skill s;
        get(of(rand() & 1 ? one : other), i, &s);
        s.bar = s.level = s.points = 0;
        put(of(egg), i, &s);
    }
    if (CHAO_WORK(egg)->save) garden_pack_egg(egg, CHAO_WORK(egg)->save);
}

/* ---- drawing, in dots from the panel's corner, measured on the PC's */
static const Uint16 art[256 * 128] = {
#include "chao_panel_art.inc"
};
enum { ART = 0x7a5a5001, WIDE = 212, HIGH = 316, EDGE = 12, FONT = 0x29810 };
static NJS_TEXNAME art_name[1];
static NJS_TEXLIST art_list = { art_name, 1 };
static Float ox, oy, depth;

void chao_panel_textures(void)
{
    /* an archive of one texture, as the disc's have it */
    Uint8 *b = WORK_AREA, *p = b;
#define W16(v) (p[0] = (Uint8)(v), p[1] = (Uint8)((v) >> 8), p += 2)
#define W32(v) (W16((v) & 0xffff), W16((Uint32)(v) >> 16))
    memcpy(p, "PVMH", 4); p += 4; W32(4 + 2 + 4 + 2); W16(8); W16(1); W16(0); W32(ART); W16(0);
    memcpy(p, "PVRT", 4); p += 4; W32(8 + sizeof art); W32(NJD_TEXFMT_RECTANGLE | NJD_TEXFMT_ARGB_4444); W16(256); W16(128);
    memcpy(p, art, sizeof art); p += sizeof art;
    if (!texture_load_pvm_memory(b, (Uint32)(p - b), &art_list)) os_log("the Chao panel has no picture");
}
static Uint32 faded(Uint32 color) { return (color & 0xffffff) | ((color >> 24) * (Uint32)alpha / 255) << 24; }
static void shape(const Float (*at)[2], int n, Uint32 color)
{
    NJS_POLYGON_VTX v[6];
    int i;
    for (i = 0; i < n; i++) { v[i].x = ox + at[i][0]; v[i].y = oy + at[i][1]; v[i].z = depth; v[i].col = faded(color); }
    njDrawPolygon(v, n, 1);
}
static void box(Float x, Float y, Float w, Float h, Uint32 color)
{
    const Float at[4][2] = { { x, y }, { x, y + h }, { x + w, y }, { x + w, y + h } };
    if (w > 0.0F) shape(at, 4, color);
}
static void picture(Float x, Float y, Float w, Float h, Float u, Float v, Float u2, Float v2, Uint32 color, int texture)
{
    NJS_TEXTURE_VTX t[4];
    int i;
    for (i = 0; i < 4; i++) {
        t[i].x = ox + x + (i & 2 ? w : 0.0F); t[i].y = oy + y + (i & 1 ? h : 0.0F); t[i].z = depth;
        t[i].u = i & 2 ? u2 : u; t[i].v = i & 1 ? v2 : v; t[i].col = faded(color);
    }
    njDrawTexture(t, 4, texture, TRUE);
}
static void piece(Float x, Float y, int px, int py, int w, int h, Uint32 color)
{
    picture(x, y, w, h, px / 256.0F, py / 128.0F, (px + w) / 256.0F, (py + h) / 128.0F, color, ART);
}
static void digits(Float x, Float y, Float pitch, int n, int value, Uint32 color)
{
    while (n--) { piece(x + n * pitch, y, value % 10 * 18, 48, 18, 24, color); value /= 10; }
}
/* the four corners out of one */
static void corners(int px, Uint32 color)
{
    const Float a = px / 256.0F, b = (px + EDGE) / 256.0F, c = 80 / 128.0F, d = (80 + EDGE) / 128.0F;
    picture(0, 0, EDGE, EDGE, a, c, b, d, color, ART);
    picture(WIDE - EDGE, 0, EDGE, EDGE, b, c, a, d, color, ART);
    picture(0, HIGH - EDGE, EDGE, EDGE, a, d, b, c, color, ART);
    picture(WIDE - EDGE, HIGH - EDGE, EDGE, EDGE, b, d, a, c, color, ART);
}
static void letter(Float x, Float y, Uint8 code, Uint32 color)
{
    const Float u = (code & 15) / 16.0F, v = (code >> 4) / 16.0F;
    picture(x, y, 20, 20, u, v, u + 1 / 16.0F, v + 1 / 16.0F, color, FONT);
}
#define YELLOW 0xffffff00
static void options_draw(void);
static int fight_on(void); /* draws it, if there is one */
static int menu;
static void panel_draw(struct task *task)
{
    static const struct { Uint8 x, y, w; Uint32 color; } word[SHOWN] = {
        { 0, 0, 64, YELLOW }, { 64, 0, 40, 0xffc850ff }, { 104, 0, 48, 0xff00f000 }, { 152, 0, 76, 0xffff3020 }, { 0, 24, 88, 0xff50f8ff } };
    static const Uint32 in = 0xb0206890, line = 0xffc8c800;
    int i, k, n;
    (void)task;
    if (menu) { options_draw(); return; }
    if (fight_on()) return;
    if (!alpha || !who || chao_current_area() == CHAO_AREA_KINDERGARTEN) return; /* its rooms' menus are there */
    /* what was drawn before may have left its own: the ball Sonic jumps in adds light, and the panel came out white */
    njColorBlendingMode(NJD_SOURCE_COLOR, NJD_COLOR_BLENDING_SRCALPHA);
    njColorBlendingMode(NJD_DESTINATION_COLOR, NJD_COLOR_BLENDING_INVSRCALPHA);
    ox = right ? 640 - 24 - WIDE : 24; oy = right ? 76 : 18; /* on the right, below the button's hint */ depth = 1.0F;
    corners(0, in);
    box(EDGE, 0, WIDE - 2 * EDGE, EDGE, in); box(0, EDGE, WIDE, HIGH - 2 * EDGE, in); box(EDGE, HIGH - EDGE, WIDE - 2 * EDGE, EDGE, in);
    depth = 1.1F;
    corners(16, line);
    box(EDGE, 0, WIDE - 2 * EDGE, 2, line); box(EDGE, HIGH - 2, WIDE - 2 * EDGE, 2, line);
    box(0, EDGE, 2, HIGH - 2 * EDGE, line); box(WIDE - 2, EDGE, 2, HIGH - 2 * EDGE, line);
    { /* the name */
        const char *name = of(who)->name;
        static const Sint8 edge[8][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 }, { -1, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 } };
        for (n = 0; n < 8 && name[n]; n++) {}
        const Float pitch = n > 7 ? 24 : 27;
        for (i = 0; i < n; i++) {
            depth = 1.2F;
            for (k = 0; k < 8; k++) letter(12 + i * pitch + edge[k][0], 13 + edge[k][1], (Uint8)name[i], 0xff000000);
            depth = 1.3F;
            letter(12 + i * pitch, 13, (Uint8)name[i], YELLOW);
        }
    }
    for (i = 0; i < SHOWN; i++) {
        const Float y = 44 + i * 52.5F;
        const Float tab[6][2] = { { 7, y }, { 7, y + 48 }, { 101, y }, { 101, y + 48 }, { 107, y + 7 }, { 107, y + 48 } };
        const int bar = now[i].total % 100, part = now[i].points % 1000 * 115 / 1000, full = (bar + 5) / 10;
        const int from = now[i].from / 100 == now[i].total / 100 ? (now[i].from % 100 + 5) / 10 : 0;
        depth = 1.1F;
        shape(tab, 6, 0x28ffffff); box(107, y + 7, 95, 41, 0x28ffffff);
        depth = 1.2F;
        box(76.5F, y + 28, 120.5F, 18.5F, 0xff000000);
        depth = 1.3F;
        /* what is over a thousand is orange on the yellow of the one before */
        box(79, y + 30.5F, 115, 5.5F, now[i].points >= 1000 ? YELLOW : 0xff888888);
        for (k = 0; k < 10; k++) box(79 + k * 11.75F, y + 38.5F, 9.25F, 5.5F, k >= full ? 0xff888888 : k >= from ? YELLOW : 0xff6060ff);
        depth = 1.4F;
        box(79, y + 30.5F, part, 5.5F, now[i].points >= 1000 ? 0xffff8800 : YELLOW);
        piece(11, y + 2, word[i].x, word[i].y, word[i].w, 24, word[i].color);
        piece(10, y + 26, 88, 24, 32, 24, 0xffff8800);
        digits(43, y + 26, 15.5F, 2, now[i].total / 100, YELLOW);
        digits(122, y + 6, 18.5F, 4, now[i].points, 0xffffffff);
    }
    if (cheer) {
        depth = 1.4F;
        piece(right ? -160 : WIDE + 60, 30, 120, 24, 128, 24, 0xffff7800);
    }
}

/* ---- the options */
#include "chao_options.inc"
static int fight_on(void) { if (fight) fight_draw(); return fight; }

/* ---- each step */
static void test(void);
/* SA2_CHAO_AREA=N: for tests, from the lobby straight to an area of garden.h: 5 the races' hall, 6 the kindergarten */
static void go_to_area(void)
{
    static int t, inside;
    /* SA2_KINDER=ADDRESS:ROOM: a room of the kindergarten, by the address, in decimal, of its kinder_request_room */
    if (chao_current_area() == CHAO_AREA_KINDERGARTEN && os_env("SA2_KINDER") && ++inside == 200) {
        const char *p = os_env("SA2_KINDER");
        const int at = atoi(p);
        while (*p && *p++ != ':') {}
        if (at) ((void (*)(int, int))at)(atoi(p), 0);
    }
    const char *area = os_env("SA2_CHAO_AREA");
    if (area && !os_env("SA2_CHAO_TEST") && chao_current_area() == CHAO_AREA_LOBBY && ++t == 100) chao_change_area(atoi(area));
}
static void panel_step(struct task *task)
{
    int i, n, seen = 0;
    (void)task;
    if (os_env("SA2_CHAO_TEST")) test();
    go_to_area();
    options_step();
    n = garden_object_count(GARDEN_OBJECT_CHAO);
    for (i = 0; i < n; i++) {
        struct task *chao = garden_active_object(GARDEN_OBJECT_CHAO, i);
        if (!chao) continue;
        if (chao == who) seen = 1;
        if (chao->work->flags & WORK_HELD_BY_PLAYER) { open_for(chao, 8); if (chao == who) seen = 1; }
    }
    if (!seen) { who = NULL; alpha = hold = cheer = 0; return; } /* it went away: hatched, reborn, or left behind */
    if (cheer) cheer--;
    for (i = 0; i < SHOWN; i++) {
        struct skill s;
        get(of(who), i, &s);
        const int to = s.level * 100 + s.bar, was = now[i].total;
        if (was != to) {
            now[i].total += to > was ? 1 : -1;
            if (hold < 120) hold = 120;
            if (now[i].total / 100 > was / 100) { cheer = 90; now[i].from = now[i].total; }
            if (now[i].from > now[i].total) now[i].from = now[i].total;
        } else {
            now[i].points = s.points;
            if (hold < 60) now[i].from = to;
        }
        if (now[i].total / 100 == s.level) now[i].points = s.points;
    }
    if (hold) { hold--; alpha += 32; if (alpha > 255) alpha = 255; }
    else { alpha -= 32; if (alpha <= 0) { alpha = 0; who = NULL; } }
}
static void panel_gone(struct task *task) { (void)task; options_gone(); manager = who = NULL; alpha = hold = cheer = 0; }
void chao_panel_start(void)
{
    if (manager) return;
    manager = task_create(TASK_WORK, 0, panel_step, "chao panel");
    if (!manager) return;
    options_read();
    manager->draw = panel_draw;
    manager->destructor = panel_gone;
}

/* A new Chao is colored before it has its place (chao_create of the build for other compilers), so its colors go to the first Chao's place and its
 * own stay black until it next changes shape: all are colored again once it has one */
void chao_panel_colors(void)
{
    int i;
    for (i = garden_object_count(GARDEN_OBJECT_CHAO); i-- > 0;) {
        struct task *chao = garden_active_object(GARDEN_OBJECT_CHAO, i);
        if (chao) chao_update_palette(of(chao), chao->work->tick);
    }
}

/* SA2_CHAO_TEST=KINDS: for tests, a Chao is made before the player, and every ten seconds it is given the next thing of KINDS, a letter each: a to y
 * the animals and Drives in the game's order (v to y the Drives), 1 to pick it up, 2 to
 * leave for the lobby and come back, 3 to make it ready to change its shape (into a swimmer), 4 to be reborn, 5 a garden fruit, 6 a Chao fruit, 7 to lay an egg with itself, 8 to forget the panel's numbers, 9 to put the others beside the player, 0 to make it strong, - to age an adult by a year, E F H S for an egg, a fruit, a hat or a seed in the player's hands, = to keep it before the camera from then on, . to wait */
static void test(void)
{
    static int t, next, pinned;
    static struct task *mine;
    static int away;
    const char *kinds = os_env("SA2_CHAO_TEST");
    NJS_POINT3 at;
    const int area = chao_current_area();
    if (area < CHAO_AREA_NEUTRAL || area > CHAO_AREA_DARK) {
        if (away == 1) { away = 2; t = 0; } /* the first step there */
        if (++t == 100) chao_change_area(away && os_env("SA2_CHAO_AREA") ? atoi(os_env("SA2_CHAO_AREA")) : CHAO_AREA_NEUTRAL);
        return;
    }
    if (!player_work[0] || away == 1) return;
    if (away == 2) { away = 0; t = 0; mine = garden_active_object(GARDEN_OBJECT_CHAO, 0); if (mine) tell(mine, "back"); }
    { /* the Chao may have become an egg, and another Chao */
        int i, found = 0;
        for (i = garden_object_count(GARDEN_OBJECT_CHAO); i-- > 0;) if (garden_active_object(GARDEN_OBJECT_CHAO, i) == mine) found = 1;
        if (mine && !found) {
            struct task *one = NULL;
            for (i = garden_object_count(GARDEN_OBJECT_CHAO); i-- > 0;) { struct task *c = garden_active_object(GARDEN_OBJECT_CHAO, i); if (c && of(c)->reincarnations) one = c; }
            if (!one) return;
            mine = one; tell(mine, "new");
        }
        if (mine) { static int type = -1; if (type != of(mine)->type) { type = of(mine)->type; os_log("chao is of type %d now", type); tell(mine, "shape"); } }
    }
    if (mine && os_env("SA2_CHAO_FORMS")) { /* every shape in every jewel and color, one after another, before the camera */
        static int form = -1, wait;
        const int looks = JEWELS + COLORS - 1;
        pinned = 1;
        if (--wait <= 0 && form < SHAPES * looks) {
            wait = atoi(os_env("SA2_CHAO_FORMS"));
            if (++form == SHAPES * looks) os_log("chao forms: all %d drawn", form);
            else {
                const int look = form % looks;
                of(mine)->texture = (Uint8)(look < JEWELS ? look : 0); of(mine)->color = (Uint8)(look < JEWELS ? 0 : look - JEWELS + 1);
                os_log("chao form: shape %d jewel %d color %d", shapes[form / looks], of(mine)->texture, of(mine)->color);
                rebuild(mine, shapes[form / looks]);
                if (!(CHAO_WORK(mine)->shape.flags & CHAO_SHAPE_JEWEL) != !of(mine)->texture) os_log("chao form: WRONG textures");
            }
        }
    }
    at = player_work[0]->pos;
    if (pinned && mine) {
        const Float s = njSin(player_work[0]->ang.y), c = njCos(player_work[0]->ang.y);
        mine->work->pos.x = at.x + s * 6.0F - c * 14.0F; mine->work->pos.z = at.z + c * 6.0F + s * 14.0F; mine->work->ang.y = pinned == 1 ? 0xc000 - player_work[0]->ang.y : 0;
    }
    if (!mine) {
        struct chao_gene gene;
        if (t++ < 1000) t = 1000;
        if (t < 1100) return;
        chao_new_gene(&gene);
        at.x += njCos(player_work[0]->ang.y) * 9.0F; at.z -= njSin(player_work[0]->ang.y) * 9.0F;
        mine = chao_create(&gene, NULL, NULL, &at, 0, garden_unused_chao());
        if (mine) { static const char name[8] = { 0x2c, 0x45, 0x41, 0x46 }; memcpy(of(mine)->name, name, 8); tell(mine, "made"); }
        t = 0;
        return;
    }
    static struct task *item;
    int i, there = 0;
    if (next && kinds[next - 1] == '9') for (i = garden_object_count(GARDEN_OBJECT_CHAO); i-- > 0;) { /* the others beside the player */
        struct task *one = garden_active_object(GARDEN_OBJECT_CHAO, i);
        if (!one || one == mine) continue;
        const struct chao_parameters *p = of(one);
        one->work->pos = at; one->work->pos.x += njSin(player_work[0]->ang.y) * (i & 1 ? 7 : -7); one->work->pos.z += njCos(player_work[0]->ang.y) * (i & 1 ? 7 : -7);
        if (t % 600 == 0) os_log("chao %d: type %d color %d texture %d shiny %d body %d", i, p->type, p->color, p->texture, p->shiny, p->body);
    }
    static struct task *given; /* it has to have landed */
    if (given && t % 600 == 160) { player_hand_task(0, given); given = NULL; }
    if (++t % 600 == 100 && kinds[next] == '.') next++; /* wait */
    else if (t % 600 == 100 && kinds[next]) {
        NJS_VECTOR speed = { 0.0F, 0.0F, 0.0F };
        const int kind = kinds[next++] - 'a';
        if (kinds[next - 1] != '2') player_let_go(0); /* a held Chao comes along */
        switch (kinds[next - 1]) {
        case '0': for (i = 0; i < 5; i++) { int n; for (n = 0; n < 30; n++) add(mine, i, 100); of(mine)->stats[skill_of[i]] = 1500; } tell(mine, "strong"); return;
        case '9': return;
        case '=': pinned = 1; return;
        case 'E': { struct task *egg = make_egg(0, 3); if (egg) player_hand_task(0, egg); return; }
        case 'F': case 'H': case 'S': {
            struct task *thing = kinds[next - 1] == 'F' ? garden_fruit_create(GARDEN_FRUIT_HEART, &at, 0, &speed) : kinds[next - 1] == 'H' ? garden_drop_headgear(GARDEN_HEADGEAR_SKULL, &at, 0, &speed) : garden_seed_create(4, &at, 0, &speed);
            given = thing; pinned = 1; /* the Chao out of its reach */
            return; }
        case '-': os_log("chao years: adult %d, life %d of %d", of(mine)->adult_age, of(mine)->life, of(mine)->lifespan);
            if (of(mine)->type == CHAO_CHILD) chao_change_form(mine, CHAO_NORMAL_ADULT);
            of(mine)->age_timer = 0xfff0; return;
        case '1': player_hand_task(0, mine); return;
        case '2': tell(mine, "leaves"); away = 1; t = 0; chao_change_area(CHAO_AREA_LOBBY); return;
        case '3': of(mine)->fly_swim = -1.0F; of(mine)->evolution = 1.0F; return;
        case '4': add(mine, 0, 1550); tell(mine, "dies"); of(mine)->life = 0; of(mine)->affection = 100; CHAO_WORK(mine)->flags |= CHAO_AGES; return;
        case '8': { /* as a Chao from before the panel */
            struct chao_parameters *p = of(mine);
            memset(p->unk_34, 0, sizeof p->unk_34); memset(p->unk_64, 0, sizeof p->unk_64);
            p->stats[CHAO_SWIM] = 777; p->stats[CHAO_RUN] = 9999; tell(mine, "from before"); return; }
        case '7': {
            struct chao_gene gene;
            chao_new_gene(&gene);
            struct task *egg = chao_create_egg(&gene, &at, EGG_LAID, garden_unused_chao());
            chao_panel_breed(mine, mine, egg);
            tell(mine, "parent"); if (egg) tell(egg, "egg");
            return; }
        }
        at.y += 2.0F;
        if (kind < 0) chao_emotion_add(mine, CHAO_HUNGER, 10000);
        if (kind < 0) garden_fruit_create(kinds[next - 1] == '6' ? GARDEN_FRUIT_CHAO : GARDEN_FRUIT_NEUTRAL, &at, 0, &speed);
        else if (kind < ANIMAL_KINDS) garden_minimal_create(kind, &at, 0, &speed);
        else garden_drive_create(kind - ANIMAL_KINDS, &at, &speed);
        item = NULL;
    }
    if (next && kinds[next - 1] >= 'A' && kinds[next - 1] <= 'Z') return; /* the player's to keep */
    /* held out to it, as a player does: the Chao is kept at the hands until it takes the thing */
    const int category = next && kinds[next - 1] < 'a' ? GARDEN_OBJECT_FRUIT : GARDEN_OBJECT_MINIMAL;
    for (i = garden_object_count(category); i-- > 0;) {
        struct task *one = garden_active_object(category, i);
        if (one && one == item) there = 1;
        if (one && !item && t % 600 == 130) { item = one; there = 1; player_hand_task(0, one); }
    }
    if (there && item->work->flags & WORK_HELD_BY_PLAYER && t % 600 < 400) {
        mine->work->pos.x = item->work->pos.x; mine->work->pos.z = item->work->pos.z; mine->work->pos.y = player_work[0]->pos.y;
    }
}
