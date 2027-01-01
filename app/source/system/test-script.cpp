#include "test-script.h"
#include <algorithm>
#include <cstring>
#include "adapter.h"
#include "folder.h"
#include "both.h"
#include "game-names.h"
#include "gba.h"
#include "draw.h"
#include "tv.h"
#include "players.h"
#include "report.h"
#include "sound.h"
#include "system.h"

Test test;

template <typename T, int MOST> struct List { // A fixed one, as tests shouldn't move the game's memory around
    T items[MOST];
    int count = 0;
    void add(const T &item) {
        if (count < MOST) items[count++] = item;
    }
    T *begin() { return items; }
    T *end() { return items + count; }
};

struct Action {
    enum { CALL, POKE, STAGE, PLACE } what;
    uint32_t frame, address, first, second;
}; // Something done to the game
struct Watch {
    uint32_t from, address, offset;
    bool follow;
    uint32_t mask, last;
    int rate;
}; // A word to log when it starts changing differently
struct Press {
    uint32_t frame, length, buttons;
    int x, y;
    uint32_t port;
};
struct AdapterReport {
    uint32_t port, frame, status, buttons;
    int x, y;
};

static List<Action, 60> actions;
static List<Watch, 24> watches;
static List<Press, 1000> presses;
static List<AdapterReport, 200> adapterReportsToMake;
static List<uint32_t, 60> pictures;
static List<uint32_t, 20> recordings; // Of what the GBAs draw
static int picturesSaved = 0;
static int roomX = -1, roomY = -1;
static uint32_t menuAt = ~0u, rumbleFrom = ~0u, rumbleFor = 0;
static char menuKeys[60] = "";
static uint32_t captureAt = ~0u, quitAt = ~0u, plugAt = ~0u, plugWhat = 0;

// --- Reading it ---

