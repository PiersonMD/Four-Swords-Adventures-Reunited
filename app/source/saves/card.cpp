// The memory card in slot A: it holds the game's one save, kept on the SD card as fsa-save.gci, which Dolphin can read too.
// The game only sees the copy in memory, and a thread of its own writes the file, as the SD card can take seconds
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <malloc.h>
#include <coreinit/semaphore.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include "folder.h"
#include "region.h"
#include "system.h"
#include "card.h"
typedef uint32_t u32;
static const char *const path = APP_FOLDER SAVE_NAME ".gci", *fresh = APP_FOLDER SAVE_NAME ".new", *older = APP_FOLDER SAVE_NAME ".old";
// What the game's functions for the card return
enum { DONE = 0, WRONG_FILE = -4, NO_CARD = -3, EXISTS = -7, NO_ROOM = -9, PAST_END = -11, BAD = -128 };
static const u32 BLOCK = 0x2000, BLOCKS = 251;

struct Entry { // As on a memory card, and at the start of a .gci file
    char game[4], company[2];
    uint8_t unused, banner;
    char name[32];
    u32 time, icon;
    uint16_t iconFormat, iconSpeed;
    uint8_t permission, copies;
    uint16_t first, blocks, unused2;
    u32 comment;
};
static_assert(sizeof(Entry) == 64);
struct File {
    int port, number, offset, length;
    uint16_t block;
};
struct Status {
    char name[32];
    u32 length, time;
    char game[4], company[2];
    uint8_t banner;
    u32 icon;
    uint16_t iconFormat, iconSpeed;
    u32 comment;
    u32 offsetBanner, offsetBannerColors, offsetIcon[8], offsetIconColors, offsetData;
};
static_assert(sizeof(Status) == 0x6C);

// --- The save, and writing it to the SD card ---

static struct {
    Entry entry;
    uint8_t data[BLOCK * 16];
} save;
static bool have = false;
static std::atomic<uint32_t> changes{ 0 }, saved{ 0 };
static std::atomic<bool> closing{ false };
static OSSemaphore wake;
static OSThread *saver = nullptr;

static bool writeSave() {
    // To another file first, so that pulling the plug never leaves half a save
    static decltype(save) copy;
    memcpy(&copy, &save, sizeof(save));
    size_t size = 64 + copy.entry.blocks * BLOCK;
    FILE *f = fopen(fresh, "wb");
    if (!f) return false;
    bool good = fwrite(&copy, 1, size, f) == size;
    good = fclose(f) == 0 && good;
    if (!good) return false;
    remove(older);
    rename(path, older);
    return rename(fresh, path) == 0;
}
static int saverLoop(int, void *) {
    int failures = 0;
    while (true) {
        if (changes == saved && !closing) OSWaitSemaphore(&wake);
        // The game writes in several parts: wait until it has been quiet for a moment
        for (uint32_t last = changes; !closing; last = changes) {
            OSSleepTicks(OSMillisecondsToTicks(300));
            if (changes == last) break;
        }
        uint32_t now = changes;
        if (now != saved) {
            beginWork(true);
            const bool good = writeSave();
            endWork();
            if (good) {
                saved = now;
                failures = 0;
                note("Saved the game");
            }
            else if (++failures == 1) note("Couldn't write the save to the SD card");
            if (failures > 5) saved = now, failures = 0; // Until the next change
        }
        else if (closing) return 0;
    }
}

void startCard() {
    // The older copy only matters if the console went off between the two renames
    for (const char *from : { path, older }) {
        FILE *f = fopen(from, "rb");
        if (!f) continue;
        size_t size = fread(&save, 1, sizeof(save), f);
        fclose(f);
        have = size >= 64 + BLOCK && save.entry.blocks && size == 64 + save.entry.blocks * BLOCK && !memcmp(save.entry.game, GAME_ID, 4);
        note(have ? "Found a saved game" : "The save file isn't one of this game's");
        if (have) break;
        if (from == path) rename(path, APP_FOLDER SAVE_NAME ".bad"); // Don't write over whatever it is
    }
    OSInitSemaphore(&wake, 0);
    saver = (OSThread *)memalign(16, sizeof(OSThread));
    memset(saver, 0, sizeof(OSThread));
    OSCreateThread(saver, saverLoop, 0, nullptr, (uint8_t *)memalign(16, 0x10000) + 0x10000, 0x10000, 24, OS_THREAD_ATTRIB_AFFINITY_CPU1);
    OSResumeThread(saver);
}
void stopCard() {
    if (!saver) return;
    closing = true;
    OSSignalSemaphore(&wake);
    waitForEnd(saver, "saving", 20);
}
static void changed() {
    save.entry.time = u32(OSTicksToSeconds(OSGetTime()));
    changes++;
    onOurStack(OSSignalSemaphore, &wake);
}

// --- The game's functions for the card ---

