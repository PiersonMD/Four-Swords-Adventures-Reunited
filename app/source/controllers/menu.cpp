#include "menu.h"
#include <algorithm>
#include <coreinit/time.h>
#include <gx2/event.h>
#include "choices.h"
#include "draw.h"
#include "gba-sound.h"
#include "laundry.h"
#include "players.h"
#include "rumble.h"
#include "second-pad.h"
#include "sound.h"
#include "system.h"
#include "test-script.h"
#include "tv.h"

static enum { CLOSED, WAITING, OPEN } state = CLOSED; // WAITING: until a picture was drawn with the menu over it
static int picturesWanted = 0, chosen = 0;
static uint32_t held = 0;

static const struct {
    const char *name;
    int Choices::*value;
    const char *words[4];
} options[] = {
    { "Picture", &Choices::sharp, { "Original", "Sharp" } },
    { "Player 1 Uses", &Choices::playerOne, { "GamePad", "Wii Remote", "GameCube", "Nintendo 3DS" } },
    { "GamePad Shows", &Choices::wholeGame, { "GBA Only", "Whole Game" } },
    { "Second GamePad", &Choices::secondPad, { "Off", "On", "Pair" } },
    { "Rumble", &Choices::rumble, { "Player 1 Only", "Everyone", "When Hit" } },
    { "Remote Sound", &Choices::remoteSound, { "Off", "On" } },
    { "Remote Volume", &Choices::remoteVolume, {} }, // A bar instead of words
    { "Nintendo 3DS", &Choices::handhelds, { "Off", "On" } },
    { "Show FPS", &Choices::showSpeed, { "Off", "On" } },
#ifndef GAME_NAVI
    { "Link's Laundry", &Choices::laundry, { "Clean", "Extra Softener", "Wrong Basket" } },
#endif
};
static const int COUNT = sizeof(options) / sizeof(*options);
static_assert(COUNT <= MENU_LINES);

static void show() {
    MenuLine lines[COUNT];
    for (int i = 0; i < COUNT; i++) {
        const auto &o = options[i];
        const int value = choices.*o.value;
        lines[i] = { o.name, o.words[0] ? o.words[value] : nullptr, value, MOST_VOLUME };
    }
    showMenu(lines, COUNT, chosen);
}

static void waitForPicture(int count) {
    state = WAITING;
    picturesWanted = count;
}

static void open() {
    note("Options opened");
    quietSound(true);
    stopRumble();
    show();
    waitForPicture(1);
}

static void updateSecondPadChoice() {
    static bool told = false;
    const bool pair = choices.secondPad == PAIR_SECOND_PAD;
    if (pair) choices.secondPad = true;
    if (pair && twoPads) return pairSecondPad();
    if (twoPads == bool(choices.secondPad)) told = false;
    else if (!told || pair) {
        told = true;
        showMessage("Close the app and open it again", pair ? "Then you can pair the second GamePad here" : "The second GamePad's option counts from then on", 8);
    }
}

static void close() {
    note("Options closed");
    hideMenu();
    quietSound(false);
    updateSecondPadChoice();
    saveChoices();
    showSpeed = choices.showSpeed;
    state = CLOSED;
}

static uint32_t newlyPressed(uint32_t keys) {
    const uint32_t before = held;
    held = keys | testMenuKeys(state == OPEN);
    return held & ~before;
}

static void change(int by, bool around) {
    int &value = choices.*options[chosen].value;
    if (&value == &choices.remoteVolume) {
        value = around && value == MOST_VOLUME ? 1 : std::clamp(value + by, 1, MOST_VOLUME);
        show();
        tryRemoteSound();
        return;
    }
    const int count = &value == &choices.playerOne ? choices.playerOneCount() : options[chosen].words[2] ? 3 : 2;
    value = (value + by + count) % count;
    choices.check(); // Without 3DS systems player 1 has the GamePad again
    show();
    if (&value == &choices.sharp) {
        // The game goes on for a moment to draw it the other way. The first picture may be half done already
        drawSharp(value);
        waitForPicture(2);
    }
#ifndef GAME_NAVI
    if (&value == &choices.laundry) {
        changeLaundry();
        waitForPicture(3);
    }
#endif
}

static void stayOpen() {
    while (state == OPEN) {
        if (tick()) { // The HOME menu was open, and the picture behind the menu is gone
            waitForPicture(1);
            return;
        }
        const uint32_t pressed = newlyPressed(readControllers());
        if (pressed & (KEY_B | KEY_MENU)) return close();
        const int move = (pressed & KEY_DOWN ? 1 : 0) - (pressed & KEY_UP ? 1 : 0);
        if (move) {
            chosen = (chosen + move + COUNT) % COUNT;
            show();
        }
        else if (pressed & (KEY_A | KEY_LEFT | KEY_RIGHT)) change(pressed & KEY_LEFT ? -1 : 1, pressed & KEY_A);
        refreshMenu();
        GX2WaitForVsync();
    }
}

bool updateMenu(uint32_t keys) {
    const uint32_t pressed = newlyPressed(keys);
    if (state == CLOSED) {
        if ((pressed & KEY_MENU) && videoFrames > 400) open(); // Until then standing still counts as a crash
    }
    else if (pressed & (KEY_B | KEY_MENU)) close(); // While the game loads there may be no picture for a while
    return state != CLOSED;
}

bool menuOpen() { return state != CLOSED; }

void menuPictureShown() {
    if (state != WAITING || --picturesWanted > 0) return;
    state = OPEN;
    const OSTime from = OSGetTime();
    stayOpen();
    const OSTime time = OSGetTime() - from;
    skipTime(-time); // For the game no time passed
    drawStats.waitMicroseconds += OSTicksToMicroseconds(time);
}
