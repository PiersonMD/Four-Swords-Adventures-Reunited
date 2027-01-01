// Navi Trackers has the sound library MusyX, with a program (Nintendo's AX) for the sound chip that the main game doesn't use.
// This stands in for the chip: it takes the library's messages and answers them as that program does
#include <cstring>
#include <coreinit/time.h>
#include "ax-mixer.h"
#include "game-names.h"
#include "sound.h"
#include "sound-chip.h"
#include "system.h"

enum : uint32_t { AWAKE = 0x8071FEED, STARTED = 0xDCD10000, RESUMED = 0xDCD10001, WAITS = 0xDCD10002 };
static uint32_t waiting[8], first = 0, count = 0; // What the chip has to say
static bool program = false, listNext = false;

static void say(uint32_t message, bool interrupts) {
    if (count < 8) waiting[(first + count++) & 7] = message;
    if (interrupts) raiseInterrupt(SOUND_CHIP);
}

static AxMixer mixer;

static void playList(const uint16_t *list) {
    const OSTime from = OSGetTime();
    const uint32_t before = mixer.voicesMixed;
    mixer.run(list);
    soundStats.parts++;
    soundStats.voices += mixer.voicesMixed - before;
    soundStats.mixMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
    if (mixer.unknownCommand) note("Sound: unknown command %X", (unsigned)mixer.unknownCommand & 0xFFFF), mixer.unknownCommand = 0;
    if (mixer.unknownFormat) note("Sound: unknown format %X", (unsigned)mixer.unknownFormat & 0xFFFF), mixer.unknownFormat = 0;
}

static void prepare(uint32_t from, uint32_t size) {
    // There are several versions of the chip's program, told apart by a number made of all of it
    const uint8_t *bytes = (const uint8_t *)(from & 0x7FFFFFFF);
    uint32_t hash = 0;
    for (uint32_t i = 0; i < size; i++) hash ^= bytes[i], hash = hash << 3 | hash >> 29;
    mixer.older = hash == 0x4E8A8B21;
    mixer.aram = soundMemory();
    mixer.memory = [](uint32_t a) { return (void *)(a & 0x7FFFFFFF); }; // The library adds the top bit
    note("The sound chip's program %08X starts, %u bytes", (unsigned)hash, (unsigned)size);
}

static void tellUnknown(uint32_t message) { note("The sound chip was told %08X", (unsigned)message); }

bool soundPartDone() { return false; }
void soundChipMessage(uint32_t *context) {
    if (count) game(at::__DSPHandler, uint32_t(SOUND_CHIP), context);
}

extern "C" {
void game_DSPSendMailToDSP(uint32_t message) {
    if (!program) {
        // The chip's first program loads the library's: a word that says what comes, and then that
        static uint32_t what = 0, from = 0, size = 0;
        if (what == 0x80F3A001) from = message;
        else if (what == 0x80F3A002) size = message;
        else if (what == 0x80F3D001) { // Where it begins, so then it does
            program = true;
            onOurStack(prepare, from, size);
            say(STARTED, true);
        }
        what = what ? 0 : message;
        return;
    }
    if (listNext) {
        listNext = false;
        onOurStack(playList, (const uint16_t *)(message & 0x7FFFFFFF));
        say(WAITS, true);
    }
    else if (message >> 16 == 0xBABE) listNext = true;
    else if (message == 0xCDD10000) say(RESUMED, true);
    else if (message != 0xCDD10003) onOurStack(tellUnknown, message);
}
uint32_t game_DSPCheckMailToDSP() { return 0; } // It has read everything
uint32_t game_DSPCheckMailFromDSP() {
    if (!program && !count) say(AWAKE, false);
    return count > 0;
}
uint32_t game_DSPReadMailFromDSP() {
    if (!count) return 0;
    count--;
    return waiting[first++ & 7];
}
uint32_t game_salGetStartDelay() {
    // How much of the 5 milliseconds for a part of the sound went by before the library gets to it. When there's too little left
    // for the chip, it stops every voice for good, and a scene that waits for one hangs. Here the chip needs none of that time
    return 0;
}
}

#ifdef CHECK_PICTURES
// What the game's sound says about itself, which it still puts together but no longer shows
static uint32_t told[5];
static void tell() {
    char line[200];
    snprintf(line, sizeof(line), (const char *)told[0], told[1], told[2], told[3], told[4]);
    if (char *end = strrchr(line, '\n')) *end = 0;
    note("Sound, frame %u: %s", (unsigned)graphicsFrames, line);
}
extern "C" void game_mrvsndDebug(int, uint32_t format, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    told[0] = format, told[1] = a, told[2] = b, told[3] = c, told[4] = d;
    onOurStack(tell);
}
#endif
