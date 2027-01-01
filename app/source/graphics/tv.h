// What the TV and the GamePad show: the game, everyone's GBA screen beside it, and messages
#pragma once
#include <cstdint>
#include <gx2/texture.h>
struct PartOf {
    const GX2Texture *texture;
    float x0, y0, x1, y1;
}; // From 0 to 1
void showOnScreens(const PartOf &game);
bool waitForScreens(); // Until all that were sent are shown, but not for long. Returns whether they are
bool roomOnScreens(); // Whether showOnScreens wouldn't have to wait
void refreshGbas(); // Shows the GBA screens in use without a new picture of the game
void showMessage(const char *first, const char *second, int seconds, int player = -1); // On the TV for a while. Players from 0

// The options menu, over the picture on both screens
const int MENU_LINES = 10;
struct MenuLine {
    const char *name, *value;
    int level, most; // Shown as a bar if there's no value
};
void showMenu(const MenuLine *lines, int count, int chosen); // With every picture from now on
void hideMenu();
bool menuIsShown();
void drawMenuInto(int width, int height); // As large as fits, for the small picture of a 3DS
void refreshMenu(); // Draws it over the last picture, unless the chip is still busy with that

void saveGbaScreens(const char *path);

extern bool showSpeed; // Pictures a second, in the corner
extern bool gamepadIsFirst; // Player 1 plays with the GamePad, by choice or as what they chose isn't there. Then their GBA isn't on the TV
extern bool gamepadShowsGame; // It shows the game instead of player 1's GBA. If they play with it, the GBA comes while it's in use, for playing without a TV
extern uint32_t playersThere; // Who has a controller, a bit each. The others' GBA screens are only shown while they're in use
extern uint32_t playersOn3ds; // Their GBA is on their own 3DS, so not on the TV
extern int secondPadPlayer; // Whose GBA the second GamePad shows, from 0, or -1
extern int padOnTv; // For tests, as an emulator shows only the TV: the first or second GamePad's picture in a corner
extern uint32_t gbaRefreshes, gbaShown[4], gbaRepeated[4],
    gbaMissed[4]; // Pictures with a GBA in use, and those with the same as before or with one left out
