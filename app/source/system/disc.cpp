#include "disc.h"
#include "folder.h"
#include "game-names.h"
#include "region.h"
#include "system.h"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>
#include <malloc.h>
#include <strings.h>

typedef void (*DiscCallback)(uint32_t);

volatile uint32_t discReads = 0;
volatile double discBytes = 0;
static FILE *disc;
static DiscCallback callback = nullptr; // Who in the game waits for the disc
#if defined(NAVI_ENGLISH) || defined(MENU_FOR_THREE)
// The translated files, made by setup/english.py. The game's list of files says they are here, far beyond the end of a disc
static FILE *english;
static const uint32_t ENGLISH = 0x70000000;
#endif
#ifdef MENU_FOR_THREE
static FILE *japanese; // The disc with Navi Trackers. What the menu needs of it is as far behind this
static const uint32_t JAPANESE = 0x80000000;
#endif
#if defined(MENU_FOR_THREE) || !defined(PART)
bool naviThere = false;
#else
bool naviThere = true;
#endif

static FILE *openIfGame(const std::string &name, const char *id) {
    FILE *f = fopen((APP_FOLDER + name).c_str(), "rb");
    char found[6];
    if (f && fread(found, 6, 1, f) == 1 && !memcmp(found, id, 6)) return f;
    if (f) fclose(f);
    return nullptr;
}

static FILE *findDisc(const char *id, bool &any) {
    // game.iso, or else the first one by name that is this game. Any: there's an ISO at least
    FILE *f = openIfGame("game.iso", id);
    if (f) return f;
    std::vector<std::string> names;
    DIR *folder = opendir(APP_FOLDER);
    if (!folder) return nullptr;
    while (dirent *file = readdir(folder)) {
        const char *name = file->d_name, *ending = strrchr(name, '.');
        if (name[0] != '.' && ending && !strcasecmp(ending, ".iso")) names.push_back(name); // Macs leave files named ._game.iso
    }
    closedir(folder);
    std::sort(names.begin(), names.end());
    any = !names.empty();
    for (auto &name : names)
        if ((f = openIfGame(name, id))) {
            note("The disc is %s", name.c_str());
            return f;
        }
    return nullptr;
}

#if defined(NAVI_ENGLISH) || defined(MENU_FOR_THREE)
static bool openEnglish() {
    char name[4];
    english = fopen(APP_FOLDER "english.bin", "rb");
    return english && fread(name, 4, 1, english) == 1 && !memcmp(name, "FSAE", 4);
}
#endif

const char *openDisc() {
    bool any = false;
    disc = findDisc(GAME_ID, any);
    if (!disc && !any) return "There's no ISO of the game on the SD card.";
    if (!disc) return "The ISO isn't the " GAME_REGION " version of Four Swords Adventures.";
#ifdef NAVI_ENGLISH
    if (!openEnglish()) return "There's no english.bin on the SD card.";
#endif
#ifdef MENU_FOR_THREE
    japanese = findDisc("G4SJ01", any);
    naviThere = japanese && openEnglish();
    note(naviThere ? "Navi Trackers is there" : "Without Navi Trackers: no Japanese disc, or no english.bin");
#endif
    return nullptr;
}

#ifdef NAVI_ENGLISH
void useEnglishFiles(uint8_t *list) {
    uint32_t count, entry[3]; // Which file in the list, where it is and its size
    fseek(english, 4, SEEK_SET);
    if (fread(&count, 4, 1, english) != 1) return;
    fseek(english, 12, SEEK_SET);
    uint32_t *files = (uint32_t *)list, done = 0, others = 0;
    for (uint32_t i = 0; i < count && fread(entry, 12, 1, english) == 1; i++) {
        if (entry[0] >= files[2]) { // For the main game's menu
            others++;
            continue;
        }
        files[entry[0] * 3 + 1] = ENGLISH + entry[1];
        files[entry[0] * 3 + 2] = entry[2];
        done++;
    }
    note("%u of %u files are the English ones", (unsigned)done, (unsigned)(count - others));
}
#endif

#ifdef MENU_FOR_THREE
// A disc's list of files: for each a word with its name and whether it's a folder, then where it is and its size, or for a folder
// the one it's in and the first file after it. The names follow
static int findFile(const uint32_t *files, const char *path) {
    const char *names = (const char *)(files + files[2] * 3);
    int i = 1, end = files[2];
    while (i < end) {
        const char *name = names + (files[i * 3] & 0xFFFFFF);
        const size_t length = strlen(name);
        const bool folder = files[i * 3] >> 24;
        if (!strncasecmp(path, name, length) && (path[length] == '/' || !path[length])) {
            if (!path[length]) return i;
            path += length + 1;
            end = files[i * 3 + 2];
            i++;
        }
        else i = folder ? files[i * 3 + 2] : i + 1;
    }
    return 0;
}

