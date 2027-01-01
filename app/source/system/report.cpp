// What goes into boot-watch.txt
#include "report.h"
#include "choices.h"
#include <algorithm>
#include <cstdarg>
#include <cstring>
#include <malloc.h>
#include <coreinit/alarm.h>
#include <coreinit/memheap.h>
#include <coreinit/memorymap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include "adapter.h"
#include "commands.h"
#include "crash.h"
#include "disc.h"
#include "folder.h"
#include "both.h"
#include "game-names.h"
#include "gba.h"
#include "draw.h"
#include "tv.h"
#include "maps.h"
#include "menu.h"
#include "movies.h"
#include "players.h"
#include "rumble.h"
#include "handhelds.h"
#include "tv-packer.h"
#include "drawn-packer.h"
#include "sound.h"
#include "gba-sound.h"
#include "system.h"
#include "test-script.h"

static OSThread *gameThread, *watcher = nullptr;
static volatile bool stopping = false;

// Most numbers only ever count up. This gives how much one grew since the last report
struct Growth {
    uint64_t last = 0;
    uint64_t since(uint64_t now) {
        uint64_t grown = now < last ? now : now - last; // It begins again when a 3DS's app does
        last = now;
        return grown;
    }
};
static uint32_t atLeast1(uint32_t n) { return std::max<uint32_t>(1, n); }

static char text[12000];
static int length;
static void add(const char *format, ...) __attribute__((format(printf, 1, 2)));
static void add(const char *format, ...) {
    if (length > (int)sizeof(text) - 400) return;
    va_list values;
    va_start(values, format);
    length += vsnprintf(text + length, sizeof(text) - length, format, values);
    va_end(values);
}

// --- Where the game is ---

static uint32_t place(uint32_t a) {
    uint32_t old = oldAddress(a);
    return old ? old : a;
} // As on a GameCube, if it's the game's

// Copied while the game's thread stands still. Nothing of the system may be used then, not even for writing a number as text:
// the game may have been stopped in the middle of the same thing, and both would wait for each other for good
static struct {
    uint32_t at, from, calls[16];
    int callCount;
    InterruptState interrupts;
    struct {
        uint32_t address, state, suspended, priority, calls[9];
        int callCount;
    } threads[24];
    int threadCount;
} seen;

template <typename Valid> static int findCalls(uint32_t stack, uint32_t *to, int most, Valid valid) {
    // Who called whom, from the stack
    int n = 0;
    for (int k = 0; k < most && valid(stack); k++) {
        stack = *(uint32_t *)stack;
        if (!valid(stack)) break;
        if (uint32_t a = ((uint32_t *)stack)[1]) to[n++] = a;
    }
    return n;
}

static void lookAtGame() {
    const OSContext &c = gameThread->context;
    seen.at = c.srr0;
    seen.from = c.lr;
    seen.interrupts = interruptState();
    seen.callCount = findCalls(c.gpr[1], seen.calls, 16, [](uint32_t a) { return a > 0x10000000 && a < 0x14000000 && !(a & 3); });
    const uint32_t first = (uint32_t)game_extab, size = (uint32_t)game_ram + GAME_MEMORY - first;
    auto valid = [&](uint32_t a) { return a - first < size && !(a & 3); };
    int n = 0;
    for (uint32_t t = ram(0xDC); valid(t) && n < 24; t = *(uint32_t *)(t + 0x2FC)) {
        auto &s = seen.threads[n++];
        s.address = t;
        s.state = *(uint16_t *)(t + 0x2C8);
        s.suspended = *(uint32_t *)(t + 0x2CC);
        s.priority = *(uint32_t *)(t + 0x2D0);
        s.callCount = findCalls(*(uint32_t *)(t + 4), s.calls, 9, valid);
    }
    seen.threadCount = n;
}

