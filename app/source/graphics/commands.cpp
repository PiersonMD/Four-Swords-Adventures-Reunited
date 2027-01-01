#include "commands.h"
#include "laundry.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <malloc.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include "crash.h"
#include "drawn-packer.h"
#include "folder.h"
#include "game-names.h"
#include "gba.h"
#include "menu.h"
#include "sound.h"
#include "draw.h"
#include "tv.h"
#include "system.h"
#include "test-script.h"

static const uint32_t PIPE_SIZE = 0x400000;
Gx gx;
volatile uint32_t graphicsFrames = 0;
uint32_t skippedPictures = 0, redrawnPictures = 0, chipWasBusy = 0;

// The commands collect from pipeStart on, where the game's writes to the graphics pipe go. Those of the picture being made
// are kept until it's finished, for drawing it again or saving it
static uint8_t *pipeStart;
static const uint8_t *nextCommand; // The first that isn't carried out yet
static uint8_t *pictureCommands; // The picture's first
static Gx pictureStart; // The chip's state then
static bool pictureLost = false; // Its first commands are gone, as there were too many

// --- Which parts of the memory were written ---

// The last write to each 4 KB, counted up. In the app with both games, one's memory can be 32 MB behind its tables, as the other's is between
// them. Until 2026-12-31 this only had room for 32 MB, so there every write counted as one to all textures, which took a third of the time
uint32_t writeCount = 1;
static const uint32_t PAGES = 0x4000; // 64 MB, all that the graphics chip's addresses reach
static uint32_t written[PAGES];
static uint32_t pageOf(const void *p) { return std::min<uint32_t>((uint32_t(p) - ((uint32_t)game_extab & ~0xFFFu)) >> 12, PAGES - 1); }

void memoryWritten(const void *from, uint32_t size) {
    if (!size || size > GAME_MEMORY) return;
    writeCount++;
    for (uint32_t i = pageOf(from), last = pageOf((const uint8_t *)from + size - 1); i <= last; i++) written[i] = writeCount;
}
bool writtenSince(const void *from, uint32_t size, uint32_t when) {
#ifndef GAME_NAVI
    if (pageOf(from) == PAGES - 1) // Not the game's memory, and all of that would be one page
        if (const uint32_t last = laundryWritten(from)) return last > when;
#endif
    for (uint32_t i = pageOf(from), last = pageOf((const uint8_t *)from + size - 1); i <= last; i++)
        if (written[i] > when) return true;
    return false;
}

static uint32_t memorySize() { return (uint32_t)game_ram + GAME_MEMORY - (uint32_t)game_extab; }
static const uint8_t *graphicsMemory(uint32_t a) {
    // Addresses in the commands lose their top bits, some down to 64 MB, so find where in the game's memory they fit
    uint32_t offset = (a - (uint32_t)game_extab) & 0x3FFFFFF;
    if (offset < memorySize()) return game_extab + offset;
#ifdef GAME_NAVI
    return nullptr;
#else
    return laundryMemory(offset);
#endif
}

// --- Leaving out pictures when drawing can't keep up. The game still does all its steps ---

static void (*drawCopy)(Gx &g);
static bool skipping = false;
static int skippedInARow = 0;
static bool drawAfterAll = false; // Something later needs a part of the picture that's being skipped

static bool neededLater() {
    // The game often copies a part of the picture to use it as a texture. One that's made all the time can miss a step, but one
    // that isn't may be used for long, so then this step has to be drawn after all
    static std::map<uint32_t, uint32_t> lastDrawn; // The step in which each such texture was drawn, by its place
    uint32_t &last = lastDrawn[gx.bp[0x4B]];
    if (!drawingOff) last = graphicsFrames;
    return drawingOff && skipping && (!last || graphicsFrames - last > 8);
}

static void chooseNext() {
    // Late means that the time for the next video frame is half over already
    bool hurrying = graphicsFrames < test.hurryUntil, wanted = pictureToSave(8);
    const bool late = videoLateness() > int64_t(VIDEO_FRAME / 2), busy = chipBusy();
    skipping = !test.drawAll && !hurrying && !wanted && skippedInARow < 3 && (late || busy);
    if (skipping && busy) chipWasBusy++;
    skippedInARow = skipping ? skippedInARow + 1 : 0;
}