uint32_t useMenuFiles(uint8_t *list, uint32_t size, uint32_t most) {
    uint32_t *files = (uint32_t *)list, count, entry[3], place[4];
    const uint32_t MENU = AT(0xFFFF0001, 0xFFFF0002, 0);
    const char *const menu = AT("GC4Sword_usa", "GC4Sword_pal", "");
    if (!naviThere) return size;
    naviThere = false; // Until all of it worked
    fseek(english, 4, SEEK_SET);
    if (fread(&count, 4, 1, english) != 1) return size;
    fseek(english, 12, SEEK_SET);
    const int pictures = findFile(files, (std::string(menu) + "/gamemode.arc").c_str());
    bool found = false;
    for (uint32_t i = 0; i < count && !found && fread(entry, 12, 1, english) == 1; i++) found = entry[0] == MENU;
    if (!found || !pictures) return size;

    // The movie, from the Japanese disc. It becomes the last file in the folder of the others
    static const char NAME[] = "nav.thp", PROGRAM[] = "DOL\0framework.dol";
    const int folder = findFile(files, (std::string(menu) + "/thpdemo").c_str());
    if (!folder || size + 12 + sizeof(NAME) + 24 + sizeof(PROGRAM) > most) return size;
    fseek(japanese, 0x424, SEEK_SET);
    if (fread(place, 8, 1, japanese) != 1 || place[1] > 0x100000) return size;
    std::vector<uint32_t> theirs(place[1] / 4 + 1);
    fseek(japanese, place[0], SEEK_SET);
    if (fread(theirs.data(), place[1], 1, japanese) != 1) return size;
    const int movie = findFile(theirs.data(), "GC4Sword/thpdemo/nav.thp");
    const int program = findFile(theirs.data(), "DOL/framework.dol");
    if (!movie || !program) return size;

    const uint32_t old = files[2], at = files[folder * 3 + 2], names = size - old * 12;
    files[pictures * 3 + 1] = ENGLISH + entry[1];
    files[pictures * 3 + 2] = entry[2];
    for (uint32_t i = 0; i < old; i++) {
        if (!(files[i * 3] >> 24)) continue;
        if (i >= at && files[i * 3 + 1] >= at) files[i * 3 + 1]++;
        if (files[i * 3 + 2] >= at) files[i * 3 + 2]++;
    }
    memmove(files + (at + 1) * 3, files + at * 3, size - at * 12);
    files[at * 3] = names;
    files[at * 3 + 1] = JAPANESE + theirs[movie * 3 + 1];
    files[at * 3 + 2] = theirs[movie * 3 + 2];
    memcpy(list + size + 12, NAME, sizeof(NAME));
    size += 12 + sizeof(NAME);

    // Its program, which the menu looks for before it starts it, in a folder at the end
    const uint32_t last = files[2], more = size - last * 12;
    memmove(files + (last + 2) * 3, files + last * 3, more);
    const uint32_t added[] = { 1 << 24 | more, 0, last + 2, more + 4, JAPANESE + theirs[program * 3 + 1], theirs[program * 3 + 2] };
    memcpy(files + last * 3, added, sizeof(added));
    files[2] = last + 2;
    memcpy(list + size + 24, PROGRAM, sizeof(PROGRAM));
    naviThere = true;
    return size + 24 + sizeof(PROGRAM);
}
#endif

uint32_t readDisc(uint8_t *to, uint32_t length, uint32_t offset) {
    // Through a buffer of our own, as the system reads faster into aligned memory
    static const uint32_t PART = 0x40000;
    static uint8_t *buffer = (uint8_t *)memalign(64, PART);
    FILE *from = disc;
#ifdef MENU_FOR_THREE
    if (offset >= JAPANESE) from = japanese, offset -= JAPANESE;
    else
#endif
#if defined(NAVI_ENGLISH) || defined(MENU_FOR_THREE)
        if (offset >= ENGLISH) from = english, offset -= ENGLISH;
#endif
    if (fseek(from, offset, SEEK_SET)) return 0;
    for (uint32_t at = 0; at < length;) {
        uint32_t n = std::min(length - at, PART);
        if (fread(buffer, 1, n, from) != n) {
            note("Couldn't read %X bytes of the disc at %X", (unsigned)n, (unsigned)(offset + at));
            return 0;
        }
        memcpy(to + at, buffer, n);
        at += n;
    }
    memoryWritten(to, length);
    discReads = discReads + 1;
    discBytes = discBytes + length;
    return 1;
}

void discDone() {
    DiscCallback done = callback;
    callback = nullptr; // The game may ask for the next thing right away
    if (done) done(1);
}

// The game's functions for the drive. A read happens at once, and the game hears that it's done as from a real drive
static uint32_t finish(DiscCallback done) {
    hw<uint32_t>(0x6018) = 0; // Nothing left to send
    callback = done;
    raiseInterrupt(DISC);
    return 1;
}

extern "C" {
uint32_t game_DVDLowRead(uint8_t *to, uint32_t length, uint32_t offset, DiscCallback done) {
    onOurStack(readDisc, to, length, offset);
    return finish(done);
}
uint32_t game_DVDLowReadDiskID(uint8_t *to, DiscCallback done) {
    memcpy(to, game_ram, 32);
    return finish(done);
}
uint32_t game_DVDLowSeek(uint32_t, DiscCallback done) { return finish(done); }
uint32_t game_DVDLowStopMotor(DiscCallback done) { return finish(done); }
uint32_t game_DVDLowRequestError(DiscCallback done) {
    hw<uint32_t>(0x6020) = 0;
    return finish(done);
}
uint32_t game_DVDLowInquiry(uint8_t *to, DiscCallback done) {
    memset(to, 0, 32);
    return finish(done);
}
uint32_t game_DVDLowAudioStream(uint32_t, uint32_t, uint32_t, DiscCallback done) { return finish(done); }
uint32_t game_DVDLowRequestAudioStatus(uint32_t, DiscCallback done) { return finish(done); }
uint32_t game_DVDLowAudioBufferConfig(uint32_t, uint32_t, DiscCallback done) { return finish(done); }
uint32_t game_DVDLowBreak() { return 1; }
DiscCallback game_DVDLowClearCallback() {
    DiscCallback was = callback;
    callback = nullptr;
    return was;
}
uint32_t game_DVDCheckDisk() { return 1; }
void game_DVDLowWaitCoverClose() {}
void game_DVDLowReset() {}
}
