/* Chao karate, after the later versions': the Dreamcast's game has none, but it has the motions, each blow with its "yarare", the taking of it. The
 * rules are ours: swimming is how much a Chao takes, power how hard it hits, running how often, flying how well it dodges, stamina how long it lasts.
 * The behaviors stand still meanwhile, and the fighters are moved from here. Part of chao_options.inc */
enum { BOW = 1, FIGHT, OVER, RANKS = 5, GAP = 5, HIT_AT = 16, ROUND = 60 * 60 };
static const struct { const char *name; Uint8 level, type, color, prize; const char *chao; } ranks[RANKS] = {
    { "Beginner", 1, CHAO_CHILD, 5, 2, "Mint" }, { "Standard", 15, 8, 8, 5, "Splash" }, { "Expert", 35, 12, 3, 10, "Angel" },
    { "Master", 60, 19, 11, 20, "Titan" }, { "Super", 90, CHAO_DARK_CHAOS, 0, 40, "Chaos" } }; /* the prize in tens of rings */
static const struct { Sint16 give, take; Uint8 times; } blows[3] = { { CHAO_ANIM_PUNCH, CHAO_ANIM_PUNCH_YARARE, 10 }, { CHAO_ANIM_KICK, CHAO_ANIM_KICK_YARARE, 12 }, { CHAO_ANIM_GENKOTU, CHAO_ANIM_GENKOTU_YARARE, 16 } };
static struct fighter {
    struct task *chao;
    int skill[SHOWN];
    int health, most, breath, deep; /* breath: spent by each blow; out of it, the Chao is dizzy for a while */
    int wait, giving, taking, dizzy, blow;
    Float shown;
} fighters[2];
static int fight, fight_time, rank, won, cheers;
static NJS_POINT3 mat, eye_at;
static Angle facing;

