/* The Chao options: SELECT in a garden opens them. Part of chao_panel.c, whose drawing they use. All of it is off until the player turns it on:
 * faster skills, no old age, and an editor of a Chao's levels, looks and animal parts, with new eggs, on pages that L and R turn. Kept beside the saves, in .chao */
extern unsigned port_buttons, port_pad_taken; /* hardware.c: what is held; whether the game is to see none of it */
extern int os_card_read(const char *name, void *to, int at, int bytes);
extern int os_card_write(const char *name, const void *from, int bytes);
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, DO = 16, BACK = 32, LOOK = 64, BEFORE = 256 | 1024, AFTER = 512 | 2048, SELECT = 4096 };

static struct chao_file options;
static const Uint8 times[4] = { 1, 2, 5, 10 };
int chao_panel_growth(int points) { return points > 0 ? points * times[options.faster & 3] : points; }
int chao_panel_ageless(void) { return options.ageless; }
static void options_read(void)
{
    memset(&options, 0, sizeof options);
    if (!os_card_read(".chao", &options, 0, sizeof options)) { memset(&options, 0, sizeof options); os_card_read(".chao", &options, 0, 4); }
    if (options.mark != 'C') memset(&options, 0, sizeof options);
    options.mark = 'C'; options.faster &= 3;
    if (options.rings < 0 || options.rings > CHAO_RINGS_MOST) options.rings = 0;
    if (os_env("SA2_RINGS")) options.rings = atoi(os_env("SA2_RINGS")); /* for tests */
}

enum { FASTER, AGELESS, EDITOR, WHOSE, LEVELS, HAPPY = LEVELS + SHOWN, GROW, SHAPE, COLOR, JEWEL, HAT, MEDAL, PART_ALL, PARTS, EGG_COLOR = PARTS + CHAO_PART_SLOTS, EGG_JEWEL, EGG_LAY, RINGS, SHOP, SELL = SHOP + 9, RANK, PRIZE, START_FIGHT, EYES, MOUTH, GRADES, LETTERS = GRADES + SHOWN, THINGS = LETTERS + 7 };
static const struct { const char *name; Uint8 n, rows[12]; } pages[] = {
    { "Chao options", 3, { FASTER, AGELESS, EDITOR } },
    { "Black Market", 11, { RINGS, SHOP, SHOP + 1, SHOP + 2, SHOP + 3, SHOP + 4, SHOP + 5, SHOP + 6, SHOP + 7, SHOP + 8, SELL } },
    { "Chao Karate", 4, { WHOSE, RANK, PRIZE, START_FIGHT } },
    { "Skills", 8, { WHOSE, LEVELS, LEVELS + 1, LEVELS + 2, LEVELS + 3, LEVELS + 4, HAPPY, GROW } },
    { "Grades", 6, { WHOSE, GRADES, GRADES + 1, GRADES + 2, GRADES + 3, GRADES + 4 } },
    { "Name", 8, { WHOSE, LETTERS, LETTERS + 1, LETTERS + 2, LETTERS + 3, LETTERS + 4, LETTERS + 5, LETTERS + 6 } },
    { "Looks", 8, { WHOSE, SHAPE, COLOR, JEWEL, EYES, MOUTH, HAT, MEDAL } },
    { "Animal parts", 10, { WHOSE, PART_ALL, PARTS, PARTS + 1, PARTS + 2, PARTS + 3, PARTS + 4, PARTS + 5, PARTS + 6, PARTS + 7 } },
    { "New egg", 3, { EGG_COLOR, EGG_JEWEL, EGG_LAY } },
};
enum { PAGES = sizeof pages / sizeof *pages, MARKET_PAGE = 1, KARATE_PAGE, EDITOR_PAGES, EGG_PAGE = PAGES - 1 };
static const Uint8 shapes[] = { CHAO_CHILD, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22 };
/* as body_palette of the game's model.c has them, not the later versions' */
static const char *const colors[] = { "Normal", "Dark gray", "Gray", "White", "Lavender", "Mint", "Rose", "Red", "Blue", "Green", "Magenta", "Gold", "Sky blue" };
enum { COLORS = 13, JEWELS = 15, HATS = 4, MEDALS = 27, SHAPES = sizeof shapes };
static const char *const jewels[JEWELS] = { "None", "Gold", "Silver", "Ruby", "Jade", "Sapphire", "Magenta", "Amber", "Amethyst", "Emerald", "Garnet", "Cobalt", "Steel", "Pearl", "Midnight" }; /* our names, by their looks */
static const char *const hats[HATS] = { "None", "Pumpkin", "Skull", "Egg shell" }; /* GARDEN_HEADGEAR_ */
/* by enum animal_kind; the three without a name have no parts */
static const char *const animals[ANIMAL_KINDS] = { "Penguin", "Seal", "Otter", "Rabbit", "Cheetah", "Boar", "Bear", "Tiger", "Gorilla", "Peacock", "Parrot", "Condor", "Skunk", "Sheep", "Raccoon",
    "", "", "", "Dragon", "Unicorn", "Phoenix" };
