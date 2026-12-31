// The GamePad is player 1 and the Wii Remotes the others, or the remotes are everyone and the GamePad only has the menu.
// GameCube controllers in an adapter come before both (see Seats in gamecube.h). If player 1 has one of those by choice, or a
// 3DS, the GamePad still plays along, and as long as the adapter or the 3DS isn't there, their GBA is on the GamePad too
#include "players.h"
#include "ports.h"
#include <cstring>
#include "adapter.h"
#include "choices.h"
#include "controllers.h"
#include "gamecube.h"
#include "gba.h"
#include "gba-sound.h"
#include "handhelds.h"
#include "menu.h"
#include "rumble.h"
#include "second-pad.h"
#include "sound.h"
#include "draw.h"
#include "tv.h"
#include "system.h"
#include "test-script.h"

static Seats seats;
static int lastUsed[4] = { -1, -1, -1, -1 }; // The controller that each player last pressed something on, which rumbles
uint32_t buttonPresses[4], formationsWanted[4];
char seatText[100] = "";

// What each controller holds down
static uint32_t gamepad = 0, keys[CONTROLLERS];
static bool connected[CONTROLLERS]; // Without the GamePad

uint32_t readControllers() {
    const auto withMenu = [](uint32_t k) {
        const uint32_t BOTH = KEY_START | KEY_SELECT;
        return (k & BOTH) == BOTH ? k | KEY_MENU : k;
    };
    updateAdapter();
    gamepad = withMenu(gamepadKeys(0));
    uint32_t all = gamepad;
    if (twoPads) {
        bool heard, gone;
        const uint32_t second = withMenu(gamepadKeys(1, &heard, &gone));
        updateSecondPad(heard, gone);
        connected[SECOND_PAD] = secondPadThere;
        all |= keys[SECOND_PAD] = secondPadThere ? second : 0;
    }
    for (int i = 0; i < 4; i++) {
        keys[i] = withMenu(remoteKeys(i, connected[i]));
        keys[i + 4] = withMenu(gameCubeKeys(i, connected[i + 4]));
        keys[FIRST_3DS + i] = withMenu(handheldKeys(i, connected[FIRST_3DS + i]));
        all |= keys[i] | keys[i + 4] | keys[FIRST_3DS + i];
    }
    return all;
}

static uint32_t late(int player, uint32_t held, bool forget) {
    // The game hears Start and Select a tenth of a second later. Pressing both, for the menu, would open its own as well,
    // as nobody presses them at exactly the same time
    static const int FRAMES = 6;
    static uint8_t past[4][FRAMES];
    uint8_t *p = past[player];
    const uint32_t both = KEY_START | KEY_SELECT, then = p[0];
    memmove(p, p + 1, FRAMES - 1);
    p[FRAMES - 1] = held & both;
    if (forget) memset(p, 0, FRAMES);
    return (held & ~both) | then;
}

static bool gamepadStandsIn(bool change) {
    // Player 1 chose a GameCube controller or a 3DS, but none is there. A second passes first when it leaves, in case it's back
    static int goneFor = 0;
    if (choices.playerOne != USES_GAMECUBE && choices.playerOne != USES_3DS) return false;
    bool there = false;
    for (int i = 0; i < CONTROLLERS; i++) there |= i != GAMEPAD && connected[i] && seats.player[i] == 0;
    goneFor = there ? 0 : change ? 60 : goneFor + 1;
    return goneFor >= 60;
}

static bool updateSeats() {
    // Returns if it changed who plays with what
    static bool started = false;
    static int was = 0;
    if (graphicsFrames >= test.seatsAt) test.seatsAt = ~0u, choices.playerOne = (choices.playerOne + 1) % choices.playerOneCount();
    if (graphicsFrames >= test.lookAt) test.lookAt = ~0u, choices.sharp = !choices.sharp, drawSharp(choices.sharp);
    const bool change = started && was != choices.playerOne;
    if (change || !started) {
        seats.clear(choices.playerOne == USES_REMOTE ? 0 : 1, choices.playerOne == USES_3DS);
        for (int &l : lastUsed) l = -1;
        static const char *const who[] = { "The GamePad is player 1, remotes are 2 to 4", "Remotes are players 1 to 4",
            "GameCube port 1 is player 1", "The first Nintendo 3DS is player 1" };
        showMessage(who[choices.playerOne],
            choices.playerOne == USES_GAMECUBE  ? "Start and Z together, or a click on the GamePad's right stick: options"
                : choices.playerOne == USES_3DS ? "Start and Select together, or a click on the GamePad's right stick: options"
                                                : "Click the right stick for options, or press + and - together",
            started ? 5 : 12);
    }
    gamepadIsFirst = choices.playerOne == USES_GAMEPAD || gamepadStandsIn(change || !started);
    started = true;
    was = choices.playerOne;
    gamepadShowsGame = choices.wholeGame;
    return change;
}

