// The game's sound: its chip's mixing, and playing the result on the TV and the GamePad
#include <atomic>
#include <malloc.h>
#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/semaphore.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <sndcore2/core.h>
#include <sndcore2/device.h>
#include <sndcore2/voice.h>
#include "folder.h"
#include "handhelds.h"
#include "system.h"
#include "mixer.h"
#include "second-pad.h"
#include "sound.h"
#include <proc_ui/procui.h>
typedef uint32_t u32;

SoundStats soundStats;
uint32_t recordFrom = ~0u, recordSeconds = 0;
extern "C" uint8_t game_sda[];

// --- Mixing. The game sets up 64 voices, 16 at a time, for each of a frame's parts. On a GameCube a chip of its own mixes them while
// the game goes on, so here a thread beside the GBAs does. The game leaves those voices alone until it hears that the part is done ---

struct Group {
    u32 first, map; // Its first voice, and which of the 16 are in use
    int16_t *left, *right; // Where the part goes, once its last group is mixed
    int volume;
    bool starts, ends; // The part
};
static const u32 WAITING = 8; // More than the game ever hands over at once
static Group groups[WAITING];
static OSSemaphore wake;
static OSThread *worker = nullptr;
static std::atomic<bool> closing{ false };
static std::atomic<u32> partsMixed{ 0 };
static u32 partsAsked = 0, partsTold = 0; // The game handed over all of these, and knows that these are done
static Mixer mixer; // Only the thread uses it once the game runs

static void mix(const Group &g) {
    const OSTime from = OSGetTime();
    if (g.starts) mixer.start();
    for (int i = 0; i < 16; i++)
        if (g.map >> i & 1) mixer.voice(g.first + i), soundStats.voices++;
    mixer.volume = g.volume;
    if (g.ends) mixer.finish(g.left, g.right), soundStats.parts++;
    soundStats.mixMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
    if (g.ends) partsMixed++;
}

static int mixGroups(int, void *) {
    for (u32 next = 0;; next = (next + 1) % WAITING) {
        OSWaitSemaphore(&wake);
        if (closing) return 0;
        mix(groups[next]);
    }
}

static void startMixing() {
    static const int STACK = 0x10000;
    OSInitSemaphore(&wake, 0);
    worker = (OSThread *)memalign(16, sizeof(OSThread));
    memset(worker, 0, sizeof(OSThread));
    // On either core that isn't the game's, and before the GBAs, as it's short and the game waits for it
    OSCreateThread(worker, mixGroups, 0, nullptr, (uint8_t *)memalign(16, STACK) + STACK, STACK, 14,
        OS_THREAD_ATTRIB_AFFINITY_CPU0 | OS_THREAD_ATTRIB_AFFINITY_CPU2);
    OSResumeThread(worker);
}
static void stopMixing() {
    if (!worker) return;
    closing = true;
    OSSignalSemaphore(&wake);
    waitForEnd(worker, "the sound");
    worker = nullptr;
}

static void noteUnknown() {
    if (mixer.unknownSources) note("Sound: unknown sources %X", (unsigned)mixer.unknownSources), mixer.unknownSources = 0;
    if (mixer.unknownBuffers) note("Sound: unknown buffer %X", (unsigned)mixer.unknownBuffers), mixer.unknownBuffers = 0;
}

static int part = 0, parts = 0, group = 0; // What the game sets up now
static int16_t *lefts = nullptr, *rights = nullptr;
static int volume = 0x1000;

bool soundMixing() { return partsMixed != partsAsked; }
bool soundPartReady() { return partsTold != partsMixed; }
bool soundPartMixed(int &number) {
    if (!soundPartReady()) return false;
    partsTold++;
    number = part - 1;
    onOurStack(noteUnknown);
    return true;
}

static void handOver(u32 which, u32 map) {
    static u32 next = 0;
    groups[next] = { which * 16, map, lefts + part * Mixer::PART, rights + part * Mixer::PART, volume, !group, group == 3 };
    next = (next + 1) % WAITING;
    OSSignalSemaphore(&wake);
}

extern "C" {
void game_DsetupTable__FUlUlUlUlUl(u32, Mixer::Voice *voices, int16_t *tables, int16_t *coefficients, Mixer::Reverb *reverbs) {
    mixer.setUp(voices, tables, coefficients, reverbs); // Before the first voices, so the thread still rests
}
void game_DsyncFrame__FUlUlUl(u32 count, int16_t *left, int16_t *right) {
    parts = count & 0xFF;
    part = group = 0;
    lefts = left;
    rights = right;
    volume = *(uint16_t *)((uintptr_t)game_sda - 32736); // One of the game's small variables
}
void game_DSPReleaseHalt2__FUl(u32 which) {
    // The game has set up 16 more voices
    if (part >= parts || !mixer.voices) return;
    u32 map = 0;
    for (int i = 0; i < 16; i++)
        if (mixer.voices[(which & 3) * 16 + i].enabled) map |= 1 << i;
    if (group == 3) partsAsked++;
    onOurStack(handOver, which & 3, map);
    if (++group < 4) return;
    group = 0;
    part++;
}
int game_killActiveChannel__13JASDSPChannelFv() {
    // When one part of a frame takes much longer than others, the game thinks that its sound chip has too much to do and drops a note.
    // Here it only means that something else took long, and in a quiet tune each missing note is heard. So all of them go on
    soundStats.late++;
    return 0;
}
}

// --- Playing. Two of the console's voices, left and right, go round a ring of samples that's written ahead of them ---