static void addGameThread(bool stuck) {
    const InterruptState &s = seen.interrupts;
    add("%s%u frames, %u disc reads, %.1f MB; at", stuck ? "STUCK: " : "", (unsigned)videoFrames, (unsigned)discReads, discBytes / 1e6);
    add(" %08x %08x pending %x timer %d frame %d idles %d on %d tick %x tb %x;", (unsigned)place(seen.at), (unsigned)place(seen.from),
        (unsigned)s.pending, s.timerIn, s.frameIn, (int)s.idles, (int)s.on, (unsigned)s.tick, (unsigned)s.time);
    for (int i = 0; i < seen.callCount; i++) add(" %08X", (unsigned)place(seen.calls[i]));
}

static void addAllThreads() {
    // Every thread of the game: its state (1 ready, 2 running, 4 waiting, 8 finished), priority and calls
    for (int k = 0; k < seen.threadCount; k++) {
        const auto &t = seen.threads[k];
        add("\n   %08x state %d suspended %d priority %d:", (unsigned)place(t.address), (int)t.state, (int)t.suspended, (int)t.priority);
        for (int j = 0; j < t.callCount; j++)
            if (uint32_t a = oldAddress(t.calls[j])) add(" %08X", (unsigned)a);
    }
}

// --- How each part is doing ---

static void addDrawing(uint32_t pictures) {
    static DrawStats before = {};
    const DrawStats now = drawStats;
    const float each = atLeast1(pictures);
    add("\n   drawn %u: draws %u vertices %u lists %u copies %u unknown %u (%x)", (unsigned)graphicsFrames, (unsigned)gx.draws,
        (unsigned)gx.vertices, (unsigned)gx.lists, (unsigned)gx.copies, (unsigned)gx.unknown, gx.badOp);
    add("\n   shaders %u textures %u uploads %u problems %u;", (unsigned)now.shaders, (unsigned)now.textures, (unsigned)now.uploads,
        (unsigned)now.problems);
    add(" each frame: %.1f draws of %.1f, %.0f vertices, %.2f ms work, %.2f ms waiting, %.2f MB checked;",
        (now.draws - before.draws) / each, (now.asked - before.asked) / each, (now.vertices - before.vertices) / each,
        (now.cpuMicroseconds - before.cpuMicroseconds) / 1000.0f / each, (now.waitMicroseconds - before.waitMicroseconds) / 1000.0f / each,
        (now.textureBytes - before.textureBytes) / 1e6f / each);
    add(" %.0f vertices kept, %.0f converted, %.2f MB of theirs checked", (now.kept - before.kept) / each,
        (now.converted - before.converted) / each, (now.keptChecked - before.keptChecked) / 1e6f / each);
    add("\n   LOOK: %s, %.2f soft layers and %.2f ms for the chip in each picture", drawsSharp() ? "sharp" : "original",
        (now.mists - before.mists) / each,
        (now.chipMicroseconds - before.chipMicroseconds) / 1000.0f / atLeast1(now.chipPictures - before.chipPictures));
    before = now;
}

static void addSound() {
    static Growth parts, voices, time;
    const uint32_t made = atLeast1(parts.since(soundStats.parts));
    add("\n   sound: %u parts, %.1f voices and %.0f us in each, %u gaps, %u late parts, %u blocks late and %u played twice", (unsigned)soundStats.parts,
        float(voices.since(soundStats.voices)) / made, float(time.since(soundStats.mixMicroseconds)) / made, (unsigned)soundStats.gaps,
        (unsigned)soundStats.late, (unsigned)soundStats.waited, (unsigned)soundStats.repeated);
}

static void addSpeed(uint32_t pictures) {
    static OSTime then = OSGetTime();
    static Growth frames;
    const float seconds = std::max(0.1f, OSTicksToMilliseconds(OSGetTime() - then) / 1000.0f);
    then = OSGetTime();
    add("\n   SPEED: %.1f pictures and %.1f frames a second; stack %u of 65536", pictures / seconds,
        frames.since(videoFrames) / seconds, (unsigned)stackUsed());
}