static int page, row, held_for, closing, all_kind, egg_color, egg_jewel, laid; /* laid: 1 an egg came, -1 there is no room */
static unsigned were;
static struct task *edited;

static int living(struct task *chao) { return chao && of(chao)->type >= CHAO_CHILD && of(chao)->type <= CHAO_DARK_CHAOS; }
static int still_there(struct task *chao)
{
    int i;
    for (i = garden_object_count(GARDEN_OBJECT_CHAO); i-- > 0;) if (garden_active_object(GARDEN_OBJECT_CHAO, i) == chao) return living(chao);
    return 0;
}
/* the held one, or the nearest */
static struct task *nearest(void)
{
    struct task *best = NULL;
    Float least = 0.0F;
    int i;
    for (i = garden_object_count(GARDEN_OBJECT_CHAO); i-- > 0;) {
        struct task *one = garden_active_object(GARDEN_OBJECT_CHAO, i);
        if (!living(one)) continue;
        if (one->work->flags & WORK_HELD_BY_PLAYER) return one;
        const Float x = one->work->pos.x - player_work[0]->pos.x, z = one->work->pos.z - player_work[0]->pos.z, d = x * x + z * z;
        if (!best || d < least) { best = one; least = d; }
    }
    return best;
}
static struct task *neighbor(struct task *chao, int by)
{
    const int n = garden_object_count(GARDEN_OBJECT_CHAO);
    int i, at = 0;
    for (i = 0; i < n; i++) if (garden_active_object(GARDEN_OBJECT_CHAO, i) == chao) at = i;
    for (i = 0; i < n; i++) {
        at = (at + by + n) % n;
        if (living(garden_active_object(GARDEN_OBJECT_CHAO, at))) return garden_active_object(GARDEN_OBJECT_CHAO, at);
    }
    return chao;
}
static int turned(int value, int by, int count) { return (value + by + count) % count; }
/* a body built anew. The game never takes a jewel off, so its mark stays on the Chao, whose own textures are then looked for among the 10 of the shine: a crash */
static void rebuild(struct task *chao, int form)
{
    Uint32 *flags = &CHAO_WORK(chao)->shape.flags;
    const Uint32 jewel = *flags & CHAO_SHAPE_JEWEL;
    *flags &= ~CHAO_SHAPE_JEWEL; /* a jewel it has now sets it again */
    if (!chao_change_form(chao, form)) *flags |= jewel;
}
static int shape_of(const struct chao_parameters *p) { int i; for (i = 0; i < SHAPES; i++) if (shapes[i] == p->type) return i; return 0; }
static void set_level(struct chao_parameters *p, int i, int level)
{
    struct skill s;
    get(p, i, &s);
    if (level < 0) level = 0;
    if (level > TOP) level = TOP;
    if (level < s.level) s.points = s.points * level / s.level;
    for (; s.level < level; s.level++) s.points += per_level(s.grade);
    if (s.points > POINTS_TOP) s.points = POINTS_TOP;
    s.level = level; s.bar = 0;
    put(p, i, &s);
    p->stats[skill_of[i]] = (Uint16)(level * 50); /* what the races go by */
    if (p->best_stats[skill_of[i]] < p->stats[skill_of[i]]) p->best_stats[skill_of[i]] = p->stats[skill_of[i]];
}
static void text(Float x, Float y, const char *s, Uint32 color);
static const char *number(int value);
#include "chao_market.inc"
#include "chao_karate.inc"
/* the points a level is worth go by the grade; the bars and levels do not */
static void set_grade(struct chao_parameters *p, int i, int grade)
{
    struct skill s;
    int n;
    get(p, i, &s);
    s.grade = grade;
    for (s.points = n = 0; n < s.level; n++) s.points += per_level(grade);
    if (s.points > POINTS_TOP) s.points = POINTS_TOP;
    put(p, i, &s);
}
/* a name's letters are the font's codes, ASCII less 32; the first 0 ends it */
static const char alphabet[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!?-.&'";
static void turn_letter(char *at, int by)
{
    const int n = sizeof alphabet - 1;
    int i, now = 0;
    for (i = 0; i < n; i++) if (alphabet[i] - ' ' == *at) now = i;
    *at = (char)(alphabet[turned(now, by, n)] - ' ');
}
static void end_name(void)
{
    int i;
    if (!edited) return;
    for (i = 1; i < 8; i++) if (!of(edited)->name[i - 1]) of(edited)->name[i] = 0;
}
/* a dark Chao's eyes and a Chaos Chao's whole face go by the shape */
static int own_mouth(const struct chao_parameters *p) { return p->type < CHAO_CHAOS; }
static int own_eyes(const struct chao_parameters *p) { return own_mouth(p) && (p->type == CHAO_CHILD || (p->type - CHAO_NORMAL_ADULT) % 3 != 2); }
enum { EYE_KINDS = CHAO_EYE_CHAOS, MOUTH_KINDS = 13 };
static int has_part(const struct chao_parameters *p, int kind, int slot)
{
    return kind == CHAO_NO_PART || (p->type == CHAO_CHILD ? chao_child_has_animal_part(kind, slot) : chao_adult_has_animal_part(kind, slot));
}
static int next_kind(int kind, int by) { return turned(kind + 1, by, ANIMAL_KINDS + 1) - 1; } /* CHAO_NO_PART is one of them */
static void lay_egg(void)
{
    laid = make_egg(egg_color, egg_jewel) ? 1 : -1;
    os_log("chao egg: color %d jewel %d, %s", egg_color, egg_jewel, laid > 0 ? "laid" : "not laid");
}
static void change(int what, int by, int press)
{
    struct chao_parameters *p = edited ? of(edited) : NULL;
    int i, kind;
    switch (what) {
    case FASTER: options.faster = (Uint8)turned(options.faster, by, 4); return;
    case AGELESS: options.ageless ^= 1; return;
    case EDITOR: options.editor ^= 1; return;
    case EGG_COLOR: egg_color = turned(egg_color, by, COLORS); egg_jewel = laid = 0; return;
    case EGG_JEWEL: egg_jewel = turned(egg_jewel, by, JEWELS); egg_color = laid = 0; return;
    case EGG_LAY: if (press) lay_egg(); return;
    case RANK: rank = turned(rank, by, options.beaten < RANKS ? options.beaten + 1 : RANKS); return;
    }
    if (what == SELL) { if (press && port_buttons & DO) sell(); return; }
    if (what >= SHOP && what < SHOP + SHELVES) { if (press && port_buttons & DO) buy(what - SHOP); return; }
    if (!p) return;
    if (what >= LEVELS && what < HAPPY) {
        struct skill s;
        get(p, what - LEVELS, &s);
        set_level(p, what - LEVELS, s.level + (held_for > 90 ? by * 5 : by));
        return;
    }
    if (what >= GRADES && what < LETTERS) {
        struct skill s;
        get(p, what - GRADES, &s);
        set_grade(p, what - GRADES, turned(s.grade, by, GRADE_S + 1));
        return;
    }
    if (what >= LETTERS) { turn_letter(&p->name[what - LETTERS], by); return; }
    if (what >= PARTS && what < PARTS + CHAO_PART_SLOTS) {
        const int slot = what - PARTS;
        kind = p->animal_parts[slot];
        do kind = next_kind(kind, by); while (!has_part(p, kind, slot));
        chao_set_animal_part(edited, slot, kind);
        return;
    }
    switch (what) {
    case EYES: if (own_eyes(p)) { p->eye = (Sint8)turned(p->eye, by, EYE_KINDS); chao_face_init(edited); } return;
    case MOUTH: if (own_mouth(p)) { p->mouth = (Sint8)turned(p->mouth, by, MOUTH_KINDS); chao_face_init(edited); } return;
    case WHOSE: end_name(); edited = neighbor(edited, by); return;
    case PART_ALL:
        do all_kind = next_kind(all_kind, by); while (all_kind != CHAO_NO_PART && !*animals[all_kind]);
        for (i = 0; i < CHAO_PART_SLOTS; i++) chao_set_animal_part(edited, i, has_part(p, all_kind, i) ? all_kind : CHAO_NO_PART);
        return;
    case HAT: p->hat = (Uint8)turned(p->hat < HATS ? p->hat : 0, by, HATS); return;
    case MEDAL:
        i = p->medal < MEDALS ? p->medal : 0;
        do i = turned(i, by, MEDALS); while (i && !chao_medal_models[i]);
        p->medal = (Uint8)i;
        return;
    case GROW: /* the cocoon comes by itself, once the Chao is at rest */
        if (press && p->type == CHAO_CHILD) p->evolution = chao_tuning.evolution_threshold;
        return;
    case SHAPE: rebuild(edited, shapes[turned(shape_of(p), by, SHAPES)]); return;
    case HAPPY: {
        int now = p->affection + by * 10;
        p->affection = (Sint16)(now > 100 ? 100 : now < -100 ? -100 : now);
        return; }
    case COLOR: p->color = (Uint8)turned(p->color, by, COLORS); p->texture = 0; break;
    case JEWEL: p->texture = (Uint8)turned(p->texture, by, JEWELS); p->color = 0; break; /* a jewel sets a color of its own */
    }
    rebuild(edited, p->type); /* a body built anew: the game itself never takes a color away.
     * (Its shiny Chao are not offered: the Dreamcast's never make the shine, and drawing one reads junk; making it hangs on some shapes) */
}
static int has_page(int n)
{
    if (n == 0 || n == MARKET_PAGE) return 1;
    if (n == KARATE_PAGE) return edited != NULL;
    return options.editor && (edited || n == EGG_PAGE);
}
static void turn_page(int by)
{
    end_name();
    do page = turned(page, by, PAGES); while (!has_page(page));
    row = page == MARKET_PAGE; laid = 0; short_of = -1;
}

static void options_step(void)
{
    const int area = chao_current_area();
    const unsigned now = port_buttons, press = now & ~were;
    static int alone;
    were = now;
    if (closing) { if (!now) { closing = 0; port_pad_taken = 0; } return; } /* the game must not see the button that closed it */
    if (fight) { fight_step(press); if (!fight) { menu = 0; closing = 1; } return; }
    if (!menu) {
        if (press & SELECT) alone = now == SELECT;
        else if (now & ~SELECT) alone = 0;
        if (now || !alone) return;
        alone = 0;
        if (area < CHAO_AREA_NEUTRAL || area > CHAO_AREA_DARK || !player_work[0] || !pad_is_enabled()) return;
        menu = 1; page = row = laid = 0; all_kind = CHAO_NO_PART; held_for = 0; port_pad_taken = 1;
        edited = nearest(); stock_shelves();
        if (rank > options.beaten || rank >= RANKS) rank = 0;
        return;
    }
    if (!edited || !still_there(edited)) edited = nearest();
    if (!has_page(page)) page = row = 0;
    if (press & (BACK | SELECT)) {
        end_name(); menu = 0; closing = 1;
        options_write();
        return;
    }
    if (press) held_for = 0;
    else if (now & (UP | DOWN | LEFT | RIGHT)) held_for++;
    if (press & DO && pages[page].rows[row] == START_FIGHT) { if (fight_start()) menu = 0; return; }
    if (press & BEFORE) turn_page(-1);
    else if (press & AFTER) turn_page(1);
    else if (press & (UP | DOWN | LEFT | RIGHT | DO) || (held_for > 24 && held_for % 5 == 0)) {
        const int fresh = press != 0;
        if (now & UP) row = turned(row, -1, pages[page].n);
        else if (now & DOWN) row = turned(row, 1, pages[page].n);
        else if (now & (LEFT | RIGHT | DO) && (fresh || page)) change(pages[page].rows[row], now & LEFT ? -1 : 1, fresh);
    }
    if (row >= pages[page].n) row = pages[page].n - 1;
}
static void options_gone(void) { if (fight) { fight = 0; camera_remove_mode(0, camera_top(0)); } menu = closing = 0; edited = NULL; port_pad_taken = 0; }

static void text(Float x, Float y, const char *s, Uint32 color)
{
    for (; *s; s++, x += 16) if (*s != ' ') letter(x, y, (Uint8)(*s - ' '), color);
}
static const char *number(int value)
{
    static char s[8];
    char *p = s + 7;
    const int less = value < 0;
    if (less) value = -value;
    do *--p = (char)('0' + value % 10); while (value /= 10);
    if (less) *--p = '-';
    return p;
}
static const char *shape_name(int type)
{
    static const char *const kind[] = { "Normal", "Swim", "Fly", "Run", "Power" }, *const side[] = { "", "Hero ", "Dark " };
    static char s[16];
    if (type == CHAO_CHILD) return "Child";
    strcpy(s, side[(type - CHAO_NORMAL_ADULT) % 3]);
    if (type >= CHAO_CHAOS) strcpy(s, side[type - CHAO_CHAOS]);
    strcat(s, type >= CHAO_CHAOS ? "Chaos" : kind[(type - CHAO_NORMAL_ADULT) / 3]);
    return s;
}
static void options_draw(void)
{
    static const char *const label[THINGS] = { "Faster skills", "No old age", "Chao editor", "Chao", "Swim", "Fly", "Run", "Power", "Stamina", "Happiness", "Grow up",
        "Shape", "Color", "Jewel", "Hat", "Medal", "All of", "Arms", "Ears", "Forehead", "Horns", "Legs", "Tail", "Wings", "Face", "Color", "Jewel", "Lay the egg", "Your rings", "", "", "", "", "", "", "", "", "", "Sell", "Opponent", "Prize", "Fight",
        "Eyes", "Mouth", "Swim", "Fly", "Run", "Power", "Stamina", "Letter 1", "Letter 2", "Letter 3", "Letter 4", "Letter 5", "Letter 6", "Letter 7" };
    static const char *const grade_name[] = { "E", "D", "C", "B", "A", "S" };
    static const char *const often[4] = { "Off", "x2", "x5", "x10" };
    const int n = pages[page].n, before = alpha;
    const Float tall = 90 + n * 26;
    int i;
    if (port_buttons & LOOK) return; /* to see the Chao behind it */
    njColorBlendingMode(NJD_SOURCE_COLOR, NJD_COLOR_BLENDING_SRCALPHA);
    njColorBlendingMode(NJD_DESTINATION_COLOR, NJD_COLOR_BLENDING_INVSRCALPHA);
    alpha = 255;
    ox = 100; oy = (480 - tall) / 2;
    depth = 2.0F; box(0, 0, 440, tall, 0xff20c8c8);
    depth = 2.1F; box(3, 3, 434, tall - 6, 0xf0103048);
    depth = 2.2F; text(18, 14, pages[page].name, 0xff50f8ff);
    { int k, at = 0, all = 0;
        for (k = 0; k < PAGES; k++) if (has_page(k)) { all++; if (k <= page) at++; }
        text(326, 14, number(at), 0xff90b8c8); text(358, 14, "of", 0xff90b8c8); text(406, 14, number(all), 0xff90b8c8); }
    for (i = 0; i < n; i++) {
        const struct chao_parameters *p = edited ? of(edited) : NULL;
        const int what = pages[page].rows[i];
        const Float y = 48 + i * 26;
        const char *value = "";
        if (i == row) { depth = 2.2F; box(8, y - 3, 424, 25, 0xff285878); }
        depth = 2.3F;
        switch (what) {
        case FASTER: value = often[options.faster]; break;
        case AGELESS: value = options.ageless ? "On" : "Off"; break;
        case EDITOR: value = options.editor ? "On" : "Off"; break;
        case WHOSE: {
            int k;
            for (k = 0; k < 7 && p->name[k]; k++) letter(238 + k * 16, y, (Uint8)p->name[k], YELLOW);
            if (!k) value = "No name";
            break; }
        case HAPPY: value = number(p->affection); break;
        case GROW: value = p->type != CHAO_CHILD ? "Grown" : p->evolution >= chao_tuning.evolution_threshold ? "Soon" : "Press A"; break;
        case SHAPE: value = shape_name(p->type); break;
        case COLOR: value = colors[p->color < COLORS ? p->color : 0]; break;
        case JEWEL: value = jewels[p->texture < JEWELS ? p->texture : 0]; break;
        case HAT: value = hats[p->hat < HATS ? p->hat : 0]; break;
        case MEDAL: value = p->medal ? number(p->medal) : "None"; break;
        case PART_ALL: value = all_kind < 0 ? "None" : animals[all_kind]; break;
        case EGG_COLOR: value = colors[egg_color]; break;
        case EGG_JEWEL: value = jewels[egg_jewel]; break;
        case EGG_LAY: value = laid > 0 ? "Done" : laid ? "No room" : "Press A"; break;
        case RINGS: value = number(options.rings); break;
        case RANK: value = ranks[rank].name; break;
        case PRIZE: value = number(ranks[rank].prize * 10); break;
        case START_FIGHT: value = "Press A"; break;
        case EYES: value = own_eyes(p) ? number(p->eye) : "By shape"; break;
        case MOUTH: value = own_mouth(p) ? number(p->mouth) : "By shape"; break;
        case SELL: {
            struct thing t;
            if (!held_thing(&t)) { value = "Hold one"; break; }
            text(110, y, t.kind == 255 ? "Fruit" : thing_name(&t), 0xffffffff);
            text(346, y, number(t.price), i == row ? YELLOW : 0xffffffff);
            break; }
        default:
            if (what >= LETTERS) { const Uint8 code = (Uint8)p->name[what - LETTERS]; if (code) letter(238, y, code, i == row ? YELLOW : 0xffffffff); else value = "_"; }
            else if (what >= GRADES) { struct skill k; get(of(edited), what - GRADES, &k); value = grade_name[k.grade]; }
            else if (what >= SHOP) value = price(what - SHOP);
            else if (what >= PARTS) { const int kind = p->animal_parts[what - PARTS]; value = kind < 0 || kind >= ANIMAL_KINDS ? "None" : animals[kind]; }
            else { struct skill k; get(of(edited), what - LEVELS, &k); value = number(k.level); }
        }
        text(20, y, what >= SHOP && what < SHOP + SHELVES ? thing_name(&shelf[what - SHOP]) : label[what], i == row ? YELLOW : 0xffffffff);
        text(page == MARKET_PAGE ? 282 : 238, y, value, i == row ? YELLOW : 0xffffffff);
    }
    depth = 2.2F; text(18, tall - 32, "L R Page  B Close  X Look", 0xff90b8c8);
    alpha = before;
}
