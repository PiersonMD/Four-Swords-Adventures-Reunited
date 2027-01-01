// Runs the emulator in gba/ for each player. A GBA's own time goes in turns of 1024 cycles (61 microseconds), and commands from
// the game are carried out between turns. A GBA that has done its frame still answers, using a little of the next one
#include "gba.h"
#include "log.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <new>
#include <coreinit/event.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include "core.h"
#include "gba-sound.h"
#include "handhelds.h"
#include "screen.h"

static const int TURN = 1024, FRAME = 280896; // Cycles
static const uint32_t BLACK_FOR_REPORT = 180; // Pictures
enum { READ = 0x14, WRITE = 0x15 }; // Commands

uint32_t gbaPorts = 15;
volatile uint32_t gbasPlugged = 0;
int gbaFirst = -1, gbaRest = 7, gbaRestInUse = 1;
bool gbasTogether = false;
const char *gbaLogs = nullptr;

static OSEvent finished; // A command was carried out
static std::atomic<uint32_t> done{ 0 }; // By which GBAs, a bit each
static std::atomic<uint32_t> ticks{ 0 }; // The TV's frames
static std::atomic<bool> stopping{ false };

class Player {
public:
    int port = 0;
    Core *core = nullptr;
    OSThread *thread = nullptr;
    OSEvent wake;
    GbaScreen screen;
    GbaStats stats = {};
    std::atomic<uint32_t> keys{ 0 };
    std::atomic<uint32_t> caughtUp{ 0 }; // The tick it has nothing left to do for

    // The command being carried out. Its number goes up with each
    std::atomic<uint32_t> asked{ 0 }, answered{ 0 };
    uint8_t data[5];
    int size = 0, turnsBefore = 0; // Of the answer; how long sending it takes

    // For tests: what the next frame is drawn from
    std::atomic<Gba2DRecord *> toRecord{ nullptr }, recorded{ nullptr };
    std::atomic<bool> reported{ false }; // That it's black
    char report[1500];
    FILE *log = nullptr; // Everything that reaches it

    void loop();

private:
    std::atomic<uint32_t> load{ 0 }; // Microseconds a frame, lately
    uint32_t busyBefore = 0, held = 0;
    int intoFrame = 0; // Cycles
    bool tired = false;

    void runTurn(int64_t &ahead);
    void endFrame();
    void answer(int64_t &ahead);
    void useKeys();
    void swapRecording();
    void showFrame();
    int framesToSkip();
    bool coreIsTired();
    void describeBlack();
};
static Player players[4];

static void eachPlayer(void (*what)(Player &)) {
    for (Player &p : players)
        if (p.thread) what(p);
}

// --- What each GBA's thread does ---

void Player::loop() {
    int64_t ahead = 0; // Cycles beyond what the TV's frames allow
    uint32_t seen = ticks;
    while (!stopping) {
        OSYieldThread(); // To the other GBA of this core, which may have been asked something
        const uint32_t now = ticks;
        ahead = std::max<int64_t>(ahead - int64_t(now - seen) * FRAME, -FRAME); // Don't make up for more than a frame
        seen = now;
        const OSTime from = OSGetTime();
        if (asked != answered) answer(ahead);
        else if (ahead < 0 && (gbasPlugged >> port & 1)) runTurn(ahead);
        else {
            caughtUp = seen;
            OSWaitEventWithTimeout(&wake, 20000000); // At most 20 ms
            continue;
        }
        stats.busyMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
    }
}

void Player::answer(int64_t &ahead) {
    const uint32_t number = asked;
    for (int i = 0; i < turnsBefore; i++) runTurn(ahead);
    const bool write = data[0] == WRITE;
    if (log) fprintf(log, "command %u %02X %02X%02X%02X%02X", (unsigned)stats.turns, data[0], data[1], data[2], data[3], data[4]);
    size = core->gbaSerial.joyCommand(data[0], write ? data + 1 : data);
    if (write && size) data[0] = data[1];
    if (log) {
        fputs(" gives ", log);
        for (int i = 0; i < size; i++) fprintf(log, "%02X", data[i]);
        fputc('\n', log);
    }
    stats.commands++;
    if (!size) stats.unanswered++;
    answered = number;
    done |= 1 << port;
    OSSignalEvent(&finished);
}