extern "C" {
void game_CARDInit() {}
u32 game_CARDProbe(int port) { return port == 0; }
int game_CARDProbeEx(int port, u32 *megabits, u32 *sector) {
    if (port) return NO_CARD;
    if (megabits) *megabits = 16;
    if (sector) *sector = BLOCK;
    return DONE;
}
int game_CARDMount(int port, void *, void *) { return port ? NO_CARD : DONE; }
int game_CARDUnmount(int port) { return port ? NO_CARD : DONE; }
int game_CARDCheck(int port) { return port ? NO_CARD : DONE; }
int game_CARDFormat(int port) {
    if (port) return NO_CARD;
    have = false;
    return DONE;
}
int game_CARDFreeBlocks(int port, u32 *bytes, u32 *files) {
    if (port) return NO_CARD;
    if (bytes) *bytes = (BLOCKS - (have ? save.entry.blocks : 0)) * BLOCK;
    if (files) *files = have ? 126 : 127;
    return DONE;
}
int game_CARDOpen(int port, const char *name, File *f) {
    if (port) return NO_CARD;
    if (!have || strncmp(name, save.entry.name, 32)) return WRONG_FILE;
    *f = { 0, 0, 0, 0, 5 };
    return DONE;
}
int game_CARDClose(File *f) {
    f->port = -1;
    return DONE;
}
int game_CARDCreate(int port, const char *name, u32 size, File *f) {
    if (port) return NO_CARD;
    if (have) return strncmp(name, save.entry.name, 32) ? NO_ROOM : EXISTS;
    if (!size || size % BLOCK || size > sizeof(save.data)) return NO_ROOM;
    memset(&save, 0, sizeof(save));
    memset(save.data, 0xFF, size);
    Entry &e = save.entry;
    memcpy(e.game, game_ram, 4);
    memcpy(e.company, game_ram + 4, 2);
    memcpy(e.name, name, strnlen(name, 32));
    e.unused = 0xFF;
    e.unused2 = 0xFFFF;
    e.permission = 4;
    e.first = 5;
    e.blocks = size / BLOCK;
    e.icon = e.comment = ~0u;
    e.iconSpeed = 1;
    have = true;
    note("The game made its save file: %u blocks", (unsigned)e.blocks);
    changed();
    *f = { 0, 0, 0, 0, 5 };
    return DONE;
}
static int within(const File *f, u32 length, u32 offset) {
    if (f->port || !have) return NO_CARD;
    return offset + length > save.entry.blocks * BLOCK || offset + length < offset ? PAST_END : DONE;
}
int game_CARDRead(File *f, void *to, u32 length, u32 offset) {
    int r = within(f, length, offset);
    if (!r) memcpy(to, save.data + offset, length);
    return r;
}
int game_CARDWrite(File *f, const void *from, u32 length, u32 offset) {
    int r = within(f, length, offset);
    if (!r) memcpy(save.data + offset, from, length), changed();
    return r;
}
static void placeIcons(Status *s) {
    u32 at = s->icon;
    if (at == ~0u) s->banner = 0, s->iconFormat = s->iconSpeed = 0, at = 0;
    int kind = s->banner & 3;
    s->offsetBanner = kind == 1 || kind == 2 ? at : ~0u;
    s->offsetBannerColors = ~0u;
    if (kind == 1) at += 96 * 32, s->offsetBannerColors = at, at += 512;
    if (kind == 2) at += 96 * 32 * 2;
    bool colors = false;
    for (int i = 0; i < 8; i++) {
        kind = s->iconFormat >> (2 * i) & 3;
        s->offsetIcon[i] = kind == 1 || kind == 2 ? at : ~0u;
        if (kind == 1) at += 1024, colors = true;
        if (kind == 2) at += 2048;
    }
    s->offsetIconColors = colors ? at : ~0u;
    s->offsetData = at + (colors ? 512 : 0);
}
int game_CARDGetStatus(int port, int number, Status *s) {
    if (port) return NO_CARD;
    if (number || !have) return WRONG_FILE;
    const Entry &e = save.entry;
    memcpy(s->name, e.name, 32);
    memcpy(s->game, e.game, 4);
    memcpy(s->company, e.company, 2);
    s->length = e.blocks * BLOCK;
    s->time = e.time;
    s->banner = e.banner;
    s->icon = e.icon;
    s->iconFormat = e.iconFormat;
    s->iconSpeed = e.iconSpeed;
    s->comment = e.comment;
    placeIcons(s);
    return DONE;
}
int game_CARDSetStatus(int port, int number, Status *s) {
    if (port) return NO_CARD;
    if (number || !have) return WRONG_FILE;
    if ((s->icon != ~0u && s->icon >= 512) || (s->comment != ~0u && s->comment % BLOCK > BLOCK - 64)) return BAD;
    Entry &e = save.entry;
    e.banner = s->banner;
    e.icon = s->icon;
    e.iconFormat = s->iconFormat;
    e.iconSpeed = s->iconSpeed;
    e.comment = s->comment;
    placeIcons(s);
    if (e.icon == ~0u) e.iconSpeed = (e.iconSpeed & ~3) | 1;
    changed();
    return DONE;
}
int game_CARDGetSerialNo(int port, uint64_t *number) {
    if (port) return NO_CARD;
    *number = 0x4653414F4E574955ULL; // Any number, as long as it stays the same
    return DONE;
}
}