static void fight_camera(struct camera_stack *stack, struct camera_slot *slot)
{
    struct camera_state *state = &camera_state;
    (void)stack; (void)slot;
    state->pos = eye_at;
    state->target = mat; state->target.y += 1.5F;
    state->ang.z = 0;
    state->type = CAMERA_POS_TARGET;
    state->unk_04 = 0;
    state->trigger_push = 0;
}
static void play(struct task *chao, int motion) { chao_link_motion_frames(chao, motion, 6); }
static void voice(struct task *chao, int id) { sound_play_at(id, NULL, 0, GARDEN_VOICE_VOLUME, &chao->work->pos); }
static void place(int i)
{
    struct fighter *f = &fighters[i];
    const Float side = i ? -1.0F : 1.0F; /* the player's on the left, as its bars are */
    Float at = GAP * 0.5F;
    if (f->giving) at -= f->giving > 40 - HIT_AT ? (40 - f->giving) * 0.1F : f->giving * 0.06F; /* in, and back */
    if (f->taking) at += (f->taking > 20 ? 40 - f->taking : f->taking) * 0.05F;
    f->chao->work->pos.x = mat.x + njCos(facing) * at * side;
    f->chao->work->pos.z = mat.z - njSin(facing) * at * side;
    f->chao->work->ang.y = facing + (i ? 0x4000 : 0xc000);
    CHAO_WORK(f->chao)->flags &= ~(CHAO_RUNS_BEHAVIOR | CHAO_COLLIDES);
}
static void ready(struct fighter *f, struct task *chao)
{
    int i;
    memset(f, 0, sizeof *f);
    f->chao = chao;
    for (i = 0; i < SHOWN; i++) { struct skill s; get(of(chao), i, &s); f->skill[i] = s.points / 20; } /* the points, so that the grade counts: a level of grade C is about one */
    f->health = f->most = 100 + f->skill[0] * 3;
    f->breath = f->deep = 70 + f->skill[4];
    f->wait = 30 + (int)(rand() % 40);
    f->shown = 1.0F;
}
static void fight_end(void)
{
    if (!fight) return;
    fight = 0;
    camera_remove_mode(0, camera_top(0));
    if (still_there(fighters[0].chao)) {
        CHAO_WORK(fighters[0].chao)->flags |= CHAO_RUNS_BEHAVIOR | CHAO_COLLIDES;
        chao_set_behavior(fighters[0].chao, chao_idle_behavior);
    }
    if (still_there(fighters[1].chao)) task_kill(fighters[1].chao);
    fighters[0].chao = fighters[1].chao = NULL;
}
static int fight_start(void)
{
    struct chao_gene gene;
    struct task *other;
    const Angle ahead = player_work[0]->ang.y + 0x4000;
    const Float s = njSin(ahead), c = njCos(ahead);
    int i;
    if (!edited || of(edited)->type < CHAO_CHILD || garden_object_count(GARDEN_OBJECT_CHAO) >= (int)garden_object_capacities[GARDEN_OBJECT_CHAO]) return 0;
    if (edited->work->flags & WORK_HELD_BY_PLAYER) player_let_go(0);
    /* the camera looks from over the player, ahead: (cos, -sin) */
    facing = ahead + 0x4000;
    mat = eye_at = player_work[0]->pos;
    mat.x += c * 16.0F; mat.z -= s * 16.0F;
    eye_at.x += c * 3.0F; eye_at.z -= s * 3.0F; eye_at.y += 8.0F;
    mat.y += 2.0F;
    chao_new_gene(&gene);
    other = chao_create(&gene, NULL, NULL, &mat, 0, NULL); /* without a place in the save */
    if (!other) return 0;
    for (i = 0; i < SHOWN; i++) { struct skill s = { 0, 0, 0, 2 }; put(of(other), i, &s); }
    for (i = 0; i < SHOWN; i++) set_level(of(other), i, ranks[rank].level + (int)(rand() % 5));
    of(other)->color = ranks[rank].color;
    for (i = 0; i < 7 && ranks[rank].chao[i]; i++) of(other)->name[i] = (char)(ranks[rank].chao[i] - ' ');
    chao_change_form(other, ranks[rank].type);
    CHAO_WORK(other)->flags &= ~CHAO_AGES;
    chao_set_behavior(edited, chao_idle_behavior);
    ready(&fighters[0], edited); ready(&fighters[1], other);
    for (i = 0; i < 2; i++) { fighters[i].chao->work->pos.y = mat.y + 2.0F; place(i); play(fighters[i].chao, CHAO_ANIM_OJIGI); }
    camera_push_user_mode(0, fight_camera);
    fight = BOW; fight_time = 0; won = cheers = 0;
    return 1;
}
static void fight_over(int winner)
{
    struct task *best = fighters[winner].chao, *beaten = fighters[!winner].chao;
    fight = OVER; fight_time = 0; won = !winner;
    fighters[0].giving = fighters[1].giving = fighters[0].taking = fighters[1].taking = 0;
    play(best, CHAO_ANIM_BANZAI_JUMP); voice(best, 0x602f);
    play(beaten, CHAO_ANIM_CRY_SIT_START); voice(beaten, 0x6029);
    if (won) {
        options.rings += ranks[rank].prize * 10;
        if (options.rings > CHAO_RINGS_MOST) options.rings = CHAO_RINGS_MOST;
        if (options.beaten <= rank) options.beaten = (Uint8)(rank + 1);
        options_write();
    }
    os_log("chao karate: rank %d %s, health %d and %d", rank, won ? "won" : "lost", fighters[0].health, fighters[1].health);
}
static void fighter_step(int i)
{
    struct fighter *f = &fighters[i], *o = &fighters[!i];
    if (f->taking) { if (!--f->taking) play(f->chao, CHAO_ANIM_BOXING1); return; }
    if (f->giving) {
        if (--f->giving == 40 - HIT_AT) {
            if (!o->dizzy && (int)(rand() % 100) < 6 + o->skill[1] / 3) { o->giving = 0; o->taking = 40; play(o->chao, CHAO_ANIM_ATOZUSARI); }
            else {
                o->health -= (6 + f->skill[3] / 4 + (int)(rand() % 5)) * blows[f->blow].times / 10;
                if (o->health < 0) o->health = 0;
                o->giving = o->dizzy = 0; o->taking = 40;
                play(o->chao, blows[f->blow].take); voice(o->chao, 0x606d);
            }
        }
        if (!f->giving) play(f->chao, CHAO_ANIM_BOXING1);
        return;
    }
    if (f->dizzy) { f->breath = f->deep * (150 - f->dizzy) / 150; if (!--f->dizzy) { f->breath = f->deep; play(f->chao, CHAO_ANIM_BOXING1); } return; }
    if (f->breath <= 0) { f->dizzy = 150; play(f->chao, CHAO_ANIM_PIYO_LOOP); return; }
    if (--f->wait > 0 || o->taking || (o->giving > 40 - HIT_AT)) return;
    f->blow = (int)(rand() % 10); f->blow = f->blow < 4 ? 0 : f->blow < 8 ? 1 : 2;
    f->giving = 40; f->breath -= 9;
    f->wait = 45 - f->skill[2] * 3 / 10 + (int)(rand() % 25);
    play(f->chao, blows[f->blow].give); voice(f->chao, 0x606f + (int)(rand() % 4));
}
/* the menu's step while there is a fight: press is what was just pressed */
static void fight_step(unsigned press)
{
    int i;
    if (!still_there(fighters[0].chao) || !still_there(fighters[1].chao)) { fight_end(); return; }
    fight_time++;
    if (cheers) cheers--;
    mat.y += ((fighters[0].chao->work->pos.y + fighters[1].chao->work->pos.y) * 0.5F - mat.y) * 0.1F;
    if (fight == BOW && fight_time == 130) { fight = FIGHT; fight_time = 0; for (i = 0; i < 2; i++) play(fighters[i].chao, CHAO_ANIM_BOXING1); }
    else if (fight == FIGHT) {
        if (press & DO && !cheers) { /* a cheer gives breath, or shakes off the stars */
            struct fighter *f = &fighters[0];
            cheers = 25;
            if (f->dizzy > 15) f->dizzy -= 15; else if (!f->dizzy) f->breath += 4;
            if (f->breath > f->deep) f->breath = f->deep;
        }
        i = fight_time & 1; fighter_step(i); fighter_step(!i);
        if (!fighters[0].health || press & BACK) fight_over(1);
        else if (!fighters[1].health) fight_over(0);
        else if (fight_time >= ROUND) fight_over(fighters[0].health * fighters[1].most < fighters[1].health * fighters[0].most);
    } else if (fight == OVER && fight_time > 90 && (press & (DO | BACK) || fight_time > 420)) { fight_end(); return; }
    for (i = 0; i < 2; i++) place(i);
}
static void fight_draw(void)
{
    const int before = alpha;
    int i, k;
    njColorBlendingMode(NJD_SOURCE_COLOR, NJD_COLOR_BLENDING_SRCALPHA);
    njColorBlendingMode(NJD_DESTINATION_COLOR, NJD_COLOR_BLENDING_INVSRCALPHA);
    alpha = 255; ox = oy = 0.0F;
    for (i = 0; i < 2; i++) {
        struct fighter *f = &fighters[i];
        const Float x = i ? 350.0F : 30.0F, share = (Float)f->health / f->most, wind = f->breath > 0 ? (Float)f->breath / f->deep : 0.0F;
        if (!f->chao) continue;
        f->shown += (share - f->shown) * 0.1F;
        depth = 2.0F; box(x - 4, 20, 268, 68, 0xc0103048);
        depth = 2.1F; box(x, 52, 260 * f->shown, 20, 0xffe04020);
        depth = 2.2F; box(x, 52, 260 * share, 20, 0xffffd020);
        box(x, 76, 260 * wind, 8, f->dizzy ? 0xff909090 : 0xff40e0ff);
        depth = 2.3F; for (k = 0; k < 7 && of(f->chao)->name[k]; k++) letter(x + k * 16, 24, (Uint8)of(f->chao)->name[k], 0xffffffff);
    }
    depth = 2.3F;
    if (fight == FIGHT) { depth = 2.0F; box(298, 20, 44, 28, 0xc0103048); depth = 2.3F; }
    if (fight == FIGHT) text(304, 24, number((ROUND - fight_time + 59) / 60), YELLOW);
    if (fight == BOW) text(272, 108, fight_time < 90 ? "Ready" : "Fight!", YELLOW);
    if (fight == FIGHT) { depth = 2.0F; box(184, 434, 256, 32, 0xc0103048); depth = 2.3F; text(192, 440, "A Cheer  B Stop", 0xffffffff); }
    if (fight == OVER) {
        text(won ? 256 : 248, 108, won ? "You win!" : "You lose", YELLOW);
        if (won) { text(248, 136, number(ranks[rank].prize * 10), 0xffffffff); text(312, 136, "rings", 0xffffffff); }
    }
    alpha = before;
}
