#include "movies.h"
#include "game-names.h"
#include "movie.h"
#include "system.h"
#include "test-script.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <malloc.h>
#include <coreinit/semaphore.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>

uint32_t moviePictures = 0, movieMicroseconds = 0;
static MovieDecoder decoder;

extern "C" uint32_t game_OSDisableInterrupts();
extern "C" uint32_t game_OSRestoreInterrupts(uint32_t on);

struct Picture {
    const uint8_t *in;
    uint8_t *to[3];
    int problem;
}; // Brightness, then two of color, each a quarter as big
static int dotsOf(int plane) { return decoder.width * decoder.height / (plane ? 4 : 1); }

// Decoding takes half a video frame, and the preview movies have a picture in every one. So a thread on core 2 does it, while the
// game's movie player sleeps and the rest of the game goes on
static Picture job;
static bool busy = false; // Only the game's thread looks at this
static std::atomic<bool> done{ false }, closing{ false };
static OSSemaphore wake;
static OSThread *worker = nullptr;
static uint32_t sleepers[2]; // The game's list of threads that wait for a picture

static int workerLoop(int, void *) {
    while (true) {
        OSWaitSemaphore(&wake);
        if (closing) return 0;
        const OSTime from = OSGetTime();
        job.problem = decoder.decode(job.in, job.to[0], job.to[1], job.to[2]);
        movieMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
        moviePictures++;
        done = true;
    }
}

void startMovies() {
    static const int STACK = 0x10000;
    OSInitSemaphore(&wake, 0);
    worker = (OSThread *)memalign(16, sizeof(OSThread));
    memset(worker, 0, sizeof(OSThread));
    // The GBAs on that core go first
    OSCreateThread(worker, workerLoop, 0, nullptr, (uint8_t *)memalign(16, STACK) + STACK, STACK, 18, OS_THREAD_ATTRIB_AFFINITY_CPU2);
    OSResumeThread(worker);
}
void stopMovies() {
    if (!worker) return;
    closing = true;
    OSSignalSemaphore(&wake);
    waitForEnd(worker, "the movies");
}

bool movieDecoded() { return done.exchange(false); }
void wakeMovie() {
    busy = false;
    game(at::OSWakeupThread, sleepers);
}

static int decode(const Picture &p) {
    // As any wait in the game: with interrupts off until its thread sleeps, so that it can't miss being woken
    const uint32_t before = game_OSDisableInterrupts();
    while (busy) game(at::OSSleepThread, sleepers);
    busy = true;
    job = p;
    onOurStack(OSSignalSemaphore, &wake);
    while (busy) game(at::OSSleepThread, sleepers);
    const int problem = job.problem;
    if (!problem)
        for (int i = 0; i < 3; i++) memoryWritten(p.to[i], dotsOf(i));
    game_OSRestoreInterrupts(before);
    return problem;
}

extern "C" void oldStop(); // In switch.s, also the next
extern "C" int oldMovie(const uint8_t *in, uint8_t *y, uint8_t *u, uint8_t *v, void *work);

static void compare(Picture *theirs) {
    // For tests: decodes the picture with ours too, and logs how much it differs from the game's
    static uint8_t *own[3];
    static uint32_t pictures = 0, dots = 0, unlike = 0;
    static int worst = 0;
    static OSTime time = 0;
    for (auto &o : own)
        if (!o) o = (uint8_t *)memalign(64, 640 * 480);
    OSTime from = OSGetTime();
    int problem = decoder.decode(theirs->in, own[0], own[1], own[2]);
    time += OSGetTime() - from;
    if (problem || theirs->problem) {
        note("Movie problem: ours %d, the game's %d", problem, theirs->problem);
        return;
    }
    for (int plane = 0; plane < 3; plane++)
        for (int i = 0; i < dotsOf(plane); i++) {
            int difference = abs(own[plane][i] - theirs->to[plane][i]);
            dots++;
            unlike += difference > 2;
            worst = std::max(worst, difference);
        }
    if (++pictures % 60) return;
    note("Movies: ours %u us, the game's %u us a picture; %u of %u dots differ by more than 2, at most %d",
        (unsigned)(OSTicksToMicroseconds(time) / 60), (unsigned)(movieMicroseconds / moviePictures), (unsigned)unlike, (unsigned)dots,
        worst);
    time = 0;
    moviePictures = movieMicroseconds = dots = unlike = worst = 0;
}

static int decodeOld(Picture *p, void *work) {
    uint64_t from = gameTime();
    p->problem = oldMovie(p->in, p->to[0], p->to[1], p->to[2], work);
    moviePictures++;
    movieMicroseconds += (gameTime() - from) * 1000 / MILLISECOND;
    onOurStack(compare, p);
    return p->problem;
}

extern "C" {
// The game's THPVideoDecode, with its numbers for problems
int game_fn_8042DA54(const uint8_t *in, uint8_t *y, uint8_t *u, uint8_t *v, void *work) {
    if (!in) return 25;
    if (!y || !u || !v) return 27;
    Picture p = { in, { y, u, v }, 0 };
    if (test.oldMovies) return decodeOld(&p, work);
    return decode(p);
}
void game_fn_804283D4() {
    // Ends a movie, and gives its memory back. The game leaves out its threads if the first picture isn't there yet, as when someone
    // goes on right after the menu began to show one. They'd run on in memory that has other things in it by then, and crash
    enum { OPEN = 0xA0, STATE = 0xA1 };
    uint8_t *const player = (uint8_t *)gameAddress(at::moviePlayer);
    if (player[OPEN] && !player[STATE] && gameWord(at::movieStep) == 1) {
        note("Ended a movie that was still starting");
        gameWord(at::movieCallback) = game(at::VISetPostRetraceCallback, 0); // It's put back as it is
        player[STATE] = 1;
    }
    oldStop();
}
uint32_t game_PPCMfhid2() { return test.noMovies ? 0 : 0x10000000; } // The locked cache is on: the movie player checks
}