void Player::runTurn(int64_t &ahead) {
    core->runTurn();
    for (int i = 0; i < TURN / 512; i++) gbaPlays(port, core->spu.sounding() ? core->spu.nextSample() : 0);
    ahead += TURN;
    stats.turns++;
    intoFrame += TURN;
    if (intoFrame < FRAME) return;
    intoFrame -= FRAME;
    stats.frames++;
    endFrame();
}

void Player::endFrame() {
    swapRecording();
    // How long its frames take, for sharing the core with its other GBA
    const uint32_t busy = stats.busyMicroseconds;
    load = (load * 15 + (busy - busyBefore)) / 16;
    busyBefore = busy;
    useKeys();
    showFrame();
}

void Player::useKeys() {
    // Buttons change between frames only
    const uint32_t now = keys, changed = now ^ held;
    for (int k = 0; k < 10; k++)
        if (changed >> k & 1) {
            if (now >> k & 1) core->input.pressKey(k);
            else core->input.releaseKey(k);
        }
    if (log && changed) fprintf(log, "keys %u %X\n", (unsigned)stats.turns, (unsigned)now);
    held = now;
}

void Player::showFrame() {
    const OSTime from = OSGetTime();
    uint32_t *frame = core->gpu.takePicture();
    if (!frame) return; // It may have been left out
    stats.drawn++;
    if (log) {
        uint32_t sum = 0;
        for (int i = 0; i < GbaScreen::ROW * GbaScreen::HEIGHT; i++)
            if (i % GbaScreen::ROW < GbaScreen::WIDTH) sum = sum * 16777619 + (frame[i] & 0x7FFF);
        fprintf(log, "picture %u %08X\n", (unsigned)stats.turns, (unsigned)sum);
    }
    screen.convert(frame);
    showToHandhelds(port, frame);
    const bool look = screen.needsLook();
    if (look) screen.look(frame);
    core->gpu.freePicture(frame);
    core->gpu.frameskip = framesToSkip();
    if (look) {
        // A screen that stays black may be a fault, so keep what it was set to
        if (screen.blackFor == BLACK_FOR_REPORT && !reported) describeBlack();
        stats.known = core->memory.read<uint32_t>(0x2026D10) == 0x78C0480A;
    }
    stats.pictureMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
}

int Player::framesToSkip() {
    switch (screen.pace()) {
        case GbaScreen::EVERY_FRAME: return 0;
        case GbaScreen::WAITING: return gbaRest;
        case GbaScreen::IN_USE: break;
    }
    return coreIsTired() && port != gbaFirst ? gbaRestInUse : 0;
}

bool Player::coreIsTired() {
    // Both GBAs of this core are in use and leave it hardly any time
    const int other = port ^ 2;
    if (!gbaInUse(other)) return tired = false;
    const uint32_t both = load + players[other].load; // A frame lasts 16,683
    if (both > 15000) tired = true;
    else if (both < 11500) tired = false;
    return tired;
}

void Player::swapRecording() {
    Gba2DRecord *&record = core->gpu2D.record;
    if (record && record->lines == GbaScreen::HEIGHT) {
        recorded = record;
        record = nullptr;
    }
    else if (Gba2DRecord *next = toRecord.exchange(nullptr)) {
        next->lines = 0;
        record = next;
    }
}

