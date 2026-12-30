/* The Chao options: SELECT in a garden opens them. Part of chao_panel.c, whose drawing they use. All of it is off until the player turns it on:
 * faster skills, no old age, and an editor of a Chao's levels, shape, colors and happiness. Kept beside the saves, in .chao */
extern unsigned port_buttons, port_pad_taken; /* hardware.c: what is held; whether the game is to see none of it */
extern int os_card_read(const char *name, void *to, int at, int bytes);
extern int os_card_write(const char *name, const void *from, int bytes);
enum { UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8, BACK = 32, LOOK = 64, SELECT = 4096 };

static struct { Uint8 mark, faster, ageless, editor; } options;
static const Uint8 times[4] = { 1, 2, 5, 10 };
int chao_panel_growth(int points) { return points > 0 ? points * times[options.faster & 3] : points; }
int chao_panel_ageless(void) { return options.ageless; }
static void options_read(void)
{
    if (!os_card_read(".chao", &options, 0, sizeof options) || options.mark != 'C') memset(&options, 0, sizeof options);
    options.mark = 'C'; options.faster &= 3;
}

enum { FASTER, AGELESS, EDITOR, WHOSE, LEVELS, SHAPE = LEVELS + SHOWN, COLOR, JEWEL, HAPPY, ROWS };
static const Uint8 shapes[] = { CHAO_CHILD, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22 };
/* as body_palette of the game's model.c has them, not the later versions' */
static const char *const colors[] = { "Normal", "Dark gray", "Gray", "White", "Lavender", "Mint", "Rose", "Red", "Blue", "Green", "Magenta", "Gold", "Sky blue" };
enum { COLORS = 13, JEWELS = 15, SHAPES = sizeof shapes };
static int row, held_for, closing;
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
static void change(int by)
{
    struct chao_parameters *p = edited ? of(edited) : NULL;
    switch (row) {
    case FASTER: options.faster = (Uint8)turned(options.faster, by, 4); return;
    case AGELESS: options.ageless ^= 1; return;
    case EDITOR: options.editor ^= 1; return;
    }
    if (!p) return;
    if (row >= LEVELS && row < SHAPE) {
        struct skill s;
        get(p, row - LEVELS, &s);
        set_level(p, row - LEVELS, s.level + (held_for > 90 ? by * 5 : by));
        return;
    }
    switch (row) {
    case WHOSE: edited = neighbor(edited, by); return;
    case SHAPE: os_log("chao shape %d to %d", p->type, shapes[turned(shape_of(p), by, SHAPES)]); chao_change_form(edited, shapes[turned(shape_of(p), by, SHAPES)]); return;
    case HAPPY: {
        int now = p->affection + by * 10;
        p->affection = (Sint16)(now > 100 ? 100 : now < -100 ? -100 : now);
        return; }
    case COLOR: p->color = (Uint8)turned(p->color, by, COLORS); p->texture = 0; break;
    case JEWEL: p->texture = (Uint8)turned(p->texture, by, JEWELS); p->color = 0; break; /* a jewel sets a color of its own */
    }
    chao_change_form(edited, p->type); /* a body built anew: the game itself never takes a color away.
     * (Its shiny Chao are not offered: the Dreamcast's never make the shine, and drawing one reads junk; making it hangs on some shapes) */
}
static int rows(void) { return !options.editor ? EDITOR + 1 : edited ? ROWS : WHOSE; }

static void options_step(void)
{
    const int area = chao_current_area();
    const unsigned now = port_buttons, press = now & ~were;
    static int alone;
    were = now;
    if (closing) { if (!now) { closing = 0; port_pad_taken = 0; } return; } /* the game must not see the button that closed it */
    if (!menu) {
        if (press & SELECT) alone = now == SELECT;
        else if (now & ~SELECT) alone = 0;
        if (now || !alone) return;
        alone = 0;
        if (area < CHAO_AREA_NEUTRAL || area > CHAO_AREA_DARK || !player_work[0] || !pad_is_enabled()) return;
        menu = 1; row = 0; held_for = 0; port_pad_taken = 1;
        edited = nearest();
        return;
    }
    if (edited && !still_there(edited)) edited = nearest();
    if (press & (BACK | SELECT)) {
        menu = 0; closing = 1;
        if (!os_card_write(".chao", &options, sizeof options)) os_log("the Chao options are not kept");
        return;
    }
    if (press) held_for = 0;
    else if (now & (UP | DOWN | LEFT | RIGHT)) held_for++;
    if (press || (held_for > 24 && held_for % 5 == 0)) {
        if (now & UP) row = turned(row, -1, rows());
        else if (now & DOWN) row = turned(row, 1, rows());
        else if (now & (LEFT | RIGHT) && (press || row >= LEVELS)) change(now & LEFT ? -1 : 1);
    }
    if (row >= rows()) row = rows() - 1;
}
static void options_gone(void) { menu = closing = 0; edited = NULL; port_pad_taken = 0; }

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
    static const char *const label[ROWS] = { "Faster skills", "No old age", "Chao editor", "Chao", "Swim", "Fly", "Run", "Power", "Stamina", "Shape", "Color", "Jewel", "Happiness" };
    static const char *const often[4] = { "Off", "x2", "x5", "x10" };
    const int n = rows(), before = alpha;
    const Float tall = 84 + n * 26 + (n > EDITOR + 1 ? 8 : 0);
    int i;
    if (port_buttons & LOOK) return; /* to see the Chao behind it */
    njColorBlendingMode(NJD_SOURCE_COLOR, NJD_COLOR_BLENDING_SRCALPHA);
    njColorBlendingMode(NJD_DESTINATION_COLOR, NJD_COLOR_BLENDING_INVSRCALPHA);
    alpha = 255;
    ox = 100; oy = (480 - tall) / 2;
    depth = 2.0F; box(0, 0, 440, tall, 0xff20c8c8);
    depth = 2.1F; box(3, 3, 434, tall - 6, 0xf0103048);
    depth = 2.2F; text(18, 14, "Chao options", 0xff50f8ff);
    for (i = 0; i < n; i++) {
        const struct chao_parameters *p = edited ? of(edited) : NULL;
        const Float y = 46 + i * 26 + (i > EDITOR ? 8 : 0);
        const char *value = "";
        if (i == row) { depth = 2.2F; box(8, y - 3, 424, 25, 0xff285878); }
        depth = 2.3F;
        switch (i) {
        case FASTER: value = often[options.faster]; break;
        case AGELESS: value = options.ageless ? "On" : "Off"; break;
        case EDITOR: value = options.editor ? "On" : "Off"; break;
        case WHOSE: {
            int k;
            for (k = 0; k < 7 && p->name[k]; k++) letter(238 + k * 16, y, (Uint8)p->name[k], YELLOW);
            if (!k) value = "No name";
            break; }
        case SHAPE: value = shape_name(p->type); break;
        case COLOR: value = colors[p->color < COLORS ? p->color : 0]; break;
        case JEWEL: value = p->texture ? number(p->texture) : "None"; break;
        case HAPPY: value = number(p->affection); break;
        default: { struct skill s; get(of(edited), i - LEVELS, &s); value = number(s.level); }
        }
        text(20, y, label[i], i == row ? YELLOW : 0xffffffff);
        text(238, y, value, i == row ? YELLOW : 0xffffffff);
    }
    depth = 2.2F; text(18, tall - 30, "B Close  Hold X to look", 0xff90b8c8);
    alpha = before;
}
