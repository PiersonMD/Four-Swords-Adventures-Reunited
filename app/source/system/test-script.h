// Plays the game by itself for tests: test.txt in the app's folder says what to press, change or save at which picture.
// Without the file, as for everyone who plays, none of this does anything
#pragma once
#include <cstdint>

struct Test {
    bool on = false; // There's a test.txt
    bool noMovies = false, oldMovies = false; // Skips them, or decodes them with the game's own decoder
    unsigned language = 0; // The Wii U's number for it, in place of the one in its settings (PAL)
    bool wholeMaps = false; // Sends all of a map each time, so that saved pictures have everything
    bool choosesGbas = false; // The test says which GBAs there are, not the controllers
#ifdef CHECK_PICTURES
    bool drawAll = true; // Never leaves out a picture when it's late
#else
    bool drawAll = false;
#endif
    uint32_t hurryUntil = 0; // Without drawing or waiting until this picture
    uint32_t profileFrom = ~0u, screensAwayAt = ~0u, seatsAt = ~0u, lookAt = ~0u;
    bool closes = false; // As from the HOME menu
    int replays = 0; // Draws this many saved pictures again instead of playing
    bool sharp = false; // From the start
    int chipTakes = 0; // Acts as if the graphics chip took this many milliseconds for each picture
    bool fullMist = false, allSoft = false; // Never draws soft things smaller, or always
    bool apart = false; // Sends mist and sparks one by one
    uint32_t handheldAt = ~0u; // Acts as if a 3DS joined
    int handhelds = 1; // Or two
    bool wholeGame = false; // The GamePad shows the game too
    int laundry = 0; // Which clothes the Links wear from the start
    bool handheldDraws = false; // And draws the TV's picture itself
    uint32_t secondPadAt = ~0u; // Acts as if a second GamePad was connected
    uint32_t traceFrame = 0; // Logs who draws in this one
    uint32_t slowFrom = ~0u, slowBy = 0; // Milliseconds more for each picture, like the console when it's busy
};
extern Test test;

void readTestScript();
void runTests(); // Once each video frame: calls, changes and logs (only in the build with checks)
void testControllers(); // Makes an adapter's reports
void testGbas(); // Plugs GBAs in and out, records them, and closes the app
struct TestPress {
    uint32_t buttons;
    int x, y;
};
TestPress testPress(uint32_t port); // What it holds down now: 0 is the GameCube controller, 1 to 4 the players' GBAs

bool testRumble();
uint32_t testMenuKeys(bool open); // The menu's next button, one after another, as no frames pass while it's open

// Pictures to save, with everything needed to draw them again on the PC
int pictureToSave(uint32_t within = 0); // Its number if one is wanted at this picture, or at most so many later; else 0
bool pictureSavedAt(uint32_t frame); // One is wanted at that picture
void pictureSaved();
void capture(); // Saves the picture soon to come and measures where the time goes. In the build with checks also with ZL and ZR on the GamePad

#ifdef CHECK_PICTURES
inline bool testHurries() {
    extern volatile uint32_t graphicsFrames;
    return graphicsFrames < test.hurryUntil;
}
#else
inline bool testHurries() { return false; }
#endif