void Player::describeBlack() {
    int n = 0;
    auto add = [&](const char *format, auto... values) { n += snprintf(report + n, sizeof(report) - n, format, values...); };
    auto usedWords = [&](uint32_t from, uint32_t bytes) {
        unsigned used = 0;
        for (uint32_t i = 0; i < bytes; i += 4) used += core->memory.read<uint32_t>(from + i) != 0;
        return used;
    };
    add("GBA %d black for %u frames, at its frame %u, %d dots lit\n  screen", port + 1, (unsigned)BLACK_FOR_REPORT, (unsigned)stats.frames,
        screen.litDots);
    for (uint32_t a : { 0x00, 0x04, 0x08, 0x0A, 0x0C, 0x0E, 0x10, 0x12, 0x14, 0x16, 0x40, 0x44, 0x48, 0x4A, 0x50, 0x52, 0x54 })
        add(" %02X=%04X", (unsigned)a, (unsigned)core->memory.read<uint16_t>(0x4000000 + a));
    add("\n  words in use: colors %u of 128, sprite colors %u, tiles", usedWords(0x5000000, 0x200), usedWords(0x5000200, 0x200));
    for (int k = 0; k < 6; k++) add(" %u", usedWords(0x6000000 + k * 0x4000, 0x4000));
    add(" of 4096\n  its memory at 3002F00:");
    for (int k = 0; k < 24; k++) add(" %08X", (unsigned)core->memory.read<uint32_t>(0x3002F00 + k * 4));
    add("\n  link: %u commands, %u unanswered\n", (unsigned)stats.commands, (unsigned)stats.unanswered);
    reported = true;
}

// --- Starting and stopping ---

static void startThread(Player &p) {
    static const int STACK = 0x40000;
    p.thread = (OSThread *)memalign(16, sizeof(OSThread));
    memset(p.thread, 0, sizeof(OSThread));
    // The game has core 1. Players 1 and 3 share core 0, and players 2 and 4 core 2
    OSCreateThread(
        p.thread,
        [](int, void *player) {
            ((Player *)player)->loop();
            return 0;
        },
        0, (char *)&p, (uint8_t *)memalign(16, STACK) + STACK, STACK, 17,
        p.port & 1 ? OS_THREAD_ATTRIB_AFFINITY_CPU2 : OS_THREAD_ATTRIB_AFFINITY_CPU0);
    OSResumeThread(p.thread);
}

const char *startGbas(const char *bios) {
    OSInitEvent(&finished, FALSE, OS_EVENT_MODE_AUTO);
    for (int i = 0; i < 4; i++)
        if (gbaPorts >> i & 1) {
            Player &p = players[i];
            p.port = i;
            try {
                p.core = new Core(bios, TURN);
            }
            catch (BiosMissing) {
                gbaPorts = 0;
                return "The GBA BIOS is missing: gba_bios.bin";
            }
            catch (std::bad_alloc &) {
                gbaPorts = 0;
                return "Not enough memory for the GBAs";
            }
            p.core->interpreter.skipFsaWait();
            OSInitEvent(&p.wake, FALSE, OS_EVENT_MODE_AUTO);
            if (gbaLogs) {
                char name[200];
                snprintf(name, sizeof(name), "%sgba-log-%d.txt", gbaLogs, i + 1);
                if ((p.log = fopen(name, "w"))) setvbuf(p.log, nullptr, _IOFBF, 1 << 18);
            }
        }
    for (int i = 0; i < 4; i++)
        if (gbaPorts >> i & 1) startThread(players[i]);
    return nullptr;
}

void stopGbas() {
    stopping = true;
    eachPlayer([](Player &p) {
        OSSignalEvent(&p.wake);
        static const char *const names[] = { "GBA 1", "GBA 2", "GBA 3", "GBA 4" };
        waitForEnd(p.thread, names[p.port]);
        p.thread = nullptr;
        if (p.log) fclose(p.log);
    });
}

int64_t gbaTick() {
    const OSTime from = OSGetTime();
    if (gbasTogether)
        eachPlayer([](Player &p) {
            while (p.caughtUp != ticks) OSSleepTicks(OSMicrosecondsToTicks(200));
        });
    const int64_t waited = gbasTogether ? OSGetTime() - from : 0;
    ticks++;
    eachPlayer([](Player &p) { OSSignalEvent(&p.wake); });
    return waited;
}

// --- The link ---

void gbaSend(int port, const uint8_t *command, int size, uint32_t delay) {
    Player &p = players[port];
    memcpy(p.data, command, std::min(size, 5));
    // 4 microseconds a bit both ways, then the wait the game asked for, in whole turns
    const int back = command[0] == READ ? 5 : command[0] == WRITE ? 1 : 3;
    p.turnsBefore = std::max<int>(1, ((size + back) * 32 + delay + 60) / 61);
    p.asked++;
    OSSignalEvent(&p.wake);
}
bool gbaAnswered() { return done != 0; }
uint32_t gbaDone() { return done ? done.exchange(0) : 0; }
int gbaAnswer(int port, uint8_t *to, int size) {
    const Player &p = players[port];
    if (p.size) memcpy(to, p.data, std::min(size, p.size));
    return p.size;
}
void gbaWait(uint32_t microseconds) { OSWaitEventWithTimeout(&finished, microseconds * 1000); }

