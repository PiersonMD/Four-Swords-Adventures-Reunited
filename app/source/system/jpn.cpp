// What only the Japanese release of the game has: Navi Trackers, a third game in its menu
#include "game-names.h"
#include "system.h"

extern "C" {
uint32_t oldMenu(uint8_t *menu); // In switch.s

uint32_t game_fn_803DEC44(uint8_t *menu) {
    // A step of the menu where someone picks a game. Navi Trackers is another program on the disc, which this app doesn't have,
    // so the menu skips it. The other releases do the same, as it's still in their list
    enum { CHOSEN = 158, CHOSEN_BEFORE = 159, FRAME = 140 }; // Places in the menu's record
    enum { SHADOW_BATTLE = 1, NAVI_TRACKERS = 2, OPTIONS = 3 };
    const uint32_t result = oldMenu(menu);
    if (menu[CHOSEN] == NAVI_TRACKERS) {
        const bool up = menu[CHOSEN_BEFORE] == OPTIONS;
        menu[CHOSEN] = up ? SHADOW_BATTLE : OPTIONS;
        if (!up) *(int *)(menu + FRAME) = 31; // Where the picture of that one starts to move, a step later
    }
    return result;
}
}