static void updateCapture() {
#ifdef CHECK_PICTURES
    static uint32_t before = 0;
    const uint32_t both = VPAD_BUTTON_ZL | VPAD_BUTTON_ZR;
    if ((gamepadHeld & both) == both && (before & both) != both) {
        capture();
        showMessage("Saving this picture", "The game stops for a moment", 6);
    }
    before = gamepadHeld;
#endif
}

static void lightRemote(int channel, bool connected, int player) {
    // The system lights its own number when a remote connects, so wait half a second after. A busy one is tried again
    static const uint8_t UNKNOWN = 0xFF;
    static uint8_t lit[4];
    static int since[4];
    if (!connected || since[channel] < 30) {
        since[channel] = connected ? since[channel] + 1 : 0;
        lit[channel] = UNKNOWN;
        return;
    }
    uint8_t want = player >= 0 ? WPAD_LED_ONE << player : 0;
    if (lit[channel] != want && WPADControlLed(WPADChan(channel), WPADLed(want), nullptr) == WPAD_ERROR_NONE) lit[channel] = want;
}

static void showGameCubePlayers() {
    char text[60] = "GameCube controllers: player";
    for (int i = 4, n = strlen(text); i < 8; i++)
        if (connected[i]) n += snprintf(text + n, sizeof(text) - n, " %d", seats.player[i] + 1);
    showMessage(text, "Press Start and Z together for options", 8);
}

static void describeSeats() {
    int n = 0;
    for (int i = 0; i < CONTROLLERS; i++)
        if (connected[i] && n < int(sizeof(seatText)) - 20)
            n += snprintf(seatText + n, sizeof(seatText) - n, "%s %d is P%d, ", i < 4 ? "remote" : i < 8 ? "port" : is3ds(i) ? "3DS" : "GamePad",
                i < 8 ? (i & 3) + 1 : is3ds(i) ? i - FIRST_3DS + 1 : 2, seats.player[i] + 1);
    if (!n) strcpy(seatText, "none, ");
}

static void seat3ds(int number, int player) {
    static int was[HANDHELDS] = { -1, -1, -1, -1 };
    if (was[number] == player) return;
    was[number] = player;
    seatHandheld(number, player);
    if (player >= 0) showMessage("Nintendo 3DS connected", "It shows this player's Game Boy Advance", 6, player);
}

static void seatSecondPad(int player) {
    if (secondPadPlayer == player) return;
    secondPadPlayer = player;
    if (player >= 0) showMessage("Second GamePad connected", "It shows this player's Game Boy Advance", 6, player);
}

static uint32_t addRemotesAndPorts(uint32_t *held) {
    // Adds what they hold down to their players'. Returns the players they are, a bit each
    uint32_t players = 0;
    playersOn3ds = 0;
    if (seats.update(connected)) showGameCubePlayers();
    for (int i = 0; i < CONTROLLERS; i++) {
        if (i == GAMEPAD) continue;
        int player = seats.player[i]; // Or -1, as there may be more controllers than players
        if (player >= 0) {
            held[player] |= keys[i];
            players |= connected[i] << player;
            if (is3ds(i)) playersOn3ds |= connected[i] << player;
            if (keys[i] || (connected[i] && lastUsed[player] < 0)) lastUsed[player] = i;
            if (!connected[i] && lastUsed[player] == i) lastUsed[player] = player || choices.playerOne == USES_REMOTE ? -1 : GAMEPAD;
        }
        if (i < 4) lightRemote(i, connected[i], player);
        if (is3ds(i)) seat3ds(i - FIRST_3DS, connected[i] ? player : -1);
    }
    seatSecondPad(connected[SECOND_PAD] ? seats.player[SECOND_PAD] : -1);
    describeSeats();
    return players;
}

// --- Batteries. The GamePad has its own light for that ---

int batteries[4] = { -1, -1, -1, -1 };

static bool weak[4]; // Players whose controller had a low battery when it was last there

