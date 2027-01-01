#include "ports.h"
#include "game-names.h"
#include "gamecube.h"
#include "gba.h"
#include "players.h"
#include "system.h"
#include "test-script.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vpad/input.h>

typedef void (*PortCallback)(uint32_t port, uint32_t problems, uint32_t *context);
static struct {
    uint8_t *to;
    uint32_t size;
    PortCallback done;
} asked[4]; // What the game waits to hear
static uint32_t answered = 0; // Ports, a bit each

void checkPorts() {
    if (!gbaPorts) return;
    if (uint32_t ports = gbaDone()) {
        answered |= ports;
        raiseInterrupt(PORTS);
    }
}

void answerPorts(uint32_t *context) {
    const uint32_t NO_ANSWER = 8;
    for (uint32_t i = 0; i < 4; i++)
        if (answered >> i & 1) {
            answered &= ~(1u << i);
            PortCallback done = asked[i].done;
            asked[i].done = nullptr; // The game may ask the next thing right away
            uint32_t problems = gbaAnswer(i, asked[i].to, asked[i].size) ? 0 : NO_ANSWER;
            if (done) done(i, problems, context);
        }
}

bool portsWait() { return asked[0].done || asked[1].done || asked[2].done || asked[3].done; }

bool gbasBusy() {
#ifdef GAME_NAVI
    return false;
#endif
    for (uint32_t i = 0; i < 4; i++) {
        const uint8_t *channel = (uint8_t *)gameAddress(at::gbaChannels) + i * 0xE0;
        const bool swapping = channel[0xD1], linked = *(uint32_t *)(channel + 0x20) == 10;
        if ((gbasPlugged >> i & 1) && swapping && linked) return true;
    }
    return false;
}

// Without GBAs the GamePad is a GameCube controller: buttons, two sticks and two triggers, then an error if there's none
static const int CONTROLLER = 12;
static const uint8_t NO_CONTROLLER = 0xFF;
enum { PAD_R = 0x20, PAD_L = 0x40 };
static void readGamePad(uint8_t *status) {
    memset(status, 0, CONTROLLER * 4);
    for (int i = 1; i < 4; i++) status[i * CONTROLLER + 10] = NO_CONTROLLER;
    if (gbaPorts & 1) {
        status[10] = NO_CONTROLLER;
        return;
    }

    static VPADStatus pad = {};
    VPADReadError error;
    VPADStatus now;
    if (VPADRead(VPAD_CHAN_0, &now, 1, &error) > 0 && error == VPAD_READ_SUCCESS) pad = now;
    else if (error == VPAD_READ_INVALID_CONTROLLER) memset(&pad, 0, sizeof(pad));

    static const uint32_t names[][2] = { { VPAD_BUTTON_LEFT, 1 }, { VPAD_BUTTON_RIGHT, 2 }, { VPAD_BUTTON_DOWN, 4 }, { VPAD_BUTTON_UP, 8 },
        { VPAD_BUTTON_ZR, 0x10 }, { VPAD_BUTTON_R, PAD_R }, { VPAD_BUTTON_L, PAD_L }, { VPAD_BUTTON_A, 0x100 }, { VPAD_BUTTON_B, 0x200 },
        { VPAD_BUTTON_X, 0x400 }, { VPAD_BUTTON_Y, 0x800 }, { VPAD_BUTTON_PLUS, 0x1000 } };
    TestPress pressed = testPress(0);
    uint32_t buttons = pressed.buttons;
    for (auto &n : names)
        if (pad.hold & n[0]) buttons |= n[1];
    auto stick = [](float v, int more = 0) { return std::clamp(int(v * 100) + more, -100, 100); };
    if (startIgnored) buttons &= ~0x1000;
    *(uint16_t *)status = buttons;
    status[2] = stick(pad.leftStick.x, pressed.x);
    status[3] = stick(pad.leftStick.y, pressed.y);
    status[4] = stick(pad.rightStick.x);
    status[5] = stick(pad.rightStick.y);
    status[6] = buttons & PAD_L ? 255 : 0;
    status[7] = buttons & PAD_R ? 255 : 0;
}