static void readLine(const char *line) {
    unsigned frame = 0, a = 0, b = 0, c = 0;
    int x = 0, y = 0;
    auto is = [&](const char *word) { return !strncmp(line, word, strlen(word)); };
    // Actions on the game
    if (sscanf(line, "call %u %x %x %x", &frame, &a, &b, &c) >= 3) actions.add({ Action::CALL, frame, a, b, c });
    else if (sscanf(line, "poke %u %x %x", &frame, &a, &b) == 3) actions.add({ Action::POKE, frame, a, b, 0 });
    else if (sscanf(line, "room %d %d", &x, &y) == 2) roomX = x, roomY = y;
    else if (sscanf(line, "stage %u %u %u", &frame, &a, &b) == 3) actions.add({ Action::STAGE, frame, 0, a, b });
    else if (sscanf(line, "place %u %u %d %d", &frame, &a, &x, &y) == 4) actions.add({ Action::PLACE, frame, a, uint32_t(x), uint32_t(y) });
    else if (sscanf(line, "watch %u *%x %x %x", &frame, &a, &b, &c) >= 3) watches.add({ frame, a, b, true, c ? c : ~0u, 0, 0 });
    else if (sscanf(line, "watch %u %x", &frame, &a) == 2) watches.add({ frame, a, 0, false, ~0u, 0, 0 });
    // Controllers
    else if (sscanf(line, "press %u %u %x %d %d", &frame, &a, &b, &x, &y) >= 3) presses.add({ frame, a, b, x, y, 0 });
    else if (sscanf(line, "key %u %u %u %x", &c, &frame, &a, &b) == 4) presses.add({ frame, a, b, 0, 0, c });
    else if (sscanf(line, "gamecube %u %u %x %x %d %d", &a, &frame, &b, &c, &x, &y) == 6) {
        if (a - 1 < 4) adapterReportsToMake.add({ a - 1, frame, b, c, x, y });
    }
    else if (sscanf(line, "look %u", &frame) == 1) test.lookAt = frame;
    else if (sscanf(line, "handheld %u", &frame) == 1) test.handheldAt = frame;
    else if (!strncmp(line, "handheld-two", 12)) test.handhelds = 2;
    else if (!strncmp(line, "handheld-draws", 14)) test.handheldDraws = true;
    else if (is("sharp")) test.sharp = true;
    else if (sscanf(line, "menu %u %59s", &frame, menuKeys) == 2) menuAt = frame;
    else if (sscanf(line, "rumble %u %u", &frame, &a) == 2) rumbleFrom = frame, rumbleFor = a;
    else if (sscanf(line, "secondpad %u", &frame) == 1) test.secondPadAt = frame;
    else if (sscanf(line, "seats %u", &frame) == 1) test.seatsAt = frame;
    // GBAs
    else if (sscanf(line, "gbas %x", &a) == 1) gbaPorts = a, gbasPlugged = a, test.choosesGbas = true;
    else if (sscanf(line, "plug %u %x", &frame, &a) == 2) plugAt = frame, plugWhat = a;
    else if (sscanf(line, "rest %u %u", &a, &b) == 2) gbaRest = a, gbaRestInUse = b;
    else if (sscanf(line, "gbarecord %u", &frame) == 1) recordings.add(frame);
    else if (is("gbalog")) gbaLogs = APP_FOLDER;
    else if (is("together")) gbasTogether = true;
    else if (is("pad 2")) padOnTv = 2;
    else if (is("pad")) padOnTv = 1;
    else if (is("wholegame")) test.wholeGame = true;
    else if (sscanf(line, "laundry %u", &a) == 1) test.laundry = a;
    // Pictures, movies and sound
    else if (sscanf(line, "shot %u", &frame) == 1) pictures.add(frame);
    else if (sscanf(line, "replay %u", &a) == 1) test.replays = a;
    else if (sscanf(line, "capture %u", &frame) == 1) captureAt = frame;
    else if (sscanf(line, "sound %u %u", &frame, &a) == 2) recordFrom = frame, recordSeconds = a;
    else if (sscanf(line, "chiptakes %u", &a) == 1) test.chipTakes = a;
    else if (is("fullmist")) test.fullMist = true;
    else if (is("allsoft")) test.allSoft = true;
    else if (is("apart")) test.apart = true;
    else if (is("nomovies")) test.noMovies = true;
    else if (sscanf(line, "language %u", &a) == 1) test.language = a;
    else if (is("oldmovies")) test.oldMovies = true;
    else if (is("wholemaps")) test.wholeMaps = true;
    // Speed, and the app itself
    else if (sscanf(line, "fast %u", &frame) == 1) test.hurryUntil = frame;
    else if (sscanf(line, "slow %u %u", &frame, &a) == 2) test.slowFrom = frame, test.slowBy = a;
    else if (is("skip")) test.drawAll = false;
    else if (sscanf(line, "profile %u", &frame) == 1) test.profileFrom = frame;
    else if (sscanf(line, "trace %u", &frame) == 1) test.traceFrame = frame;
    else if (sscanf(line, "away %u", &frame) == 1) test.screensAwayAt = frame;
    else if (sscanf(line, "quit %u", &frame) == 1) quitAt = frame;
}

static void checkSubtraction() {
    // The instruction the game's divisions depend on: 0 - 1 has to come out as negative
    uint32_t low, high, flags;
    asm volatile("subfc %0,%4,%3\n subfe. %1,%6,%5\n mfcr %2"
        : "=&r"(low), "=&r"(high), "=&r"(flags)
        : "r"(0), "r"(1), "r"(0), "r"(0)
        : "cr0", "xer");
    note("subfe. gives %08X, flags %X: %s", (unsigned)high, (unsigned)(flags >> 28), flags >> 31 ? "right" : "WRONG");
}

