// If the app crashes on the console, writes where to crash.txt on the card and shows it, as the console itself only freezes
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <malloc.h>
#include <unistd.h>
#include <coreinit/cache.h>
#include <coreinit/context.h>
#include <coreinit/core.h>
#include <coreinit/debug.h>
#include <coreinit/exception.h>
#include <coreinit/memorymap.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include "folder.h"
#include "crash.h"
#include "log.h"
#include "report.h"
#include "system.h"

Trail trail;
static OSContext seen;
static volatile int kind = -1, core = 0;
static uint32_t faultData, faultWhy;
static OSThread *reporter;
static volatile bool leaving = false;
static uint32_t stackTop, stackBottom;

static BOOL caught(int type, OSContext *context) {
    if (kind < 0) {
        seen = *context;
        core = OSGetCoreId();
        faultData = context->dar;
        faultWhy = context->dsisr;
        OSMemoryBarrier();
        kind = type;
    }
    // Stay out of the way without going on: sleep for good in a loop of our own
    context->srr0 = (uint32_t)+[]() {
        while (true) OSSleepTicks(OSMillisecondsToTicks(100));
    };
    context->gpr[1] = (uint32_t)memorySpare();
    return TRUE;
}
static uint8_t spare[4][0x4000] __attribute__((aligned(16)));
static int spares = 0;
void *memorySpare() { return spare[spares++ & 3] + 0x4000 - 64; }

uint32_t stackUsed() {
    uint32_t *p = (uint32_t *)stackBottom;
    while ((uint32_t)p < stackTop && *p == 0x57ACC57A) p++;
    return stackTop - (uint32_t)p;
}

static char text[6000];
static int length;
static OSThread *game_, *writer;

static int writeReport(int, void *) {
    if (!length) return 0; // Nothing crashed: stopWatching only wants this thread to end
    // Without a FILE, as that needs the memory list, which may be what broke
    int f = open(OWN_FILE("crash.txt"), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (f >= 0) {
        write(f, text, length);
        close(f);
    }
    int size;
    const char *reports = waitingReports(size);
    if (size && (f = open(OWN_FILE("boot-watch.txt"), O_WRONLY | O_CREAT | O_APPEND, 0666)) >= 0) {
        write(f, reports, size);
        close(f);
    }
    return 0;
}
static OSThread *start(OSThreadEntryPointFn what) {
    OSThread *t = (OSThread *)memalign(16, sizeof(OSThread));
    memset(t, 0, sizeof(OSThread));
    OSCreateThread(t, what, 0, nullptr, (uint8_t *)memalign(16, 0x10000) + 0x10000, 0x10000, 2, OS_THREAD_ATTRIB_AFFINITY_CPU0);
    return t;
}

static int report(int, void *) {
    // A hang counts too, but only at the start: later on, the HOME menu stops the frames as well
    snprintf(text, sizeof(text), "%.2f", 1.5); // The first one in a thread allocates memory, so not after a crash
    uint32_t frames = videoFrames;
    for (int still = 0; kind < 0 && !leaving; still++) {
        OSSleepTicks(OSMillisecondsToTicks(50));
        if (frames != videoFrames || frames > 300) frames = videoFrames, still = 0;
        if (still == 400) { // 20 seconds
            OSSuspendThread(game_);
            seen = game_->context;
            core = 1;
            faultData = game_->state;
            faultWhy = 0;
            kind = 7;
        }
    }
    if (kind < 0) return 0;
    static const char *const names[] = { "reset", "machine check", "bad memory address", "bad code address", "interrupt",
        "badly aligned address", "forbidden instruction", "no frames for 20 seconds" };
    int n = snprintf(text, sizeof(text), "CRASH: %s, core %d\nat %08x (game %08x) from %08x (game %08x)\naddress %08x, reason %08x %08x\n",
        kind < 8 ? names[kind] : "?", core, (unsigned)seen.srr0, (unsigned)oldAddress(seen.srr0), (unsigned)seen.lr,
        (unsigned)oldAddress(seen.lr), (unsigned)faultData, (unsigned)faultWhy, (unsigned)seen.srr1);
    if (OSIsAddressValid(seen.srr0)) n += snprintf(text + n, sizeof(text) - n, "instruction %08x\n", (unsigned)*(uint32_t *)seen.srr0);
    n += snprintf(
        text + n, sizeof(text) - n, "stack %08x..%08x, used %u\n", (unsigned)stackBottom, (unsigned)stackTop, (unsigned)stackUsed());
    for (int i = 0; i < 32; i++) n += snprintf(text + n, sizeof(text) - n, "%08x%c", (unsigned)seen.gpr[i], i % 8 == 7 ? '\n' : ' ');
    uint32_t sp = seen.gpr[1];
    n += snprintf(text + n, sizeof(text) - n, "video frames %u, calls:", (unsigned)videoFrames);
    for (int i = 0; i < 20 && !(sp & 3) && OSIsAddressValid(sp); i++) {
        sp = *(uint32_t *)sp;
        if ((sp & 3) || !OSIsAddressValid(sp)) break;
        uint32_t a = ((uint32_t *)sp)[1];
        n += snprintf(text + n, sizeof(text) - n, " %08x", (unsigned)(oldAddress(a) ? oldAddress(a) : a));
    }
    n += snprintf(text + n, sizeof(text) - n, "\ntrail:");
    for (uint32_t i = 0; i < Trail::SIZE; i++) {
        auto &t = trail.at[(trail.next + i) % Trail::SIZE];
        if (t.what) n += snprintf(text + n, sizeof(text) - n, " %c%x", t.what, (unsigned)t.value);
    }
    n += snprintf(text + n, sizeof(text) - n, "\n");
    length = n;
    OSReport("%s", text);
    // Writing can hang as well, if the game stopped while it used the card, so the screen doesn't wait long for it
    OSResumeThread(writer);
    OSSleepTicks(OSSecondsToTicks(3));
    static char shown[1100];
    memcpy(shown, text, sizeof(shown) - 1);
    OSFatal(shown);
    return 0;
}

void watchForCrashes() {
    remove(OWN_FILE("crash.txt"));
    OSThread *me = OSGetCurrentThread();
    stackTop = (uint32_t)me->stackStart;
    stackBottom = (uint32_t)me->stackEnd;
    uint32_t sp;
    asm volatile("mr %0,1" : "=r"(sp));
    for (uint32_t *p = (uint32_t *)(stackBottom + 16); (uint32_t)p < sp - 512; p++) *p = 0x57ACC57A;
    stackBottom += 16;
    game_ = me;
    writer = start(writeReport);
    reporter = start(report);
    OSResumeThread(reporter);
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_DSI, [](OSContext *c) { return caught(2, c); });
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_ISI, [](OSContext *c) { return caught(3, c); });
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_ALIGNMENT, [](OSContext *c) { return caught(5, c); });
    OSSetExceptionCallbackEx(OS_EXCEPTION_MODE_GLOBAL_ALL_CORES, OS_EXCEPTION_TYPE_PROGRAM, [](OSContext *c) { return caught(6, c); });
}
void stopWatching() {
    leaving = true;
    if (kind >= 0) {
        char step[100];
        snprintf(
            step, sizeof(step), "  a crash was seen: %d on core %d at %08x from %08x", kind, core, (unsigned)seen.srr0, (unsigned)seen.lr);
        noteStep(step);
    }
    waitForEnd(reporter, "the crash watcher");
#ifdef PART // The other game goes on after this one, so nothing may stay behind
    if (kind < 0) {
        OSResumeThread(writer);
        waitForEnd(writer, "the crash writer");
    }
#endif
}
