// What only the PAL release of the game asks of a GameCube: a TV of 50 or 60 Hz, and the language
#include <coreinit/userconfig.h>
#include <cstring>
#include "game-names.h"
#include "region.h"
#include "system.h"
#include "test-script.h"

// --- 60 Hz ---
// The game can do both, and has movies for both. With 50 Hz it leaves out every sixth step and draws more lines. Everything
// here goes at 60, like the GBAs, so that's what it always gets, also before it asks and if the answer is 50

void chooseSixtyHertz() {
    static const uint32_t MODE_SIZE = 0x3C, PAL_CONSOLE = 1;
    memcpy(gameAddress(at::picture50), gameAddress(at::picture60), MODE_SIZE);
    // The library stops the game if its picture isn't for the console's region. A console that has started already shows a
    // picture, or the library would begin with an American one and take that for the region
    ram(0xCC) = PAL_CONSOLE;
    hw(0x2002) = 1;
}

// --- The language ---

static uint32_t readLanguage() {
    // From the Wii U's settings, as the number that a GameCube has for it. Others become English, as on a GameCube
    enum { ENGLISH, GERMAN, FRENCH, SPANISH, ITALIAN };
    static uint32_t language __attribute__((aligned(64)));
    language = 1;
    UCHandle settings = UCOpen();
    if (settings < 0) return ENGLISH;
    UCSysConfig wanted = {};
    strcpy(wanted.name, "cafe.language");
    wanted.access = 0x777;
    wanted.dataType = UC_DATATYPE_UNSIGNED_INT;
    wanted.dataSize = sizeof(language);
    wanted.data = &language;
    const UCError problem = UCReadSysConfig(settings, 1, &wanted);
    UCClose(settings);
    if (problem < 0) return ENGLISH;
    if (test.language) language = test.language;
    switch (language) {
        case 2: return FRENCH;
        case 3: return GERMAN;
        case 4: return ITALIAN;
        case 5: return SPANISH;
        default: return ENGLISH;
    }
}

extern "C" {
uint32_t oldTitle(void *title); // In switch.s

uint32_t game_fn_803A34A0(void *title) {
    // Before the title the game asks for 50 or 60 Hz if there's a GBA in port 1. Without one it doesn't, and this is how it
    // goes on then. As it's always 60 here, there's nothing to ask
    enum { WAITS_WITH_GBA = 1, WAITS_WITHOUT = 13, DONE = 255 };
    uint8_t *settings = (uint8_t *)gameAddress(at::settings);
    if (settings[at::askedForHertz] == WAITS_WITH_GBA || settings[at::askedForHertz] == WAITS_WITHOUT) {
        settings[at::hertzAnswered] = settings[at::askedForHertz] = DONE;
        settings[at::hertzChosen] = 1;
        note("Left out the question for 50 or 60 Hz");
    }
    return oldTitle(title);
}
uint32_t game_fn_800458DC() { // OSGetLanguage
    const uint32_t language = onOurStack(readLanguage);
    note("The game's language is %u", (unsigned)language);
    return language;
}
uint32_t game_fn_80045948() { return 1; } // OSGetEuRgb60Mode
void game_fn_800459B8() {} // OSSetEuRgb60Mode
}