static void copied(Gx &g) {
    // The chip is told to copy the picture. With this bit it goes to the TV, which ends the picture; else it becomes a texture
    const bool toTv = g.bp[0x52] & 0x4000;
    drawingOff = skipping || (graphicsFrames < test.hurryUntil && !pictureToSave(8)); // But draw what a saved picture needs
    if (!toTv) {
        if (neededLater()) drawAfterAll = true;
        if (drawCopy) drawCopy(g);
        return;
    }
    g.endFrame = true;
    if (skipping && drawAfterAll && !pictureLost) return; // runCommands starts it again
    graphicsFrames = graphicsFrames + 1;
    if (int number = pictureToSave()) pictureWanted = true, pictureNumber = number;
    pictureNext = pictureSavedAt(graphicsFrames + 1);
    if (drawCopy) drawCopy(g);
    if (skipping) skippedPictures++, refreshGbas();
    else if (!drawingOff) menuPictureShown();
    chooseNext();
    drawingOff = skipping || (graphicsFrames < test.hurryUntil && !pictureToSave(8));
}

// --- Saving a picture for tests ---

static void savePicture(int number, const uint8_t *commands, uint32_t size) {
    // Everything needed to draw it somewhere else: the state before it, its commands and the game's memory
    char path[120];
    snprintf(path, sizeof(path), OWN_FILE("frame%d.bin"), number);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    const uint32_t memory = memorySize(), part = 0x100000;
    uint32_t header[8] = { 0x46534131, sizeof(Gx), size, (uint32_t)game_extab, memory, (uint32_t)game_data, (uint32_t)game_ram, 0 };
    fwrite(header, 1, sizeof(header), f);
    fwrite(&pictureStart, 1, sizeof(Gx), f);
    fwrite(commands, 1, size, f);
    for (uint32_t at = 0; at < memory; at += part) fwrite(game_extab + at, 1, std::min(part, memory - at), f);
    fclose(f);
}

// --- Carrying out the commands ---

// The game's thread also answers the GBAs, and mostly waits for them once its own work for a step is done. So drawing is left
// until then, and done a piece at a time between their answers and the parts of the sound
static bool undrawn = false, inPieces = false;
static uint64_t pieceEnd = 0;
static bool endPiece() { return inPieces && (gbaAnswered() || soundPartReady() || gameTime() >= pieceEnd); }
bool drawingWaits() { return undrawn; }

// While the chip is behind, the sound has to go on. So a picture that can't be drawn or shown yet is left for later, and the time
// goes to the game's other threads
static OSTime heldSince = 0;
static bool held = false, forRoom = false;
static bool mustHold() {
    if (!inPieces || drawingOff) return false;
    const bool busy = chipBusy();
    if (!busy && roomOnScreens()) return false;
    if (!heldSince) heldSince = OSGetTime(), forRoom = !busy;
    return held = OSGetTime() - heldSince < (OSTime)OSMillisecondsToTicks(150); // Something is wrong then
}
static void endHold() {
    if (heldSince) {
        const uint32_t took = OSTicksToMicroseconds(OSGetTime() - heldSince);
        drawStats.waitMicroseconds += took;
        if (forRoom) drawStats.roomMicroseconds += took;
    }
    heldSince = 0;
}

void drawPiece() {
    held = false;
    inPieces = true;
    if (chipBusy() && mustHold()) {
        inPieces = false;
        OSSleepTicks(OSMillisecondsToTicks(1) / 10);
        return;
    }
    pieceEnd = gameTime() + MILLISECOND / 2;
    runCommands();
    inPieces = false;
    if (held) OSSleepTicks(OSMillisecondsToTicks(1) / 10);
    else endHold();
}

static void beSlow() {
    static uint32_t slowed = 0;
    if (graphicsFrames < test.slowFrom || slowed == graphicsFrames) return;
    slowed = graphicsFrames;
    for (OSTime from = OSGetTime(); OSGetTime() - from < (OSTime)OSMillisecondsToTicks(test.slowBy);) {
    }
}

static bool restartPicture() {
    // Something needs a picture that was being skipped, so go back to its start and draw it
    if (!drawAfterAll) return false;
    drawAfterAll = false;
    if (!skipping || pictureLost) return false;
    skipping = drawingOff = false;
    skippedInARow = 0;
    redrawnPictures++;
    gx = pictureStart;
    return true;
}

