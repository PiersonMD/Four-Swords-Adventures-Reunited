// Navi Trackers as the third choice in the menu of the US and PAL releases, where the Japanese one has it.
//
// These releases still have its text, its name in every list and the step that starts it; only the loops over the choices end after two.
// So each step of the menu runs as it is, and then does the same for the third choice. The menu's pictures are the Japanese ones in English
// (see useMenuFiles in disc.cpp). The menu's record keeps its places for the third choice empty: they are at 3C, 4C, 74, 100 and 11E
#include "game-names.h"
#include "disc.h"
#include "region.h"
#include "system.h"
#include <algorithm>
#include <cstring>

#ifdef GAME_PAL // Where fsa-decomp has other names for them
#define game_fn_803DFF40 game_fn_803D6C0C
#define game_fn_803DF2B4 game_fn_803D5DE0
#define game_fn_803DEC44 game_fn_803D54B8
#define game_fn_803DE58C game_fn_803D4CF4
#define game_fn_803DD970 game_fn_803D3F44
#endif

extern "C" { // In switch.s: the game's own steps
void *oldMake(uint8_t *menu);
void *oldDelete(uint8_t *menu, int16_t free);
void oldReset(uint8_t *menu), oldIntro(uint8_t *menu), oldChoose(uint8_t *menu), oldChosen(uint8_t *menu), oldConfirm(uint8_t *menu),
    oldBack(uint8_t *menu), oldDraw(uint8_t *menu), oldFade(uint8_t *menu);
}

namespace {
enum { NAVI = 2, OPTIONS = 3, CHOICES = 3 };
enum Step { CHOOSING = 1, CHOSEN = 2, CONFIRMING = 3, GOING_BACK = 4 };
const float ASIDE = 600, MIDDLE = 27; // Where a choice waits outside of the picture, and how high the chosen one goes
const uint32_t FADE_FRAMES = AT(0x8050DC3A, 0x80529252, 0), SLIDE_X = AT(0x80402B10, 0x803F9FC8, 0), SLIDE_Y = AT(0x80402940, 0x803F9D9C, 0),
               MOVE = AT(0x80402E08, 0x803FA31C, 0), FOLLOW = AT(0x80402F04, 0x803FA418, 0), NEW = AT(0x80084370, 0x80084EFC, 0),
               BOUNDS = AT(0x80095FB4, 0x80096B40, 0), TEXT = AT(0x8009F0D0, 0x8009FC5C, 0), FOLLOWER = AT(0x804AF86C, 0x804CB4BC, 0);

template <typename T> T &field(uint8_t *record, int place) { return *(T *)(record + place); }

// A part of the picture, as the game's library has it: with its functions in a list, and its transparency at B2
struct Pane {
    void **functions;
    template <typename... Values> void *call(int place, Values... values) {
        return ((void *(*)(Pane *, Values...))functions[place / 4])(this, values...);
    }
    Pane *find(const char *name) { // In a screen
        uint64_t tag = 0;
        for (; *name; name++) tag = tag << 8 | uint8_t(*name);
        return (Pane *)call(60, tag);
    }
    void alpha(float a) { call(36, uint32_t(std::clamp(a, 0.f, 255.f))); }
    uint8_t alpha() { return field<uint8_t>((uint8_t *)this, 0xB2); }
    void visible(bool on) { field<uint8_t>((uint8_t *)this, 0xB0) = on; }
    void colors(uint32_t black, uint32_t white) { call(304, &black, &white); }
    float y() { return game<float *>(BOUNDS, this)[1]; }
};

struct Follower { // Moves a pane around its place
    uint32_t functions;
    Pane *pane;
    void move(float x, float y) { game<void>(MOVE, this, x, y); }
    void start(float x, float y) {
        pane->visible(true);
        move(x, y);
        field<uint32_t>((uint8_t *)this, 0x20) = 0; // How far both ways are
    }
    void slideX(int frames, float from, float to) { game(SLIDE_X, this, frames, from, 0, to); }
};

const char *const naviParts[] = { "Pmnvbb07", "Pmnvbb06", "Pmnvbb05", "Pmnvbb04", "Pmnvbb03", "Pmnvbb02", "Pmnvbb01", "Pmnvb05", "Pmnvb04",
    "Pmnvb03", "Pmnvb02", "Pmnvb01", "Pmnv02", "Pmnv01", "Pmte02", "Pmte01" };
const char *const battleParts[] = { "Pmbabb07", "Pmbabb06", "Pmbabb05", "Pmbabb04", "Pmbabb03", "Pmbabb02", "Pmbabb01", "Pmbab05", "Pmbab04",
    "Pmbab03", "Pmbab02", "Pmbab01", "Pmbam02", "Pmbam01", "Pmbalk02", "Pmbal02", "Pmbalk01", "Pmbal01", "Pmba02", "Pmba01" };

struct Menu {
    uint8_t *record;
    Pane *screen() { return field<Pane *>(record, 4); }
    Pane *movieScreen() { return field<Pane *>(record, 8); }
    Follower *choice(int i) { return field<Follower *>(record, 0x34 + i * 4); }
    Follower *cursor(int i) { return field<Follower *>(record, 0x44 + i * 4); }
    float &height(int i) { return field<float>(record, 0x6C + i * 4); }
    int &step() { return field<int>(record, 0x84); }
    int16_t frame() { return field<int16_t>(record, 0x9C); }
    uint8_t &chosen() { return record[0x9E]; }
    uint8_t &before() { return record[0x9F]; }
    template <typename F> void both(int i, F f) { f(choice(i)), f(cursor(i)); }
    void fade(int i, float part) {
        const bool navi = i == NAVI;
        for (int k = 0; k < (navi ? 16 : 20); k++) screen()->find((navi ? naviParts : battleParts)[k])->alpha(part * record[(navi ? 0x100 : 0xEC) + k]);
    }
    int leftOut() { return chosen() == NAVI ? 1 : NAVI; } // Of the two that aren't chosen, the one the game's own loop doesn't reach
};

float grown(int frame, int frames) { // From 0 to 1, slowly at first
    const float f = float(std::min(frame, frames)) / frames;
    return f * f;
}

Follower *follow(Pane *pane) {
    uint32_t *f = game<uint32_t *>(NEW, 0x2C);
    if (!f) return nullptr;
    *f = (uint32_t)gameAddress(FOLLOWER);
    game(FOLLOW, f, pane);
    return (Follower *)f;
}
void fitText(char *text) {
    // The box has room for six lines of about 20 letters. The first sentence has longer ones, which the box would break anywhere, even within
    // a word. So its lines get new ends
    if (!*text) strcpy(text, "Pirate training with Tetra\nissuing the orders!\n\nWho can collect the\nmost medals?"); // The Italian one is missing on the disc. There's room for 256
    char *const end = strstr(text, "\n\n");
    if (!end) return;
    char *line = text, *space = nullptr;
    for (char *c = text; c <= end; c++) {
        if (*c != ' ' && *c != '\n') continue;
        if (space && c - line > 20) *space = '\n', line = space + 1;
        if (c < end) *c = ' ', space = c;
    }
}

bool there(uint8_t *record) { return naviThere && Menu{ record }.choice(NAVI); }
}