void readTestScript() {
    char path[80] = OWN_FILE("test.txt");
    if (handover.visit > 1) snprintf(path, sizeof(path), OWN_FILE("test-%d.txt"), handover.visit);
    FILE *f = fopen(path, "r");
    if (!f) return;
    test.on = true;
    char line[100];
    while (fgets(line, sizeof(line), f)) readLine(line);
    fclose(f);
    if (pictures.count) test.wholeMaps = true; // They need everything in their commands
#ifdef CHECK_PICTURES
    checkSubtraction();
#else
    (void)checkSubtraction;
#endif
    note("Test: %d presses, %d pictures", presses.count, pictures.count);
}

// --- Carrying it out ---

static void *testAddress(uint32_t a) {
    // Also what the game allocated, which is after its own variables
    return a >= at::allocated ? game_ram + (a - 0x80000000) : gameAddress(a);
}

static void movePlayer(uint32_t player, float x, float y) {
    float *at = (float *)game(at::playerPosition, player);
    note("Player %u was at %.0f %.0f %.0f", (unsigned)player + 1, at[0], at[1], at[2]);
    // Its object, which begins 8 bytes before, has the same position in many places
    const float oldX = at[0], oldY = at[1];
    for (float *p = at - 2; p < at + 0x18C0 / 4; p++)
        if (p[0] == oldX && p[1] == oldY) p[0] = x, p[1] = y;
}

static void act(const Action &a) {
    switch (a.what) {
        case Action::CALL: {
            uint32_t first = a.first >> 31 ? (uint32_t)testAddress(a.first) : a.first;
            note("Call %08X(%X) = %08X", (unsigned)a.address, (unsigned)a.first, (unsigned)game(a.address, first, a.second));
            break;
        }
        case Action::POKE:
            *(uint32_t *)testAddress(a.address) = a.first;
            note("Poke %08X", (unsigned)a.address);
            break;
        case Action::STAGE:
            note("Stage %u-%u", (unsigned)a.first, (unsigned)a.second);
            game(at::startStage, gameWord(at::stageOwner), a.first, a.second);
            break;
        case Action::PLACE: movePlayer(a.address, int32_t(a.first), int32_t(a.second)); break;
    }
}

static bool chooseRoom() {
    // Returns if there was something to change. A level's list of rooms is a text in its archive that begins like "map011,2,6,", with the column and row of the first room
    if (roomX < 0) return false;
    bool changed = false;
    for (char *p = (char *)game_ram, *end = p + GAME_MEMORY; p < end; p += 32)
        if (!memcmp(p, "map", 3) && p[6] == ',' && p[8] == ',' && p[10] == ',') {
            changed |= p[7] != '0' + roomX || p[9] != '0' + roomY;
            p[7] = '0' + roomX, p[9] = '0' + roomY;
        }
    return changed;
}

static void logWatched(Watch &w) {
    uint32_t at = (uint32_t)testAddress(w.address);
    if (w.follow) at = *(uint32_t *)at;
    if (at < 0x10000000) return; // Not there yet
    uint32_t value = *(uint32_t *)(at + w.offset) & w.mask;
    int rate = value - w.last;
    if (rate != w.rate)
        note("Frame %u: %08X+%X = %08X, was %08X", (unsigned)graphicsFrames, (unsigned)w.address, (unsigned)w.offset, (unsigned)value,
            (unsigned)w.last);
    w.last = value;
    w.rate = rate;
}

static void logThreads() {
    // The game's threads as they come and go
    static const int MOST = 32;
    static uint32_t known[MOST];
    static int count = 0;
    uint32_t now[MOST];
    int n = 0;
    const uint32_t first = (uint32_t)game_extab, size = (uint32_t)game_ram + GAME_MEMORY - first;
    for (uint32_t t = ram(0xDC); t && n < MOST && t - first < size; t = *(uint32_t *)(t + 0x2FC)) {
        now[n++] = t;
        if (std::find(known, known + count, t) != known + count) continue;
        uint32_t *c = (uint32_t *)t;
        note("Frame %u: thread %08X, priority %d, at %08X, called from %08X", (unsigned)graphicsFrames, (unsigned)oldAddress(t),
            (int)c[0x2D0 / 4], (unsigned)oldAddress(c[0x198 / 4]), (unsigned)(c[1] ? oldAddress(c[0x84 / 4]) : 0));
    }
    for (int i = 0; i < count; i++)
        if (std::find(now, now + n, known[i]) == now + n)
            note("Frame %u: thread %08X gone", (unsigned)graphicsFrames, (unsigned)oldAddress(known[i]));
    memcpy(known, now, sizeof(now));
    count = n;
}

