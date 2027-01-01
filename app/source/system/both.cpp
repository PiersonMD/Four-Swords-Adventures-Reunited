// The app with both games: runs one, and when it asks for the other as on a GameCube, puts it away and starts that.
//
// A part begins as the console loaded it: its variables are copied before its first run and put back before the next one, and then what C++
// has to set up runs again. Nothing of a part may still be known to the system by then; its stop functions see to that
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <malloc.h>
#include <iterator>
#include <new>
#include <coreinit/exit.h>
#include <coreinit/spinlock.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memheap.h>
#include <proc_ui/procui.h>
#include <whb/proc.h>
#include <whb/sdcard.h>
#include "both.h"
#include "folder.h"
#include "log.h"

struct Part {
    int (*play)(Handover *);
    uint8_t *data, *dataEnd, *bss, *bssEnd;
    void (**setUp)(), (**setUpEnd)();
};
extern "C" const Part mainPart, naviPart; // From part.py

// --- What a part allocates, to give back all of it once it's put away. Its own code never had to: closing the app does that ---

static const uint32_t MOST = 1 << 17; // Far more than a part has at once. What doesn't fit stays in use
static void *taken[MOST]; // By a mix of its address, or in the next free place after that
static uint32_t takenCount = 0;
static OSSpinLock takenLock;

static uint32_t placeFor(const void *p) { return (uint32_t(p) >> 4) * 0x9E3779B1 >> 15; }
static uint32_t find(const void *p) {
    uint32_t i = placeFor(p);
    while (taken[i] && taken[i] != p) i = (i + 1) % MOST;
    return i;
}

struct Locked {
    Locked() { OSUninterruptibleSpinLock_Acquire(&takenLock); }
    ~Locked() { OSUninterruptibleSpinLock_Release(&takenLock); }
};

static void *take(void *p) {
    if (!p) return p;
    Locked locked;
    if (takenCount < MOST / 2) {
        void *&place = taken[find(p)];
        if (!place) takenCount++;
        place = p;
    }
    return p;
}

static void forget(const void *p) {
    Locked locked;
    uint32_t gap = find(p);
    if (!p || !taken[gap]) return;
    takenCount--;
    for (uint32_t i = (gap + 1) % MOST; taken[i]; i = (i + 1) % MOST) { // Those after it may have to move up
        if ((i - placeFor(taken[i])) % MOST < (i - gap) % MOST) continue;
        taken[gap] = taken[i];
        gap = i;
    }
    taken[gap] = nullptr;
}

// Its threads have ended by then, but the system keeps those in its list until they're joined or detached. Their memory can't go before that
static OSThread *threads[64];
static int threadCount = 0;

extern "C" BOOL partCreateThread(OSThread *thread, OSThreadEntryPointFn entry, int32_t count, char *arguments, void *stack, uint32_t size,
    int32_t priority, OSThreadAttributes attributes) {
    if (threadCount < 64) threads[threadCount++] = thread;
    return OSCreateThread(thread, entry, count, arguments, stack, size, priority, attributes);
}

static bool endThreads() { // Returns if all have ended
    bool all = threadCount < 64;
    for (int i = 0; i < threadCount; i++) {
        OSThread *t = threads[i];
        for (int wait = 0; wait < 100 && t->state != OS_THREAD_STATE_NONE && t->state != OS_THREAD_STATE_MORIBUND; wait++) OSSleepTicks(OSMillisecondsToTicks(5));
        if (t->state == OS_THREAD_STATE_MORIBUND) OSDetachThread(t);
        else if (t->state != OS_THREAD_STATE_NONE) all = false;
    }
    threadCount = 0;
    return all;
}

// The disc images stay open while a game runs. The system only allows so many open files
static FILE *files[32];
static OSSpinLock filesLock;

static bool swapFile(FILE *from, FILE *to) {
    OSUninterruptibleSpinLock_Acquire(&filesLock);
    FILE **const f = std::find(files, std::end(files), from);
    const bool found = f != std::end(files);
    if (found) *f = to;
    OSUninterruptibleSpinLock_Release(&filesLock);
    return found;
}

extern "C" FILE *partOpen(const char *path, const char *how) {
    FILE *f = fopen(path, how);
    if (f) swapFile(nullptr, f);
    return f;
}
extern "C" int partClose(FILE *f) {
    swapFile(f, nullptr);
    return fclose(f);
}

static void giveBack() {
    for (FILE *&f : files)
        if (f) fclose(f), f = nullptr;
    for (uint32_t i = 0; i < MOST; i++) {
        void *p = taken[i];
        taken[i] = nullptr;
        if (p) MEMFreeToDefaultHeap(p);
    }
    takenCount = 0;
}

