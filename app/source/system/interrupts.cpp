// The heart of the GameCube around the game: its clock, its interrupts, and what happens when none of its threads has work.
//
// On a GameCube an interrupt comes at any moment. Here they're only delivered when the game turns them on, which it does all
// the time. So everything that waits (the next video frame, a timer, sound, the GBAs) is looked at in due() and handed to the
// game's own handlers in deliver().
#include <algorithm>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include "both.h"
#include "system.h"
#include "game-names.h"
#include "commands.h"
#include "crash.h"
#include "disc.h"
#include "gba.h"
#include "movies.h"
#include "players.h"
#include "ports.h"
#include "region.h"
#include "sound.h"
#include "sound-chip.h"
#include "test-script.h"

volatile uint32_t videoFrames = 0;
uint32_t heldFrames = 0, heldMicroseconds = 0;
uint64_t idleTicks = 0;
extern "C" {
volatile uint32_t interruptsOn = 0;
uint8_t *hostStack;
}

static volatile uint32_t pending = 0; // Interrupts waiting, a bit each
static volatile uint32_t idles = 0;
static uint64_t nextFrame = 0, timerAt = NEVER;
static uint64_t drawnAt = NEVER; // When to say that drawing is done
static bool idling = false; // No thread of the game has anything to do

// --- The clock ---

static uint64_t skipped = 0;
uint64_t gameTime() { return OSGetTime() + skipped; } // Reading the counter directly goes wrong in Cemu
void skipTime(int64_t time) { skipped += time; }

int64_t videoLateness() { return gameTime() - nextFrame; }
void drawingDoneAt(uint64_t time) { drawnAt = time; }
void raiseInterrupt(Interrupt which) { pending |= 1u << which; }

InterruptState interruptState() {
    uint64_t now = gameTime();
    auto in = [&](uint64_t when) { return when == NEVER ? -1 : int(int64_t(when - now) / int(MILLISECOND)); };
    return { pending, idles, interruptsOn, (uint32_t)OSGetTick(), uint32_t(now), in(timerAt), in(nextFrame) };
}

// --- Which interrupts are due ---

static void checkVideo(uint64_t now) {
    // Every frame the game swaps its players' screens and buttons with the GBAs, which always fits in a frame on a GameCube.
    // If it didn't here, the game would think the GBAs are gone, and scenes can hang. The same goes for the game's own step.
    // So the next frame waits for them, but not for longer than a tenth of a second
    static uint64_t heldSince = 0;
    if (now < nextFrame || (pending >> VIDEO & 1)) return;
    if (!heldSince) heldSince = now;
    bool stepDone = idling && !gbasBusy();
    if (!stepDone && now - heldSince <= SECOND / 10) return;
    if (now != heldSince) {
        heldFrames++;
        heldMicroseconds += (now - heldSince) * 1000 / MILLISECOND;
    }
    heldSince = 0;
    raiseInterrupt(VIDEO);
}

static bool due() {
    checkPorts();
    uint64_t now = gameTime();
    if (now >= drawnAt) {
        raiseInterrupt(DRAWING_DONE);
        drawnAt = NEVER;
    }
    if (movieDecoded()) raiseInterrupt(MOVIE);
    if (soundPartDone()) raiseInterrupt(SOUND_CHIP);
    checkVideo(now);
    if (soundBlockDue(now)) raiseInterrupt(SOUND_OUTPUT);
    return pending || now >= timerAt;
}

// --- Handing them to the game ---

static void runHandler(uint32_t which, uint32_t *context) {
    // As the game's __OSDispatchInterrupt does, and then switch threads if it woke a more important one
    game(at::OSDisableScheduler);
    switch (which) {
        case DISC: discDone(); break;
        case VIDEO:
            hw(0x2030) |= 0x8000;
            hw(0x202C) = (videoFrames & 1) ? 300 : 1; // The beam's place, for the odd or even field
            if (ram(0x3040 + 4 * VIDEO)) game(at::__VIRetraceHandler, uint32_t(VIDEO), context);
            break;
        case DRAWING_DONE: game(at::GXFinishInterruptHandler, uint32_t(DRAWING_DONE), context); break;
        case SOUND_MEMORY: game(at::__ARHandler, uint32_t(SOUND_MEMORY), context); break;
        case SOUND_CHIP: soundChipMessage(context); break;
        case SOUND_OUTPUT: game(at::__AIDHandler, uint32_t(SOUND_OUTPUT), context); break;
        case PORTS: answerPorts(context); break;
        case MOVIE: wakeMovie(); break;
    }
    game(at::OSEnableScheduler);
    game(at::__OSReschedule);
}