static const int RING = 8192, TARGET = 1400; // Samples: 1400 is 44 ms
static int16_t *ring[2] = {};
static AXVoice *voices[2] = {};
static int writeAt = TARGET;
static bool playing = false, quiet = false;
static uint8_t *recorded = nullptr;
static u32 recordedSize = 0;

static void setState(AXVoiceState state) {
    for (AXVoice *v : voices)
        if (v) {
            AXVoiceBegin(v);
            AXSetVoiceState(v, state);
            AXVoiceEnd(v);
        }
}

static bool startVoice(int side) {
    ring[side] = (int16_t *)MEMAllocFromDefaultHeapEx(RING * 2, 64);
    if (!ring[side]) return false;
    memset(ring[side], 0, RING * 2);
    DCStoreRange(ring[side], RING * 2);
    AXVoice *v = voices[side] = AXAcquireVoice(31, nullptr, nullptr);
    if (!v) return false;
    AXVoiceBegin(v);
    AXSetVoiceType(v, 0);
    AXVoiceVeData volume = { 0x8000, 0 };
    AXSetVoiceVe(v, &volume);
    AXVoiceDeviceMixData mix[6] = {};
    mix[side].bus[0].volume = 0x8000;
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_TV, 0, mix);
    AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 0, mix);
    if (twoPads) AXSetVoiceDeviceMix(v, AX_DEVICE_TYPE_DRC, 1, mix);
    AXSetVoiceSrcType(v, AX_VOICE_SRC_TYPE_NONE);
    AXSetVoiceSrcRatio(v, 1);
    AXVoiceOffsets o = { AX_VOICE_FORMAT_LPCM16, AX_VOICE_LOOP_ENABLED, 0, RING - 1, 0, ring[side] };
    AXSetVoiceOffsets(v, &o);
    AXSetVoiceState(v, AX_VOICE_STATE_PLAYING);
    AXVoiceEnd(v);
    return true;
}

void quietSound(bool on) {
    if (on == quiet) return;
    quiet = on;
    if (playing) setState(on ? AX_VOICE_STATE_STOPPED : AX_VOICE_STATE_PLAYING);
}

bool startSound(uint8_t *aram) {
    if (!aram) return false;
    mixer.aram = aram;
    startMixing();
    AXInitParams how = {};
    how.renderer = AX_INIT_RENDERER_32KHZ;
    AXInitWithParams(&how);
    if (!startVoice(0) || !startVoice(1)) return false;
    // Quiet under the HOME menu, or the last moment would repeat
    ProcUIRegisterCallback(
        PROCUI_CALLBACK_RELEASE,
        [](void *) -> uint32_t {
            if (playing) setState(AX_VOICE_STATE_STOPPED);
            return 0;
        },
        nullptr, 50);
    ProcUIRegisterCallback(
        PROCUI_CALLBACK_ACQUIRE,
        [](void *) -> uint32_t {
            if (playing && !quiet) setState(AX_VOICE_STATE_PLAYING);
            return 0;
        },
        nullptr, 200);
    playing = true;
    if (recordSeconds) recorded = (uint8_t *)malloc(recordSeconds * 32000 * 4);
    return true;
}

static void saveRecording() {
    FILE *f = fopen(APP_FOLDER "sound.wav", "wb");
    if (!f) return;
    auto le = [](u32 v) { return __builtin_bswap32(v); };
    const u32 head[11] = { 0x52494646, le(36 + recordedSize), 0x57415645, 0x666D7420, le(16), 0x01000200, le(32000), le(128000), 0x04001000,
        0x64617461, le(recordedSize) };
    fwrite(head, 1, sizeof(head), f);
    fwrite(recorded, 1, recordedSize, f);
    fclose(f);
    note("Sound saved");
}

static void record(const int16_t *samples, int count) {
    if (!recorded || graphicsFrames < recordFrom) return;
    const u32 whole = recordSeconds * 128000;
    for (int i = 0; i < count && recordedSize < whole; i++, recordedSize += 4) {
        uint16_t *to = (uint16_t *)(recorded + recordedSize);
        to[0] = __builtin_bswap16(samples[i * 2 + 1]);
        to[1] = __builtin_bswap16(samples[i * 2]);
    }
    if (recordedSize < whole) return;
    saveRecording();
    free(recorded);
    recorded = nullptr;
}

int playSound(const int16_t *samples, int count) {
    record(samples, count);
    if (!playing || quiet) return 0;
    musicToHandhelds(samples, count);
    AXVoiceOffsets at;
    AXGetVoiceOffsets(voices[0], &at);
    int waiting = (writeAt - int(at.currentOffset) + RING) % RING;
    if (waiting < 96 || waiting > RING - 2048) { // It ran dry
        writeAt = (at.currentOffset + TARGET) % RING;
        waiting = TARGET;
        soundStats.gaps++;
    }
    const int first = writeAt;
    for (int i = 0; i < count; i++) {
        ring[0][writeAt] = samples[i * 2 + 1];
        ring[1][writeAt] = samples[i * 2];
        writeAt = (writeAt + 1) % RING;
    }
    for (int16_t *r : ring) {
        if (writeAt > first) DCStoreRange(r + first, (writeAt - first) * 2);
        else {
            DCStoreRange(r + first, (RING - first) * 2);
            DCStoreRange(r, writeAt * 2);
        }
    }
    return waiting - TARGET;
}

void stopSound() {
    stopMixing();
    if (!playing) return;
    playing = false;
    setState(AX_VOICE_STATE_STOPPED);
    for (AXVoice *v : voices)
        if (v) AXFreeVoice(v);
    AXQuit();
}
