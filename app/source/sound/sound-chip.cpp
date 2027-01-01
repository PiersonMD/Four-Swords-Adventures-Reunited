#include "sound-chip.h"
#include "sound.h"
#include "game-names.h"
#include "system.h"
#include <algorithm>
#include <cstring>
#include <malloc.h>

static const uint32_t SIZE = 0x1000000;
static uint8_t *memory;
static uint32_t firstFree = 0x4000;
uint64_t nextSoundBlock = NEVER;
static uint64_t blockTime = 0;
static void (*messageHandler)(void *) = nullptr;

uint8_t *soundMemory() {
    if (!memory) memory = (uint8_t *)memalign(64, SIZE);
    return memory;
}

// The game has three blocks in turns, and three more that it mixes into. When it's late, either of them would play a second time,
// which crackles. But enough was sent ahead to wait for it a little
static int16_t *lastBlock = nullptr;
static int16_t *nextBlock() { return (int16_t *)((uint32_t(hw(0x5030)) << 16 | hw(0x5032)) & 0x7FFFFFFF); } // Navi Trackers adds the top bit
#ifdef GAME_NAVI
static bool blockReady() { return true; } // It has its next one ready long before
#else
static bool blockReady() { return nextBlock() != lastBlock && (gameWord(at::soundPlayed) + 1) % 3 != gameWord(at::soundWritten); }
#endif

bool soundBlockDue(uint64_t now) {
    static bool waited = false;
    if (now < nextSoundBlock) return false;
    if (!blockReady() && now - nextSoundBlock < MILLISECOND * 28) {
        if (!waited) soundStats.waited++;
        waited = true;
        return false;
    }
    waited = false;
    return true;
}

void startSoundBlock() {
    // Its pace follows the console's own, which is never quite the same
    int16_t *samples = nextBlock();
    if (!blockReady()) soundStats.repeated++;
    lastBlock = samples;
    int excess = onOurStack(playSound, samples, (hw(0x5036) & 0x7FFF) * 8);
    int64_t change = int64_t(SECOND / 32000) * excess / 8, most = blockTime / 2;
    nextSoundBlock = std::max(nextSoundBlock + blockTime + std::clamp(change, -most, most), gameTime() - blockTime * 2);
}

#ifndef GAME_NAVI // Which has these in ax-chip.cpp
static uint32_t message = 0;
bool soundPartDone() {
    int part;
    if (!soundPartMixed(part)) return false;
    message = 0xFF00 | part;
    return true;
}
void soundChipMessage(uint32_t *) {
    hw(0x5004) = 0xF355; // A part of the frame is done
    hw(0x5006) = message;
    if (messageHandler) messageHandler(nullptr);
}
#endif

extern "C" {
// Its memory
uint32_t game_ARInit(uint32_t *, uint32_t) { return firstFree; }
uint32_t game_ARGetSize() { return SIZE; }
uint32_t game_ARAlloc(uint32_t size) {
    uint32_t at = firstFree;
    firstFree += size;
    return at;
}
uint32_t game_ARGetDMAStatus() { return 0; }
void game_ARStartDMA(uint32_t fromChip, uint8_t *main, uint32_t at, uint32_t size) {
    if (at + size > SIZE) note("Sound memory: %X bytes at %X don't fit", (unsigned)size, (unsigned)at);
    else if (fromChip) memcpy(main, memory + at, size), memoryWritten(main, size);
    else memcpy(memory + at, main, size);
    raiseInterrupt(SOUND_MEMORY);
}

// Its output, 32,000 pairs of samples a second
void game_AIInit() {}
void game_AISetDSPSampleRate() {}
void game___AI_set_stream_sample_rate() {}
void game_AIStartDMA() {
    uint32_t bytes = (hw(0x5036) & 0x7FFF) * 32;
    if (!bytes) bytes = 32;
    blockTime = uint64_t(SECOND) * bytes / 4 / 32000;
    nextSoundBlock = gameTime() + blockTime;
}
void game_AIStopDMA() { nextSoundBlock = NEVER; }

// Starting its program, which isn't needed here
void game_DspBoot__FPFPv_v(void (*handler)(void *)) {
    messageHandler = handler;
    game(at::Dsp_Running_Start);
}
}