static void reportUnknown() {
    static bool told = false;
    if (!gx.unknown || told) return;
    told = true;
    char hex[200] = "";
    for (int i = 0; i < 64; i++) snprintf(hex + i * 2 + i / 4, 4, i % 4 == 3 ? "%02X " : "%02X", gx.badBytes[i]);
    note("Unknown graphics command %02X, %d bytes in, frame %u: %s", gx.badOp, gx.badAt, (unsigned)graphicsFrames, hex);
}

static void makeRoom(const uint8_t *done) {
    // Move what's still needed back to the start of the pipe
    if (game_pipe - pipeStart > (int)PIPE_SIZE) note("Graphics commands overflowed: %d bytes", int(game_pipe - pipeStart));
    if (done - pictureCommands > (int)PIPE_SIZE / 2) { // The picture is getting too long to keep
        pictureCommands = (uint8_t *)done;
        pictureLost = true;
    }
    uint32_t moved = pictureCommands - pipeStart, rest = game_pipe - pictureCommands;
    if (moved) memmove(pipeStart, pictureCommands, rest);
    pictureCommands = pipeStart;
    nextCommand = done - moved;
    game_pipe -= moved;
}

void runCommands() {
    undrawn = false;
    const OSTime started = OSGetTime();
    const uint32_t waitedBefore = drawStats.waitMicroseconds;
#ifdef CHECK_PICTURES
    beSlow();
#else
    (void)beSlow;
#endif
    const uint8_t *at = nextCommand;
    while (true) {
        gx.endFrame = Gx::paused = false;
        at = gx.run(at, game_pipe);
        if (Gx::paused) undrawn = true;
        if (!gx.endFrame) break;
        if (restartPicture()) {
            at = pictureCommands;
            continue;
        }
        if (!pictureLost) offerDrawing(pictureStart, pictureCommands, at - pictureCommands);
        pictureLost = false;
        if (int number = pictureToSave()) {
            note("Saving frame %u: %u bytes of commands", (unsigned)graphicsFrames, (unsigned)(at - pictureCommands));
            savePicture(number, pictureCommands, at - pictureCommands);
            pictureSaved();
        }
        pictureStart = gx;
        pictureCommands = (uint8_t *)at;
    }
    drawStats.cpuMicroseconds += OSTicksToMicroseconds(OSGetTime() - started) - (drawStats.waitMicroseconds - waitedBefore);
    if (gx.finish) {
        // The game hears that drawing is done a little later, as its main thread waits for that and it's when others get to run
        gx.finish = false;
        drawingDoneAt(gameTime() + MILLISECOND);
    }
    reportUnknown();
    makeRoom(at);
}

#ifdef CHECK_PICTURES
static const uint8_t *replayMemory;
static uint32_t replayStart, replaySize;

static void replay(int number) {
    // Draws a picture saved by savePicture as the console would, here or on another console
    char path[120];
    snprintf(path, sizeof(path), OWN_FILE("frame%d.bin"), number);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    uint32_t header[8];
    fread(header, 1, sizeof(header), f);
    static uint8_t *memory = (uint8_t *)memalign(64, 0x1C00000), *commands = (uint8_t *)memalign(64, PIPE_SIZE);
    static Gx state, now;
    if (header[1] > sizeof(Gx) || // An older one has less at the end
        header[1] < offsetof(Gx, versions) || header[2] > PIPE_SIZE || header[4] > 0x1C00000 || !memory || !commands) {
        note("Picture %d can't be drawn again", number);
        fclose(f);
        return;
    }
    fread((void *)&state, 1, header[1], f);
    state.renewVersions();
    fread(commands, 1, header[2], f);
    fread(memory, 1, header[4], f);
    fclose(f);
    replayMemory = memory, replayStart = header[3], replaySize = header[4];
    state.memory = [](uint32_t a) -> const uint8_t * {
        const uint32_t offset = (a - replayStart) & 0x3FFFFFF;
        return offset < replaySize ? replayMemory + offset : nullptr;
    };
    state.onDraw = gx.onDraw, state.onCopy = gx.onCopy, state.onList = nullptr, state.onWhole = gx.onWhole;
    drawingOff = false;
    static const int WARM = 4, TIMES = 20;
    OSTime took = 0;
    uint32_t draws = 0;
    const uint32_t chipBefore = drawStats.chipMicroseconds, chipPicturesBefore = drawStats.chipPictures;
    for (int i = 0; i < WARM + TIMES + 1; i++) {
        pictureNext = i == WARM + TIMES - 1;
        if (i == WARM + TIMES) pictureWanted = true, pictureNumber = number;
        now = state;
        const uint32_t waited = drawStats.waitMicroseconds, drawn = drawStats.draws;
        const OSTime from = OSGetTime();
        for (const uint8_t *at = commands, *end = commands + header[2]; at < end;) {
            now.endFrame = Gx::paused = false;
            at = now.run(at, end);
            if (!now.endFrame) break;
        }
        if (i >= WARM && i < WARM + TIMES)
            took += OSGetTime() - from - OSMicrosecondsToTicks(drawStats.waitMicroseconds - waited), draws += drawStats.draws - drawn;
        graphicsFrames = graphicsFrames + 1;
        videoFrames = videoFrames + 1; // Or it would count as a freeze
    }
    note("Picture %d: %u draws, %u soft layers so far, %.2f ms, chip %.2f ms", number, (unsigned)(draws / TIMES), (unsigned)drawStats.mists,
        OSTicksToMicroseconds(took) / 1000.0 / TIMES, (drawStats.chipMicroseconds - chipBefore) / 1000.0 / std::max(1u, unsigned(drawStats.chipPictures - chipPicturesBefore)));
}