static void addGba(int i) {
    static struct {
        Growth frames, busy, drawn, picture, turns;
    } grown[4];
    auto &g = grown[i];
    const GbaStats s = gbaStats(i);
    const uint32_t drawn = g.drawn.since(s.drawn);
    add("\n   GBA %d: %u frames, %u commands (%u unanswered), %.2f ms a frame, %u drawn at %.2f ms, %u turns,", i + 1, (unsigned)s.frames,
        (unsigned)s.commands, (unsigned)s.unanswered, g.busy.since(s.busyMicroseconds) / 1000.0f / atLeast1(g.frames.since(s.frames)),
        (unsigned)drawn, g.picture.since(s.pictureMicroseconds) / 1000.0f / atLeast1(drawn), (unsigned)g.turns.since(s.turns));
    add(" in use for %u pictures: %u repeated %u missed, %s", (unsigned)gbaShown[i], (unsigned)gbaRepeated[i], (unsigned)gbaMissed[i],
        s.known ? "known" : "not known");
}

static void addWaiting(uint32_t pictures) {
    static Growth busy, skipped, redrawn, idle, held, heldTime;
    add("\n   STEPS: %u of %u not drawn, %u drawn after all, %.2f ms idle in each", (unsigned)skipped.since(skippedPictures),
        (unsigned)atLeast1(pictures), (unsigned)redrawn.since(redrawnPictures),
        OSTicksToMicroseconds(idle.since(idleTicks)) / 1000.0f / atLeast1(pictures));
    add("; the chip was busy at %u", (unsigned)busy.since(chipWasBusy));
    const uint32_t frames = held.since(heldFrames);
    const float time = heldTime.since(heldMicroseconds) / 1000.0f;
    if (gbaPorts) add("\n   GBA link: %u frames waited for it, %.1f ms each", (unsigned)frames, time / atLeast1(frames));
}

static void addMemory() {
    // Everything the app allocates comes from one heap. If something is never given back, more is in use each time the game is
    // at the same place. What was in use at once at most, with the gaps in between, is never given back
    static const MEMHeapHandle heap = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM2);
    static const uint32_t all = (uint32_t)heap->dataEnd - (uint32_t)heap->dataStart;
    const struct mallinfo now = mallinfo();
    add("\n   MEMORY: %.2f MB in use, %.2f at most, of %.2f; %u textures, %u copied pictures of %.2f MB", now.uordblks / 1e6f,
        now.arena / 1e6f, all / 1e6f, (unsigned)drawStats.textures, (unsigned)drawStats.copies, drawStats.copyBytes / 1e6f);
}

static void addMovies() {
    static Growth pictures, time;
    const uint32_t shown = pictures.since(moviePictures);
    const float took = time.since(movieMicroseconds) / 1000.0f;
    if (shown) add("\n   MOVIE: %u pictures, %.2f ms each", (unsigned)shown, took / shown);
}