static uint32_t programKey(int color, int speed, uint32_t length) {
    // As the sound chip's program does it, after Dolphin's description
    uint16_t a, b;
    if (speed < 0) a = ((~speed + 3) << 1) | (color << 4);
    else if (!speed) a = (color << 1) | 0x70;
    else a = ((speed - 1) << 1) | (color << 4);
    const uint16_t size = (std::max<int32_t>((length + 7) & ~7, 0x200) - 0x200) >> 3;
    uint32_t t = (((uint32_t(size) << 16) | 0x3F80) & 0x3F80FFFF) << 1;
    t += uint32_t(int16_t(int8_t(t >> 8)) & size) << 16;
    b = t >> 16;
    a |= (size & 0x4000) >> 14;
    t = ((a & 0xFF) << 16) + ((b & 0xFF) << 16) + (b << 8);
    a |= ((t >> 8) & 0xFF00) | 0x8080;
    b |= 0x8080;
    const uint32_t mask = b & 0x200 ? 0x6F646573 : 0x6177614B;
    return (uint32_t(a) << 16 | b) ^ mask;
}
uint32_t gbaKey(const uint8_t *c, int color, int speed, uint32_t length, uint32_t *second) {
    *second = programKey(color, speed, length);
    return (c[0] | c[1] << 8 | c[2] << 16 | uint32_t(c[3]) << 24) ^ 0x6F646573;
}

// --- What the others want to know ---

void gbaKeys(int port, uint32_t held) { players[port].keys = held; }
bool gbaInUse(int port) { return (gbasPlugged >> port & 1) && players[port].screen.inUse; }
uint32_t gbaPictures(int port) { return players[port].screen.count; }
uint32_t *gbaPicture(int port) { return gbasPlugged >> port & 1 ? (uint32_t *)players[port].screen.shown : nullptr; }
GbaStats gbaStats(int port) { return players[port].stats; }

const char *gbaBlack(int port) {
    static bool told[4]; // Once each time
    Player &p = players[port];
    if (!p.reported) return nullptr;
    if (!told[port]) {
        told[port] = true;
        return p.report;
    }
    if (!p.screen.blackFor) told[port] = p.reported = false;
    return nullptr;
}

void gbaRecord(const char *folder) {
    static int number = 0;
    number++;
    for (Player &p : players)
        if (p.thread && p.screen.inUse) {
            Gba2DRecord *r = (Gba2DRecord *)memalign(64, sizeof(Gba2DRecord));
            if (!r) return;
            p.recorded = nullptr;
            p.toRecord = r;
            for (int i = 0; i < 500 && !p.recorded; i++) {
                gbaTick();
                OSSleepTicks(OSMillisecondsToTicks(5));
            }
            if (!p.recorded) continue; // Still being written, so it can't be freed
            char name[200];
            snprintf(name, sizeof(name), "%sgba%d-%d.bin", folder, p.port + 1, number);
            if (FILE *f = fopen(name, "wb")) {
                fwrite(r, 1, sizeof(*r), f);
                fclose(f);
            }
            free(r);
        }
}

void gbaWear(const uint16_t (*clothes)[2][4], GbaBlock block, const uint16_t *const *colors) {
    gbaOtherClothes = false;
    gbaBlock = nullptr;
    if (!clothes) return;
    for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 8; k++) { // The GBA has the lowest byte first
            gbaClothes[i].from[k] = clothes[i][0][k / 2] >> k % 2 * 8;
            gbaClothes[i].to[k] = clothes[i][1][k / 2] >> k % 2 * 8;
        }
        gbaBlockColors[i] = block ? colors[i] : nullptr;
    }
    gbaBlock = block;
    gbaOtherClothes = true;
}