void runTests() {
#ifdef GAME_NAVI
    if (graphicsFrames == 1500) startProfile(); // Of the seconds from then on in which pictures are left out
#endif
#ifdef CHECK_PICTURES
    for (Action &a : actions)
        if (a.frame && graphicsFrames >= a.frame) {
            a.frame = 0;
            act(a);
        }
    chooseRoom();
    static uint32_t watched = 0;
    if (watched != graphicsFrames)
        for (Watch &w : watches)
            if (graphicsFrames >= w.from) logWatched(w);
    watched = graphicsFrames;
    logThreads();
#else
    (void)act;
    (void)logWatched;
    (void)chooseRoom;
    (void)logThreads;
#endif
}

void testControllers() {
    for (const AdapterReport &r : adapterReportsToMake)
        if (r.frame == graphicsFrames) {
            const uint8_t nine[9] = { uint8_t(r.status), uint8_t(r.buttons >> 8), uint8_t(r.buttons), uint8_t(r.x), uint8_t(r.y), 128, 128,
                30, 30 };
            adapterTest(r.port, nine);
        }
}

void testGbas() {
    if (graphicsFrames >= plugAt) gbasPlugged = plugWhat;
    for (uint32_t &at : recordings)
        if (graphicsFrames >= at) at = ~0u, gbaRecord(APP_FOLDER);
    if (graphicsFrames >= captureAt) captureAt = ~0u, capture();
    if (graphicsFrames >= quitAt) quitAt = ~0u, test.closes = true; // As from the HOME menu
}

TestPress testPress(uint32_t port) {
    TestPress all = {};
    for (const Press &p : presses)
        if (p.port == port && graphicsFrames - p.frame < p.length) all.buttons |= p.buttons, all.x += p.x, all.y += p.y;
    return all;
}

bool testRumble() { return graphicsFrames - rumbleFrom < rumbleFor; }
uint32_t testMenuKeys(bool open) {
    if (graphicsFrames < menuAt) return 0;
    if (!open) return menuKeys[0] == 'O' ? menuKeys[0] = ' ', KEY_MENU : 0; // Letters after it are for the open menu
    static int next = 1, wait = 0;
    if (!menuKeys[next] || ++wait % 40) return 0; // Two thirds of a second for each
    switch (menuKeys[next++]) {
        case 'A': return KEY_A;
        case 'B': return KEY_B;
        case 'U': return KEY_UP;
        case 'D': return KEY_DOWN;
        case 'L': return KEY_LEFT;
        case 'H': test.screensAwayAt = 0; return 0; // The HOME menu
        case 'Q': test.closes = true; return 0; // Closed from there
    }
    return 0; // Any other letter only waits
}

static bool capturing = false;
void capture() {
    // Maps have to be sent whole for a while first
    if (pictures.count == 32 || picturesSaved < pictures.count) return;
    test.wholeMaps = capturing = true;
    pictures.add(graphicsFrames + 30);
    startProfile();
    note("Capturing picture %d", pictures.count);
}

int pictureToSave(uint32_t within) {
    const int before = 20 * std::max(0, handover.visit - 1); // Those of the last time this game ran keep their numbers
    return picturesSaved < pictures.count && graphicsFrames + within >= pictures.items[picturesSaved] ? before + picturesSaved + 1 : 0;
}
bool pictureSavedAt(uint32_t frame) {
    for (uint32_t p : pictures)
        if (p == frame) return true;
    return false;
}
void pictureSaved() {
    if (++picturesSaved < pictures.count) return;
    note("All pictures saved");
    if (capturing) test.wholeMaps = capturing = false;
}