static void addControllers() {
    add("\n   BUTTONS: %u %u %u %u presses so far, GBAs %x, %s, %d fast surfaces, maps %u kept %u sent, %u GBA refreshes",
        (unsigned)buttonPresses[0], (unsigned)buttonPresses[1], (unsigned)buttonPresses[2], (unsigned)buttonPresses[3],
        (unsigned)gbasPlugged, (const char *[]){ "GamePad first", "all remotes", "GameCube first", "3DS first" }[choices.playerOne], fastSurfaces,
        (unsigned)mapsKept, (unsigned)mapsSent, (unsigned)gbaRefreshes);
    add("\n   RUMBLE: began %u times so far; hits %u %u %u %u, shakes for all %u", (unsigned)rumbles, (unsigned)hits[0], (unsigned)hits[1],
        (unsigned)hits[2], (unsigned)hits[3], (unsigned)shakes);
    add("\n   GBA SOUND: %u tunes so far, remotes with their speaker on %x, %u packets sent to them, busy %u times", (unsigned)gbaSoundStats.tunes,
        (unsigned)gbaSoundStats.speakers, (unsigned)gbaSoundStats.packets, (unsigned)gbaSoundStats.busy);
    static Growth time, bytes;
    const HandheldStats &h = handheldStats;
    add("\n   3DS: joined %u times, heard %u, sent %u packets, %.1f KB and %.1f ms since the last report, %u tiles again, %u refused, %u with sound",
        (unsigned)h.joined, (unsigned)h.heard, (unsigned)h.packets, bytes.since(h.bytes) / 1000.0f, time.since(h.microseconds) / 1000.0f,
        (unsigned)h.again, (unsigned)h.refused, (unsigned)h.sounds);
    const uint32_t since = h.sendingSince;
    add("; longest send %u us, one on its way for %u", (unsigned)h.longestSend,
        since ? unsigned(uint32_t(OSTicksToMicroseconds(OSGetSystemTime())) - since) : 0);
    static Growth packs, packTime, tvBytes, tvPackets, tvAgain, tvNeedless, unfinished, shown, best, music;
    const float pictures = packs.since(tvPackerStats.pictures);
    add("\n   TV ON A 3DS: since the last report %.0f pictures packed in %.2f ms each, %.1f KB in %.0f packets, %.0f sent again, %.0f of them for nothing, %.0f unfinished; "
        "it showed %.0f, %08x; %u us at most, quality %d, %.0f at the best; %.0f packets of music",
        pictures, pictures ? packTime.since(tvPackerStats.microseconds) / 1000.0f / pictures : packTime.since(tvPackerStats.microseconds),
        tvBytes.since(h.tvBytes) / 1000.0f, float(tvPackets.since(h.tvPackets)), float(tvAgain.since(h.tvAgain)), float(tvNeedless.since(h.tvNeedless)),
        float(unfinished.since(h.tvUnfinished)), float(shown.since(h.tvShown)), (unsigned)h.tvTook, (unsigned)tvPackerStats.most, (int)h.tvQuality, float(best.since(h.tvBest)),
        float(music.since(h.music)));
    static Growth drawings, loads, drawnBytes, drawnTime, cant, copied;
    const DrawnStats &d = drawnStats;
    const float made = drawings.since(d.drawings), things = loads.since(d.loads), couldnt = cant.since(d.cant);
    add("\n   DRAWN ON A 3DS: %.0f drawings of %.1f KB, %.0f times things for later, %.0f times not possible (%s); %.1f ms in all, %.2f at most so far, %.2f of the game's; "
        "%u textures and %u maps with %u KB so far; began %u times, ended %u; %u shimmers left out; so far: %s",
        made, made ? drawnBytes.since(d.bytes) / 1000.0f / made : drawnBytes.since(d.bytes), things, couldnt, couldnt && d.why ? d.why : "-", drawnTime.since(d.microseconds) / 1000.0f,
        d.most / 1000.0f, copied.since(d.copied) / 1000.0f, (unsigned)d.textures, (unsigned)d.meshes, unsigned(d.squeezed / 1000), (unsigned)d.begun, (unsigned)d.ended, (unsigned)d.shimmers, drawnTroubles());
    static Growth notDrawn, gbaPictures, gbaLeftOut, gbaPackets, gbaTwice, gbaBytes, gbaLoose;
    static Growth missed, late;
    add("\n   NOT DRAWN BY IT for %.2f s; %.0f pictures left out, %.0f took too long to make; %u textures were changed too early so far", notDrawn.since(h.notDrawn) / 1000000.0f, float(missed.since(d.missed)), float(late.since(d.late)), (unsigned)d.overwrites);
    add("\n   GBA ON A 3DS: %.0f pictures and %.0f left out, %.0f packets and %.0f a second time, %.1f KB that would be %.1f", float(gbaPictures.since(h.gbaPictures)), float(gbaLeftOut.since(h.gbaLeftOut)),
        float(gbaPackets.since(h.gbaPackets)), float(gbaTwice.since(h.gbaTwice)), gbaBytes.since(h.gbaBytes) / 1000.0f, gbaLoose.since(h.gbaLoose) / 1000.0f);
    add("\n   SHARED: %s", sharingNotes());
    for (int i = 0; i < HANDHELDS; i++) {
        static Growth shownBy[HANDHELDS], againTo[HANDHELDS];
        HandheldNotes n;
        if (!handheldNotes(i, n)) continue;
        add("\n   3DS %d: %s%s%s%s; showed %u, %u packets again; drawn after %.1f ms, %.1f at most; not heard for %.1f ms at most; %.1f%% lost lately, %u mended with %u; says %08x", i + 1,
            n.there ? "there" : "gone", n.watches ? ", TV" : "", n.fast ? ", 60" : ", 30", n.music ? ", sound" : "", (unsigned)shownBy[i].since(n.shown),
            (unsigned)againTo[i].since(n.again), n.took / 1000.0f, n.longest / 1000.0f, n.silence / 1000.0f, n.loss / 10.0f, (unsigned)n.mended,
            (unsigned)n.mends, (unsigned)n.about);
        if (n.drawing) add("; draws itself: chip %.1f ms, processor %.1f ms", (n.drawing >> 16) / 100.0f, (n.drawing & 0xFFFF) / 100.0f);
        if (n.tells) add("; TV sound began %u times, %u holes, %u packets not sent", (unsigned)n.begun, (unsigned)n.holes, (unsigned)n.errors);
    }
    add("\n   CONTROLLERS: %s; batteries %d %d %d %d; adapter %s, %u reports, %u errors", seatText, batteries[0], batteries[1],
        batteries[2], batteries[3], adapterThere ? "there" : "not there", (unsigned)adapterReports,
        (unsigned)adapterErrors);
}