static void newVideoFrame() {
    // Keep the pace, but don't try to catch up after a long wait
    uint64_t now = gameTime();
    nextFrame += VIDEO_FRAME;
    if (now > nextFrame + VIDEO_FRAME * 4) nextFrame = now - VIDEO_FRAME * 3; // Still late, so that pictures are skipped
    videoFrames = videoFrames + 1;
    onOurStack(runTests);
    onOurStack(tick);
    if (gbaPorts) onOurStack(updatePlayers);
    trail.add('g', videoFrames);
    onOurStack(runCommands);
}

static uint32_t takeInterrupt() {
    // A timer that's over goes first, then the highest number
    if (gameTime() >= timerAt) {
        timerAt = NEVER;
        return TIMER;
    }
    uint32_t which = 31 - __builtin_clz(pending);
    pending &= ~(1u << which);
    return which;
}

static void deliver() {
    while (interruptsOn && due()) {
        interruptsOn = 0;
        uint32_t which = takeInterrupt();
        trail.add('i', which);
        if (which == VIDEO) newVideoFrame();
        if (which == SOUND_OUTPUT) startSoundBlock();
        // The interrupted thread's place goes in its context, marked so that nothing else saves over it
        uint32_t *context = &ram(ram(0xD4) - (uint32_t)game_ram);
        if (!game_OSSaveContext(context)) {
            ((uint16_t *)context)[0x1A2 / 2] |= 2;
            if (which == TIMER) game(at::DecrementerExceptionCallback, 8u, context); // This loads the context itself
            else runHandler(which, context);
            game_OSLoadContext(context);
        }
        trail.add('d', which);
        interruptsOn = 1;
    }
}

static void idle() {
    // No thread of the game can run until an interrupt comes, so do our own work or rest
    if (drawingWaits()) onOurStack(drawPiece);
    else if (drawnAt != NEVER) drawnAt = 0; // Nothing else to do, so drawing can be over
    else if (portsWait()) onOurStack(gbaWait, 100);
    else if (testHurries() && !soundMixing()) {
        uint64_t next = std::min({ nextFrame, nextSoundBlock, timerAt }), now = gameTime();
        if (next > now) skipTime(next - now);
    }
    else {
        idles = idles + 1;
        onOurStack(OSSleepTicks, 0, MILLISECOND / 10);
    }
}

// --- The game's functions for these ---

extern "C" {

uint32_t game_OSDisableInterrupts() {
    uint32_t before = interruptsOn;
    interruptsOn = 0;
    return before;
}

uint32_t game_OSRestoreInterrupts(uint32_t on) {
    uint32_t before = interruptsOn;
    interruptsOn = on & 1;
    if (interruptsOn && due()) deliver();
    return before;
}

uint32_t game_OSEnableInterrupts() {
    uint32_t before = game_OSRestoreInterrupts(1);
    // With no thread to run, the game's SelectThread waits in a loop for an interrupt to bring one
    uint64_t from = gameTime();
    bool quiet = false;
    while (ram(0xD4) == (uint32_t)gameAddress(at::idleContext) && !gameWord(at::RunQueueBits)) {
        idling = drawnAt == NEVER && !pending && !drawingWaits(); // Waiting for its picture isn't the end of a step
        bool any = due();
        idling = false;
        if (quiet) idleTicks += gameTime() - from;
        from = gameTime();
        quiet = !any && !drawingWaits();
        if (any) deliver();
        else idle();
    }
    return before;
}

void game_OSSetCurrentContext(uint32_t *context) { ram(0xC0) = ram(0xD4) = (uint32_t)context; }
uint64_t game_OSGetTime() { return gameTime(); }
uint32_t game_OSGetTick() { return uint32_t(gameTime()); }
uint64_t game___OSGetSystemTime() { return gameTime(); }
void game_PPCMtdec(uint32_t ticks) { timerAt = gameTime() + ticks; }
uint32_t game_PPCMfmsr() { return 0x1032 | interruptsOn << 15; }

void game_PPCHalt() {
    note("The game stopped itself (called from %08X)", (unsigned)oldAddress((uint32_t)__builtin_return_address(0)));
    while (true) {
        onOurStack(tick);
        onOurStack(OSSleepTicks, 0, SECOND / 60);
    }
}

#if defined(PART) && !defined(GAME_NAVI)
uint32_t game_OSSetBootDol(uint32_t) { return bootsOther = true, 0; } // The game's third choice in its menu does this
#endif

void game_OSResetSystem(int reset, uint32_t code, int menu) {
    note("The game asked for a reset (%d, %08X, %d)", reset, (unsigned)code, menu);
#ifdef PART
    // As a GameCube does: the program that the game named, or else the disc's first one, with the settings that it kept
#ifdef GAME_NAVI
    const bool other = true; // It never names a program, and the disc's first one is the main game. This is its "Return to Title Screen?"
#else
    const bool other = bootsOther;
#endif
    handover.restarted = other || !reset, handover.code = code;
    memcpy(handover.settings, game_ram + 0x700000, sizeof(handover.settings));
    onOurStack(leave, other ? Next::OTHER : Next::SAME);
#endif
    game_PPCHalt();
}

void emptyContext(uint32_t *c) {
    // From switch.s: a thread that can't go on. Write it down, and leave the rest of the program to the reports
    note("Empty context at %08X (%08X on a GameCube), current thread %08X, stack %08X", (unsigned)(uint32_t)c,
        (unsigned)oldAddress((uint32_t)c), (unsigned)oldAddress(ram(0xE4)), (unsigned)c[1]);
    for (int i = 0; i < 0x318 / 4; i += 8)
        note(" %03X: %08X %08X %08X %08X %08X %08X %08X %08X", i * 4, (unsigned)c[i], (unsigned)c[i + 1], (unsigned)c[i + 2],
            (unsigned)c[i + 3], (unsigned)c[i + 4], (unsigned)c[i + 5], (unsigned)c[i + 6], (unsigned)c[i + 7]);
    while (true) {
        onOurStack(tick);
        OSSleepTicks(OSMillisecondsToTicks(16));
    }
}
}