bool startIgnored = false;
static void watchPrison() {
    // Whoever is caught in 4-3 wakes up in prison. If Start is pressed in the one picture where that room is being filled, the game leaves
    // out the Links, the guard and the bars. So nobody can pause from being caught until a second after coming there. Whoever is caught
    // can't move, so they're there once they're suddenly somewhere else
#ifdef GAME_NAVI
    return;
#endif
    static bool before = false, there;
    static uint32_t until;
    static float x, y;
    const uint32_t player = gameWord(at::caughtPlayer);
    const bool caught = player < 4;
    if (caught && (startIgnored || !before)) {
        const float *now = game<const float *>(at::playerPosition, player);
        if (!before) {
            startIgnored = true;
            there = false;
            until = videoFrames + 900; // Should they never get there
        } else if (now && !there && std::max(std::abs(now[0] - x), std::abs(now[1] - y)) > 24) {
            there = true;
            until = videoFrames + 60;
            if (test.on) note("In prison at %u", (unsigned)videoFrames);
        }
        if (now) x = now[0], y = now[1];
    }
    before = caught;
    if (startIgnored && int32_t(videoFrames - until) >= 0) {
        startIgnored = false;
        if (test.on) note("Start works again at %u", (unsigned)videoFrames);
    }
}

extern "C" {
uint32_t game_PADInit() { return 1; }
uint32_t game_PADReset(uint32_t) { return 1; }
uint32_t game_PADRecalibrate(uint32_t) { return 1; }
uint32_t game___PADDisableRecalibration(uint32_t) { return 0; }
void game_PADSetAnalogMode() {}
uint32_t game_PADRead(uint8_t *status) {
    watchPrison();
    onOurStack(readGamePad, status);
    return 0x80000000; // The first can rumble
}

uint32_t game_fn_8030A308(const uint8_t *pads, int port) {
    // Whether this player has a GBA. The game asks that before it lets the C-Stick choose a formation, as whoever has a GBA has none.
    // There it hears that they have a GameCube controller instead, with the C-Stick pushed, and all its other rules for that go on
    if (port < 0 || port > 3) return 0;
    const uint32_t GBA = 0x40000;
    const bool has = *(const uint32_t *)(pads + 0xC4 + port * 4) == GBA && !pads[0xD4 + port] && pads[0xD8 + port] == 1;
    if (!has || !formationsWanted[port] || __builtin_return_address(0) != gameAddress(at::afterAskingForFormation)) return has;
    uint8_t *controller = game<uint8_t *>(at::controllerOf, port);
    if (!controller) return has;
    const uint32_t to = formationsWanted[port];
    *(float *)(controller + 0x60) = 1; // How far the C-Stick is pushed, and where: a whole turn is 65536, and down is 0
    *(int16_t *)(controller + 0x64) = to & FORMATION_UP ? -0x8000 : to & FORMATION_LEFT ? -0x4000 : to & FORMATION_RIGHT ? 0x4000 : 0;
    return 0;
}

uint32_t game_SIProbe(uint32_t port) {
    const uint32_t GBA = 0x40000, CONTROLLER_THERE = 0x09000000, NOTHING_THERE = 8;
    if (gbasPlugged >> port & 1) return GBA;
    return port ? NOTHING_THERE : CONTROLLER_THERE;
}
void game_SIGetTypeAsync(uint32_t port, void (*done)(uint32_t, uint32_t)) { done(port, game_SIProbe(port)); }
uint32_t game_SITransfer(
    uint32_t port, const uint8_t *command, uint32_t size, uint8_t *to, uint32_t room, PortCallback done, uint64_t delay) {
    if (!(gbasPlugged >> port & 1) || asked[port].done) return 0;
    asked[port] = { to, room, done };
    onOurStack(gbaSend, port, command, size, uint32_t(delay * 4000000 / BUS_SPEED)); // In microseconds
    return 1;
}

void game___GBAX02(uint32_t port, const uint8_t *challenge) {
    // The sound chip worked out the keys for sending a program to a GBA
    uint32_t *gba = &gameWord(at::__GBA + port * 0x100), *boot = gba + 16, *keys = (uint32_t *)gba[62], second;
    keys[8] = gbaKey(challenge, boot[0], boot[1], boot[3], &second);
    keys[9] = second;
    game(at::__GBAX01, port, 0u); // Goes on with the sending
}
}