static void checkBattery(int channel) {
    // Asks each Wii Remote or Pro Controller once a minute, the first time soon after it connects, and warns once
    static WPADInfo info[4];
    static int since[4];
    static bool warned[4];
    static volatile bool answered[4];
    if (!connected[channel]) {
        since[channel] = 0;
        batteries[channel] = -1;
        warned[channel] = false;
        answered[channel] = false;
        return;
    }
    if (seats.player[channel] >= 0) weak[seats.player[channel]] = warned[channel];
    if (++since[channel] % 3600 == 300 + channel * 60)
        WPADGetInfoAsync(WPADChan(channel), &info[channel], [](WPADChan c, WPADError error) { answered[c] = error == WPAD_ERROR_NONE; });
    if (!answered[channel]) return;
    answered[channel] = false;
    batteries[channel] = info[channel].batteryLevel; // From 0 to 4
    const int player = seats.player[channel];
    if (warned[channel] || player < 0 || (batteries[channel] > 1 && !info[channel].batteryLow)) return;
    warned[channel] = true;
    weak[player] = true;
    showMessage("Low battery", "This controller may turn off soon", 8, player);
}

static void sayWhoIsGone(uint32_t players, bool change) {
    // After a second, in case it's back. Player 1 goes on with the GamePad if that's what they chose
    static int goneFor[4];
    static bool had[4];
    static int kind[4]; // 0 is a remote, 1 has a cable, 2 is a 3DS, 3 a second GamePad
    for (int i = 0; i < CONTROLLERS; i++)
        if (connected[i] && seats.player[i] >= 0) kind[seats.player[i]] = i == SECOND_PAD ? 3 : is3ds(i) ? 2 : i >= 4;
    for (int i = choices.playerOne == USES_GAMEPAD; i < 4; i++) {
        const bool there = players >> i & 1;
        if (there || change) had[i] = there, goneFor[i] = 0;
        else if (had[i] && ++goneFor[i] == 60) {
            had[i] = false;
            showMessage("Controller disconnected",
                kind[i] == 1   ? "Plug it in again to play on"
                    : kind[i] == 2 ? "It joins again if its app is open"
                    : kind[i] == 3 ? "Turn it on again to play on"
                    : weak[i] ? "Its battery was low and may be empty"
                              : "Press a button on it to reconnect",
                8, i);
        }
    }
}

static void notePlayersThere(uint32_t players) {
    // The game doesn't hear of it when someone's controller is gone, as it would stop. A second passes first, in case it's back
    static int goneFor[4];
    for (int i = 0; i < 4; i++) {
        goneFor[i] = players >> i & 1 ? 0 : goneFor[i] + 1;
        if (!goneFor[i]) playersThere |= 1u << i;
        else if (goneFor[i] == 60) playersThere &= ~(1u << i);
    }
}

void updatePlayers() {
    testControllers();
    const bool inMenu = updateMenu(readControllers());
    uint32_t held[4] = {};
    const bool change = !inMenu && updateSeats();
    if (!inMenu) updateCapture();
    if (choices.playerOne != USES_REMOTE) {
        held[0] = gamepad;
        if (gamepad || lastUsed[0] < 0) lastUsed[0] = GAMEPAD;
    }
    uint32_t players = addRemotesAndPorts(held);
    for (int i = 0; i < 4; i++) checkBattery(i);
    sayWhoIsGone(players, change);
    players |= 1;
    // Each player with a controller has a GBA, which stays plugged in if the controller sleeps
    if (!test.choosesGbas) gbasPlugged = gbaPorts & (change ? players : gbasPlugged | players);
    if (!test.choosesGbas) notePlayersThere(players);
    testGbas();
    skipTime(-gbaTick()); // Their time isn't the game's
    for (int i = 0; i < 4; i++) {
        static uint32_t last[4], ignored[4]; // Buttons still held from the menu, until they're let go
        ignored[i] = (inMenu ? ~0u : ignored[i]) & held[i];
        const uint32_t own = late(i, held[i] & ~ignored[i] & (KEY_MENU - 1), inMenu);
        const uint32_t tested = testPress(i + 1).buttons, pressed = inMenu ? 0 : own | (tested & (KEY_MENU - 1));
        formationsWanted[i] = inMenu ? 0 : ((held[i] & ~ignored[i]) | tested) & FORMATIONS;
        gbaKeys(i, startIgnored ? pressed & ~8 : pressed);
        buttonPresses[i] += __builtin_popcount(pressed & ~last[i]);
        last[i] = pressed;
    }
    if (!inMenu) updateRumble(lastUsed);
    // A GBA is heard where it's seen, if that's the GamePad
    int heardFrom[4] = { gamepadIsFirst ? GAMEPAD : lastUsed[0], lastUsed[1], lastUsed[2], lastUsed[3] };
    if (secondPadPlayer >= 0) heardFrom[secondPadPlayer] = SECOND_PAD;
    updateGbaSound(heardFrom, inMenu);
}