// Reports are kept for a while and written several at once, as each time wears the SD card a little
static char waiting[48000];
static volatile int waitingSize = 0;
static_assert(sizeof(waiting) > 2 * sizeof(text));

const char *waitingReports(int &size) {
    size = waitingSize;
    return waiting;
}

static void writeWaiting() {
    static bool started = false;
    if (!waitingSize) return;
    if (FILE *f = fopen(OWN_FILE("boot-watch.txt"), started || handover.visit > 1 ? "a" : "w")) {
        fwrite(waiting, 1, waitingSize, f);
        fclose(f);
    }
    waitingSize = 0;
    started = true;
}

static void report(bool stuck) {
    static Growth drawn;
    OSSuspendThread(gameThread);
    lookAtGame();
    OSResumeThread(gameThread);
    const uint32_t pictures = drawn.since(graphicsFrames);
    length = 0;
    addGameThread(stuck);
    addDrawing(pictures);
    addSound();
    addSpeed(pictures);
    for (int i = 0; i < 4; i++)
        if (gbaPorts >> i & 1) addGba(i);
    addWaiting(pictures);
    addMemory();
    addMovies();
    addControllers();
    addAllThreads();
    length = std::min(length, (int)sizeof(text) - 1); // It counts what didn't fit too
    text[length++] = '\n';
    if (waitingSize + length > (int)sizeof(waiting)) writeWaiting();
    memcpy(waiting + waitingSize, text, length);
    waitingSize = waitingSize + length;
}

static void reportBlackScreens() {
#ifdef GAME_NAVI
    return;
#endif
    for (int i = 0; i < 4; i++) {
        const char *about = gbaBlack(i);
        if (!about) continue;
        FILE *f = fopen(OWN_FILE("black-screens.txt"), "a");
        if (!f) continue;
        fprintf(f, "At frame %u, %u pictures: %s  the game's record of it:", (unsigned)videoFrames, (unsigned)graphicsFrames, about);
        const uint32_t *record = (const uint32_t *)gameAddress(at::gbaChannels + i * 0xE0);
        for (int k = 0; k < 0xE0 / 4; k++) fprintf(f, " %08X", (unsigned)record[k]);
        fprintf(f, "\n");
        fclose(f);
    }
}

#ifdef GAME_NAVI
static volatile bool slowNow = false; // Pictures were left out in the last second. The profile is of such seconds only

