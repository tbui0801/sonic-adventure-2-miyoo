/* The Black Market, as a page of the menu: the later versions' shop, which the Dreamcast's game has not. Its rings are those a stage is cleared with
 * (port_bank_rings, hardware.c), and each clear brings new things. The prices are ours. Part of chao_options.inc */
enum { FRUIT, SEED, HAT_FOR_SALE, EGG, SHELVES = 7 };
struct thing { Uint8 what, kind, color, jewel; Uint16 price; };
static struct thing shelf[SHELVES];
static int short_of = -1; /* the shelf last asked for that was too dear, or for which there was no room */
static const struct { const char *name; Uint8 kind; Uint16 price; } fruits[] = {
    { "Round fruit", GARDEN_FRUIT_ROUND, 40 }, { "Triangle fruit", GARDEN_FRUIT_TRIANGLE, 40 }, { "Square fruit", GARDEN_FRUIT_SQUARE, 40 },
    { "Hero fruit", GARDEN_FRUIT_HERO, 80 }, { "Dark fruit", GARDEN_FRUIT_DARK, 80 }, { "Chao fruit", GARDEN_FRUIT_CHAO, 200 }, { "Heart fruit", GARDEN_FRUIT_HEART, 250 } };
static const char *const seeds[] = { "Tree seed 1", "Tree seed 2", "Tree seed 3", "Hero seed 1", "Hero seed 2", "Hero seed 3", "Dark seed 1", "Dark seed 2", "Dark seed 3" };
static unsigned drawn;
static int draw_lot(int n) { drawn = drawn * 1103515245u + 12345u; return (int)((drawn >> 16) % (unsigned)n); }
static void stock_shelves(void)
{
    int i;
    drawn = options.stock * 2654435761u + 77u;
    memset(shelf, 0, sizeof shelf);
    for (i = 0; i < SHELVES; i++) {
        struct thing *t = &shelf[i];
        if (i < 2) { t->what = FRUIT; do t->kind = (Uint8)draw_lot(sizeof fruits / sizeof *fruits); while (i && t->kind == shelf[0].kind); t->price = fruits[t->kind].price; }
        else if (i == 2) { t->what = SEED; t->kind = (Uint8)draw_lot(9); t->price = t->kind < 3 ? 150 : 250; }
        else if (i == 3) { t->what = HAT_FOR_SALE; t->kind = (Uint8)(1 + draw_lot(HATS - 1)); t->price = 500; }
        else if (i < 6) { t->what = EGG; do t->color = (Uint8)(1 + draw_lot(COLORS - 1)); while (i == 5 && t->color == shelf[4].color); t->price = (Uint16)(300 + 50 * draw_lot(9)); }
        else { t->what = EGG; t->jewel = (Uint8)(1 + draw_lot(JEWELS - 1)); t->price = (Uint16)(2000 + 500 * draw_lot(7)); }
    }
}
static const char *thing_name(const struct thing *t)
{
    static char s[20];
    if (t->what == FRUIT) return fruits[t->kind].name;
    if (t->what == SEED) return seeds[t->kind];
    if (t->what == HAT_FOR_SALE) return hats[t->kind];
    strcpy(s, t->jewel ? jewels[t->jewel] : colors[t->color]);
    return strcat(s, " egg");
}
static void options_write(void) { if (!os_card_write(".chao", &options, sizeof options)) os_log("the Chao options are not kept"); }
static void beside(NJS_POINT3 *at) /* one after another, so that they don't lie on a heap */
{
    static int turn;
    const Float ahead = (turn++ % 4) * 7.0F, s = njSin(player_work[0]->ang.y), c = njCos(player_work[0]->ang.y);
    *at = player_work[0]->pos;
    at->x += c * 9.0F - s * ahead; at->z -= s * 9.0F + c * ahead; /* to the right, and on ahead */ at->y += 4.0F;
}
static struct task *make_egg(int color, int jewel)
{
    struct chao_gene gene;
    struct chao_save *slot = garden_unused_chao();
    NJS_POINT3 at;
    if (!slot || garden_object_count(GARDEN_OBJECT_CHAO) + garden_object_count(GARDEN_OBJECT_EGG) >= (int)garden_object_capacities[GARDEN_OBJECT_CHAO]) return NULL;
    chao_new_gene(&gene);
    gene.color[0] = gene.color[1] = (Uint8)color;
    gene.texture[0] = gene.texture[1] = (Uint8)jewel;
    beside(&at);
    return chao_create_egg(&gene, &at, EGG_LAID, slot);
}
static void buy(int i)
{
    const struct thing *t = &shelf[i];
    NJS_VECTOR still = { 0.0F, 0.0F, 0.0F };
    NJS_POINT3 at;
    struct task *got = NULL;
    if (options.sold & 1 << i) return;
    short_of = i;
    if (options.rings >= t->price) {
        beside(&at);
        switch (t->what) {
        case FRUIT: got = garden_fruit_create(fruits[t->kind].kind, &at, 0, &still); break;
        case SEED: got = garden_seed_create(t->kind, &at, 0, &still); break;
        case HAT_FOR_SALE: got = garden_drop_headgear(t->kind, &at, 0, &still); break;
        case EGG: got = make_egg(t->color, t->jewel); break;
        }
    }
    os_log("chao market: %s for %d of %d rings, %s", thing_name(t), t->price, options.rings, got ? "bought" : "not bought");
    if (!got) return;
    short_of = -1;
    options.rings -= t->price;
    options.sold |= (Uint8)(1 << i);
    sound_play_ring(0);
    options_write();
}
static const char *price(int i)
{
    if (options.sold & 1 << i) return "Sold";
    if (short_of == i) return options.rings < shelf[i].price ? "Too dear" : "No room";
    return number(shelf[i].price);
}