void replayPictures(int count) {
    for (int i = 1; i <= count; i++) replay(i);
    note("All pictures saved");
}
#endif

bool startCommands() {
    pipeStart = (uint8_t *)memalign(64, PIPE_SIZE + 0x100000);
    game_pipe = pictureCommands = pipeStart;
    nextCommand = pipeStart;
    gx.memory = graphicsMemory;
    Gx::pause = endPiece;
    Gx::noRoom = mustHold;
    drawCopy = gx.onCopy;
    gx.onCopy = copied;
    return pipeStart;
}

// --- The game's functions for these ---

#ifdef GAME_NAVI
static void showAllPictures() {
    // The game has two pictures in memory and draws one while the other is on the TV. When its last one isn't on the TV yet, it
    // throws the new one away and draws it again. Here nothing is shown from its memory, so the last one always counts as shown
    int16_t *screens = (int16_t *)gameWord(at::screens); // Three addresses, how many there are, then which is drawn, done and shown
    if (screens) screens[12] = screens[11];
}
#endif

extern "C" {
void game_PPCSync() { // Ends GXFlush
#ifdef GAME_NAVI
    showAllPictures();
#endif
    uint32_t waiting = game_pipe - nextCommand;
    if (!waiting) return;
    if (waiting > 4096 && waiting < PIPE_SIZE / 4) {
        undrawn = true;
        return;
    } // Later, but what shows a finished picture is short and goes now
    trail.add('s', waiting);
    onOurStack(runCommands);
    trail.add('t', videoFrames);
}

#ifdef CHECK_PICTURES
void game_GXBegin(uint32_t primitive, uint32_t format, uint32_t count) {
    // The same as the game's, but it can log who draws, for a frame named in test.txt
    if (graphicsFrames == test.traceFrame) {
        char line[300];
        int n = snprintf(line, sizeof(line), "Draw %02X x%u:", (unsigned)primitive, (unsigned)count);
        uint32_t *stack = (uint32_t *)__builtin_frame_address(0);
        for (int i = 0; i < 12 && stack[0]; i++) {
            stack = (uint32_t *)stack[0];
            n += snprintf(line + n, sizeof(line) - n, " %08X", (unsigned)oldAddress(stack[1]));
        }
        note("%s", line);
    }
    uint32_t *data = (uint32_t *)gameWord(at::__GXData);
    const uint32_t changed = data[1452 / 4];
    if (changed & 1) game(at::__GXSetSUTexRegs);
    if (changed & 2) game(at::__GXUpdateBPMask);
    if (changed & 4) game(at::__GXSetGenMode);
    if (changed & 8) game(at::__GXSetVCD);
    if (changed & 16) game(at::__GXSetVAT);
    if (changed & 24) game(at::__GXCalculateVLim);
    data[1452 / 4] = 0;
    if (!data[0]) game(at::__GXSendFlushPrim);
    *game_pipe++ = primitive | format;
    *(uint16_t *)game_pipe = count;
    game_pipe += 2;
}
#endif
}