static void noteSecond() {
    // One line a second, as the reports' averages hide the slow moments
    static Growth steps, pictures, left, work, wait, room, chip, chipped, asked, sent, fresh, uploads, late, lateTime, idle, reads, gba, mix;
    static OSTime then = OSGetTime();
    const float seconds = std::max(0.1f, OSTicksToMilliseconds(OSGetTime() - then) / 1000.0f);
    then = OSGetTime();
    const DrawStats now = drawStats;
    const auto ms = [&](Growth &g, uint32_t value) { return g.since(value) / 1000.0f / seconds; }; // In each second
    if (waitingSize + 300 > (int)sizeof(waiting)) return;
    char *to = waiting + waitingSize;
    const uint32_t leftOut = left.since(skippedPictures);
    int n = snprintf(to, 300, "SECOND at %u%s: game %.0f, pictures %.0f, left out %u | of 1000 ms: drawing %.0f, chip wait %.0f, TV wait %.0f, idle %.0f, late %.0f in %u",
        (unsigned)graphicsFrames, menuOpen() ? " MENU" : "", steps.since(videoFrames) / seconds, pictures.since(graphicsFrames) / seconds,
        (unsigned)leftOut, ms(work, now.cpuMicroseconds), ms(wait, now.waitMicroseconds - now.roomMicroseconds),
        ms(room, now.roomMicroseconds), OSTicksToMicroseconds(idle.since(idleTicks)) / 1000.0f / seconds, ms(lateTime, heldMicroseconds),
        (unsigned)late.since(heldFrames));
    n = std::min(n, 299);
    n += snprintf(to + n, 300 - n, " | chip %.1f, draws %u of %u, new %u, textures %u, reads %u, GBA %.0f, sound %.0f\n",
        chip.since(now.chipMicroseconds) / 1000.0f / atLeast1(chipped.since(now.chipPictures)), (unsigned)sent.since(now.draws),
        (unsigned)asked.since(now.asked), (unsigned)fresh.since(now.converted), (unsigned)uploads.since(now.uploads), (unsigned)reads.since(discReads),
        ms(gba, gbaStats(0).busyMicroseconds), ms(mix, soundStats.mixMicroseconds));
    waitingSize = waitingSize + std::min(n, 299);
    slowNow = graphicsFrames > 1500 && !menuOpen() && leftOut >= 8;
}
#endif

static void lookAndWrite(int i, bool stuck, int stuckFor) {
    reportBlackScreens();
    if (!ProcUIInForeground() || menuOpen()) return; // The game stands still
    const bool now = i < 4 || (stuck && stuckFor <= 4);
    if (now || i % 8 == 0) report(stuck);
#ifdef GAME_NAVI
    if (i % 8 == 0) writeWaiting(); // While it's being tested
#endif
    if (now || i % 64 == 0) writeWaiting();
}

#ifdef GAME_NAVI
static void noteAway() {
    char step[120];
    const OSContext &c = gameThread->context;
    snprintf(step, sizeof(step), "  HOME: still there after 4 s; the game's thread: state %d at %08x from %08x, foreground %d", (int)gameThread->state,
        (unsigned)c.srr0, (unsigned)c.lr, (int)ProcUIInForeground());
    noteStep(step);
}
#endif

static int watch(int, void *) {
    // Every 2 seconds at the start and when the game gets stuck, then every 16, of which 8 are written at once
    uint32_t last = 0;
    int stuckFor = 0;
    [[maybe_unused]] int away = 0;
    for (int i = 0; !stopping; i++) {
        for (int k = 0; k < 20 && !stopping; k++) {
            OSSleepTicks(OSMillisecondsToTicks(100));
#ifdef GAME_NAVI
            if (k % 10 == 9 && ProcUIInForeground()) noteSecond();
#endif
        }
        if (stopping) break;
        const uint32_t frames = videoFrames;
        const bool stuck = frames == last && !menuOpen();
        stuckFor = stuck ? stuckFor + 1 : 0;
        last = frames;
        if (!i) noteStep("8 watching");
        if (!beginWork()) { // The HOME menu is open, or opening
#ifdef GAME_NAVI
            if (++away == 3) noteAway(); // In case it froze there. While it's being tested
#endif
            continue;
        }
        away = 0;
        lookAndWrite(i, stuck, stuckFor);
        endWork();
    }
    writeWaiting();
    return 0;
}

// --- Where the game's time goes ---

// An alarm on the game's core interrupts it about once a millisecond and gets to see what it was doing. (Suspending the game's
// thread from another core that often made other threads miss their own alarms, and only ever showed the system's code)
static const int SAMPLES = 8000;
static uint32_t samples[SAMPLES][3]; // Where it was, and the two functions it was called from
static volatile int taken = 0;
static uint32_t firstStep = 0, lastStep = 0;
static OSAlarm sampler;
static bool alarmSet = false;