extern "C" {
void *partMalloc(size_t size) { return take(malloc(size)); }
void *partCalloc(size_t count, size_t size) { return take(calloc(count, size)); }
void *partMemalign(size_t alignment, size_t size) { return take(memalign(alignment, size)); }
void *partNew(size_t size) { return take(operator new(size)); }
void *partNewArray(size_t size) { return partNew(size); }
void *partNewAligned(size_t size, std::align_val_t alignment) { return take(operator new(size, alignment)); }
static void *allocate(uint32_t size, int alignment) { return take(MEMAllocFromDefaultHeapEx(size, alignment)); }
MEMAllocFromDefaultHeapExFn partAllocate = allocate; // This one is a variable in the system too

// Whoever frees something, also the C++ library. (Not one level deeper, _free_r: naming that links another kind of memory management)
void __real_free(void *);
void __wrap_free(void *p) {
    if (takenCount && p) forget(p);
    __real_free(p);
}
}

static int play(const Part &part, uint8_t *&fresh, Handover &handover) {
    const size_t size = part.dataEnd - part.data;
    if (!fresh) {
        fresh = (uint8_t *)malloc(size);
        if (!fresh) return int(Next::CLOSE);
        memcpy(fresh, part.data, size);
    }
    else {
        memcpy(part.data, fresh, size);
        memset(part.bss, 0, part.bssEnd - part.bss);
    }
    for (auto f = part.setUp; f < part.setUpEnd; f++)
        if (*f && uint32_t(*f) != ~0u) (*f)();
    return part.play(&handover);
}

// The parts' variables come and go, so the C library may not remember to tidy them up at the end
// (devkitPPC's C++ asks for it by both names. Until 2026-12-31 only one led here, so the end of the app freed what a part had given back
// long before, and the console never came back to its menu)
extern "C" int notAtExit(void (*)(void *), void *, void *) { return 0; }
extern "C" int notAtExitEither(void (*)()) { return 0; }

// --- Closing. On 2026-12-31 a console stayed on the loading screen of its menu, after the last game had closed all of its own things ---

static OSThread closingWatch;
alignas(16) static uint8_t closingStack[0x4000];
static OSThread *mainThread;
static const char *volatile closingStep = "";

static void noteClosing(const char *step, const OSThread *t = nullptr) {
    closingStep = step;
    FILE *f = fopen(APP_FOLDER "closing.txt", "a");
    if (!f) return;
    fprintf(f, "%s", step);
    if (t) {
        fprintf(f, ": state %d at %08x from %08x, main at %08x\ncalls:", int(t->state), unsigned(t->context.srr0), unsigned(t->context.lr), unsigned(uintptr_t(mainPart.play)));
        const uint32_t *sp = (const uint32_t *)t->context.gpr[1];
        for (int i = 0; i < 16 && sp > (uint32_t *)t->stackEnd && sp < (uint32_t *)t->stackStart; i++) {
            sp = (const uint32_t *)*sp;
            if (sp > (uint32_t *)t->stackEnd && sp < (uint32_t *)t->stackStart) fprintf(f, " %08x", unsigned(sp[1]));
        }
    }
    fprintf(f, "\n");
    fclose(f);
}

// Runs after main, once nothing of the games' is tidied up anymore. Without this note in the file, the end hangs before it
__attribute__((destructor)) static void noteTidied() { noteClosing("tidied up"); }

static int watchClosing(int, void *) {
    // Closing takes far less than this. After it, note where it hangs and end the app without the rest
    OSSleepTicks(OSSecondsToTicks(5));
    static char step[80];
    snprintf(step, sizeof(step), "HANGS after \"%s\"", closingStep);
    noteClosing(step, mainThread);
    _Exit(0);
    return 0;
}

static OSThread lastResort;
alignas(16) static uint8_t lastStack[0x1000];
static int endAnyway(int, void *) {
    // The other one needs memory and the card for its note. If those are what hangs, this still ends the app
    OSSleepTicks(OSSecondsToTicks(8));
    _Exit(0);
    return 0;
}

static void startClosing() {
    remove(APP_FOLDER "closing.txt");
    mainThread = OSGetCurrentThread();
    if (OSCreateThread(&closingWatch, watchClosing, 0, nullptr, closingStack + sizeof(closingStack), sizeof(closingStack), 2, OS_THREAD_ATTRIB_AFFINITY_CPU0))
        OSResumeThread(&closingWatch);
    if (OSCreateThread(&lastResort, endAnyway, 0, nullptr, lastStack + sizeof(lastStack), sizeof(lastStack), 1, OS_THREAD_ATTRIB_AFFINITY_CPU2))
        OSResumeThread(&lastResort);
}

int main(int, char **) {
    WHBMountSdCard();
    WHBProcInit();
    Handover handover = {};
    uint8_t *fresh[2] = {};
    int visits[2] = {};
    bool navi = false;
    while (true) {
        handover.visit = ++visits[navi];
        const Next next = Next(play(navi ? naviPart : mainPart, fresh[navi], handover));
        if (next == Next::CLOSE) {
            startClosing();
            noteClosing(endThreads() ? "threads ended" : "a thread DIDN'T END");
            break;
        }
        if (!endThreads()) break; // One hangs, and its memory can't be used again. Closing the app is all that's safe
        giveBack();
        ProcUIClearCallbacks(); // They belong to the part that's gone
        if (next == Next::OTHER) navi = !navi;
    }
    WHBUnmountSdCard();
    noteClosing("card let go");
    WHBProcShutdown();
    noteClosing("leaving");
    return 0;
}