// --- Starting the game ---

uint32_t oldAddress(uint32_t a) {
    if (a - (uint32_t)game_code < at::dataStart - at::codeStart) return a - (uint32_t)game_code + at::codeStart;
    if (a - (uint32_t)game_data < at::dataEnd - at::dataStart) return a - (uint32_t)game_data + at::dataStart;
    if (a - (uint32_t)game_ram < GAME_MEMORY) return a - (uint32_t)game_ram + 0x80000000;
    return 0;
}

bool setUpGame() {
    if (!startCommands()) {
        note("Not enough memory");
        return false;
    }
    // What the GameCube's startup leaves at the beginning of memory: the disc's name, and where its list of files is
    uint32_t files[4]; // Main program, list of files, its size, most it can be
    if (!readDisc(game_ram, 0x20, 0) || !readDisc((uint8_t *)files, 16, 0x420)) return false;
#ifdef MENU_FOR_THREE
    if (naviThere) files[3] += 96; // For the files that are added
#endif
    uint32_t list = (GAME_MEMORY - files[3]) & ~31;
    if (!readDisc(game_ram + list, files[2], files[1])) return false;
#ifdef MENU_FOR_THREE
    useMenuFiles(game_ram + list, files[2], files[3]);
#endif
#ifdef NAVI_ENGLISH
    useEnglishFiles(game_ram + list);
#endif
    ram(0x20) = 0x0D15EA5E; // Started normally
    ram(0x24) = 1;
    ram(0x28) = ram(0xF0) = GAME_MEMORY;
    ram(0x2C) = 3; // The kind of GameCube
    ram(0x34) = ram(0x38) = (uint32_t)game_ram + list;
    ram(0x3C) = files[3];
    ram(0xD0) = 0x1000000; // The sound chip's memory
    ram(0xF8) = BUS_SPEED;
    ram(0xFC) = PROCESSOR_SPEED;
    hw(0) = 0x0C; // The graphics chip's command processor is idle
    if (handover.restarted) {
        // What a restart leaves, for OSGetResetCode. The PAL release's library is newer and reads a list, which starts with "yes" and the code
        ram<uint8_t>(0x30E2) = 1;
#ifdef GAME_PAL
        ram(0x30F0) = (uint32_t)&ram(0x2F00);
        ram(0x2F00) = 1;
        ram(0x2F04) = handover.code;
        ram(0x2F0C) = (uint32_t)game_ram + 0x700000; // From here to there OSInit doesn't clear: the settings below
        ram(0x2F10) = ram(0x2F0C) + sizeof(handover.settings);
#else
        ram(0x30F0) = handover.code;
#endif
        memcpy(game_ram + 0x700000, handover.settings, sizeof(handover.settings));
        const uint32_t *kept = (const uint32_t *)handover.settings;
        note("Started again with code %08X, kept: %08X %08X %08X %08X", (unsigned)handover.code, (unsigned)kept[0], (unsigned)kept[1],
            (unsigned)kept[2], (unsigned)kept[3]);
    }
#ifdef GAME_PAL
    chooseSixtyHertz();
#endif
    nextFrame = gameTime() + VIDEO_FRAME;
    return true;
}

static void gameMain() {
    note("Starting the system library");
    game(at::OSInit);
    note("Running the startup list");
    game(at::__init_user);
    note("Starting the game's main function");
    game(at::main, 0, 0);
    note("The game's main function returned");
    game_PPCHalt();
}
void runGame() { startGame(gameMain, game_ram + (at::firstStack - 0x80000000)); }