static void takeSample(OSAlarm *alarm, OSContext *c) {
    if (graphicsFrames < test.profileFrom || !c) return;
    if (taken >= SAMPLES || stopping) {
        OSCancelAlarm(alarm);
        return;
    }
#ifdef GAME_NAVI
    if (!slowNow) return;
#endif
    uint32_t *to = samples[taken], sp = c->gpr[1];
    if (!taken) firstStep = graphicsFrames;
    lastStep = graphicsFrames;
    to[0] = c->srr0;
    to[1] = c->lr;
    to[2] = 0;
    if (!(sp & 3) && OSIsAddressValid(sp)) {
        sp = *(uint32_t *)sp;
        if (!(sp & 3) && OSIsAddressValid(sp)) to[2] = ((uint32_t *)sp)[1];
    }
    taken = taken + 1;
}

static void sampleFromOutside() {
    // For tests in Cemu, whose alarms don't tell what they interrupted. Not on a console: see above
    while (graphicsFrames < test.profileFrom && !stopping) OSSleepTicks(OSMillisecondsToTicks(5));
    firstStep = graphicsFrames;
    for (OSTime from = OSGetTime(); taken < SAMPLES && !stopping && OSGetTime() - from < (OSTime)OSSecondsToTicks(12); taken = taken + 1) {
        OSSuspendThread(gameThread);
        samples[taken][0] = gameThread->context.srr0;
        samples[taken][1] = gameThread->context.lr;
        OSResumeThread(gameThread);
        OSSleepTicks(OSMicrosecondsToTicks(700 + taken * 37 % 600)); // Uneven, so as not to follow the frames
    }
    lastStep = graphicsFrames;
}

static int profile(int outside, void *) {
    if (outside) sampleFromOutside();
    while (!outside && taken < SAMPLES && !stopping) OSSleepTicks(OSMillisecondsToTicks(20));
    if (!taken) return 0;
    while (!beginWork(stopping)) OSSleepTicks(OSMillisecondsToTicks(20));
    FILE *f = fopen(OWN_FILE("profile.txt"), "w");
    if (!f) return endWork(), 0;
    fprintf(f, "%d samples in %d frames; tick is at %08x\n", taken, int(lastStep - firstStep), (unsigned)(uint32_t)&tick);
    for (int i = 0; i < taken; i++)
        fprintf(f, "%08x %08x %08x\n", (unsigned)samples[i][0], (unsigned)samples[i][1], (unsigned)samples[i][2]);
    fclose(f);
    note("Profile saved");
    endWork();
    return 0;
}

static OSThread *startThread(OSThreadEntryPointFn what, uint32_t stack, int priority, OSThreadAttributes core, int value = 0) {
    OSThread *t = (OSThread *)memalign(16, sizeof(OSThread));
    memset(t, 0, sizeof(OSThread));
    OSCreateThread(t, what, value, nullptr, (uint8_t *)memalign(16, stack) + stack, stack, priority, core);
    OSResumeThread(t);
    return t;
}

static OSThread *profiler;

void startReports() {
    gameThread = OSGetCurrentThread();
    watcher = startThread(watch, 0x10000, 10, OS_THREAD_ATTRIB_AFFINITY_CPU2);
    if (test.profileFrom != ~0u) profiler = startThread(profile, 0x8000, 5, OS_THREAD_ATTRIB_AFFINITY_CPU0, 1);
}
void startProfile() {
    // From just after the picture is saved. Only once
    if (profiler) return;
    test.profileFrom = graphicsFrames + 5;
    // On the game's own thread, as an alarm goes off on the core that sets it
    OSCreateAlarm(&sampler);
    alarmSet = true;
    OSSetPeriodicAlarm(&sampler, OSGetTime() + OSMillisecondsToTicks(1), OSMicrosecondsToTicks(970), takeSample);
    profiler = startThread(profile, 0x8000, 24, OS_THREAD_ATTRIB_AFFINITY_CPU0);
}
void stopReports() {
    stopping = true;
    if (alarmSet) OSCancelAlarm(&sampler);
    waitForEnd(watcher, "the reports"); // It may be writing
    waitForEnd(profiler, "the profile");
}