extern "C" {
void *game_fn_803DFF40(uint8_t *record) {
    field<uint32_t>(record, 0x3C) = field<uint32_t>(record, 0x4C) = 0;
    void *const made = oldMake(record);
    if (!naviThere) return made;
    Menu m{ record };
    Pane *const screen = m.screen();
    field<Follower *>(record, 0x3C) = follow(screen->find("Ndata04"));
    field<Follower *>(record, 0x4C) = follow(screen->find("Pscurn05"));
    m.height(NAVI) = screen->find("Pmnvbb01")->y() + screen->find("Ndata04")->y() + screen->find("Pmnvbb07")->y();
    for (int i = 0; i < 16; i++) record[0x100 + i] = screen->find(naviParts[i])->alpha();
    record[0x11E] = m.movieScreen()->find("Pim21")->alpha();
    record[0x11F] = m.movieScreen()->find("Pim22")->alpha();
#ifdef GAME_PAL // Its own layout doesn't have these signs
    for (const char *sign : { "Tagb01", "Tagb02", "Tagb03", "Tagb04" }) screen->find(sign)->visible(false);
#endif
    return made;
}

void *game_fn_803DFC6C(uint8_t *record, int16_t free) {
    if (there(record))
        Menu{ record }.both(NAVI, [](Follower *f) { ((void (*)(Follower *, int))((void **)f->functions)[2])(f, 1); });
    return oldDelete(record, free);
}

void game_fn_803DF9E8(uint8_t *record) { // Everything back to where it comes in from
    oldReset(record);
    if (!there(record)) return;
    Menu m{ record };
    m.both(NAVI, [](Follower *f) { f->start(ASIDE, 0); });
    for (const char *name : { "Pim21", "Pim22" }) m.movieScreen()->find(name)->alpha(0);
}

void game_fn_803DF2B4(uint8_t *record) { // The choices come in, one after the other
    oldIntro(record);
    Menu m{ record };
    const int since = m.frame() - 6;
    if (!there(record) || since <= 0) return;
    m.both(NAVI, [](Follower *f) { f->slideX(20, ASIDE, 0); });
    m.fade(NAVI, grown(since, 20));
}

void game_fn_803DEC44(uint8_t *record) { // Someone picks one
    Menu m{ record };
    const int was = m.chosen();
    oldChoose(record);
    if (!there(record)) return;
    if (m.step() == CHOSEN) m.both(NAVI, [](Follower *f) { f->move(0, 0), field<uint32_t>((uint8_t *)f, 0x20) = 0; });
    if (m.step() == CHOSEN && m.chosen() == NAVI) fitText(game<char *>(TEXT, m.screen()->find("Texp01")));
    const bool down = was == 1 && m.chosen() == OPTIONS, up = was == OPTIONS && m.chosen() == 1;
    if (!down && !up) return; // The game's list goes past it
    m.chosen() = NAVI;
    field<int>(record, 0x8C) = 61; // Where the light of its frame starts
}

void game_fn_803DE58C(uint8_t *record) { // The others leave
    oldChosen(record);
    if (!there(record)) return;
    Menu m{ record };
    const int other = m.leftOut();
    m.both(other, [](Follower *f) { f->slideX(8, 0, ASIDE); });
    m.fade(other, 1 - grown(m.frame(), 8));
    if (m.step() == CONFIRMING) m.both(other, [](Follower *f) { f->pane->visible(false); });
}

void game_fn_803DE05C(uint8_t *record) { // Start, or back
    oldConfirm(record);
    if (!there(record)) return;
    Menu m{ record };
    if (m.step() != GOING_BACK) return;
    const bool chosen = m.chosen() == NAVI;
    m.both(NAVI, [&](Follower *f) { chosen ? f->start(0, MIDDLE - m.height(NAVI)) : f->start(ASIDE, 0); });
}

void game_fn_803DD970(uint8_t *record) { // The others come back
    Menu m{ record };
    const int other = m.leftOut(), since = m.frame() + 1 - 8;
    oldBack(record);
    if (!there(record) || since <= 0) return;
    m.both(other, [](Follower *f) { f->slideX(20, ASIDE, 0); });
    m.fade(other, grown(since, 20));
}

void game_fn_803DD3E0(uint8_t *record) { // The chosen one hops, and its frame shines
    oldDraw(record);
    if (!there(record)) return;
    Menu m{ record };
    const bool chosen = m.chosen() == NAVI;
    const int hop = field<int>(record, 0x88), high = hop < 5 ? hop : 10 - hop, time = field<int>(record, 0x8C);
    m.both(NAVI, [&](Follower *f) { f->move(0, chosen ? 5.f * high * high / 25 : 0); });
    const int half = m.step() == CHOOSING ? 60 : 30, late = std::max(0, time - half);
    const float light = time < half ? float(time * time) / (half * half) : 1 - float(late * late) / (half * half);
    static const char *const frames[] = { "Pscurn01", "Pscurn02", "Pscurn03", "Pscurn04", "Pscurn05" };
    for (const char *name : frames) {
        Pane *p = m.screen()->find(name);
        p->colors(chosen ? 0xFFFF7800 : 0, chosen ? 0xFFFF78FF : 0xFF);
        p->alpha(chosen ? 100 * light : 100);
    }
    m.screen()->find("Pmnv01")->colors(0, chosen ? 0xFFD200FF : 0x82AA00FF);
}

void game_fn_803DCCA4(uint8_t *record) { // The pictures beside the menu's movie change
    Menu m{ record };
    const int time = field<int>(record, 0x90) + 1;
    oldFade(record);
    if (!there(record) || time == 1) return;
    const float in = float(time) / *(int16_t *)gameAddress(FADE_FRAMES);
    float part = 0;
    if (m.chosen() == NAVI && m.step() != 2) part = in;
    if (m.before() == NAVI && (m.step() != 1 || m.chosen() != m.before())) part = 1 - in;
    m.movieScreen()->find("Pim21")->alpha(part * record[0x11E]);
    m.movieScreen()->find("Pim22")->alpha(part * record[0x11F]);
}
}
