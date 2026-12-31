// As on a GameCube controller, X is Select too, and Y is L.
// Reads the GamePad and the Wii Remotes as GBA buttons: A, B, Select, Start, Right, Left, Up, Down, R, L from bit 0,
// a click on a right stick as KEY_MENU, and its directions as a formation (gamecube.h)
#pragma once
#include <cstdint>
#include "gamecube.h"
#include "players.h"
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <vpad/input.h>

static uint32_t gamepadHeld = 0; // All the first one's buttons, as last read by gamepadKeys
static uint32_t gamepadKeys(int which, bool *heard = nullptr, bool *gone = nullptr) { // 0 or 1
    static uint32_t lasts[2];
    uint32_t &last = lasts[which], hold = 0;
    VPADStatus s;
    VPADReadError error;
    VPADRead(VPADChan(which), &s, 1, &error);
    if (heard) *heard = error == VPAD_READ_SUCCESS;
    if (gone) *gone = error == VPAD_READ_INVALID_CONTROLLER;
    if (error == VPAD_READ_NO_SAMPLES) return last;
    last = 0;
    if (error == VPAD_READ_SUCCESS) {
        static const uint32_t map[10] = { VPAD_BUTTON_A, VPAD_BUTTON_B, VPAD_BUTTON_MINUS | VPAD_BUTTON_X, VPAD_BUTTON_PLUS,
            VPAD_BUTTON_RIGHT | VPAD_STICK_L_EMULATION_RIGHT, VPAD_BUTTON_LEFT | VPAD_STICK_L_EMULATION_LEFT,
            VPAD_BUTTON_UP | VPAD_STICK_L_EMULATION_UP, VPAD_BUTTON_DOWN | VPAD_STICK_L_EMULATION_DOWN, VPAD_BUTTON_R, VPAD_BUTTON_L | VPAD_BUTTON_Y };
        hold = s.hold;
        last = hold & VPAD_BUTTON_STICK_R ? KEY_MENU : formationKey(s.rightStick.x, s.rightStick.y);
        for (int i = 0; i < 10; i++)
            if (hold & map[i]) last |= 1 << i;
    }
    if (!which) gamepadHeld = hold;
    return last;
}

static uint32_t remoteKeys(int channel, bool &connected) {
    // A Wii Remote sideways or with a Nunchuk, a Classic Controller or a Pro Controller
    static uint32_t last[4];
    static bool there[4];
    static const uint32_t sideways[10] = { WPAD_BUTTON_2, WPAD_BUTTON_1, WPAD_BUTTON_MINUS, WPAD_BUTTON_PLUS, WPAD_BUTTON_DOWN,
        WPAD_BUTTON_UP, WPAD_BUTTON_RIGHT, WPAD_BUTTON_LEFT, WPAD_BUTTON_B, WPAD_BUTTON_A };
    static const uint32_t upright[10] = { WPAD_BUTTON_A, WPAD_BUTTON_B, WPAD_BUTTON_MINUS, WPAD_BUTTON_PLUS, WPAD_BUTTON_RIGHT,
        WPAD_BUTTON_LEFT, WPAD_BUTTON_UP, WPAD_BUTTON_DOWN, WPAD_BUTTON_C, WPAD_BUTTON_Z };
    static const uint32_t nunchuk[10] = { 0, 0, 0, 0, WPAD_NUNCHUK_STICK_EMULATION_RIGHT, WPAD_NUNCHUK_STICK_EMULATION_LEFT,
        WPAD_NUNCHUK_STICK_EMULATION_UP, WPAD_NUNCHUK_STICK_EMULATION_DOWN, WPAD_NUNCHUK_BUTTON_C, WPAD_NUNCHUK_BUTTON_Z };
    static const uint32_t classic[10] = { WPAD_CLASSIC_BUTTON_A, WPAD_CLASSIC_BUTTON_B, WPAD_CLASSIC_BUTTON_MINUS | WPAD_CLASSIC_BUTTON_X, WPAD_CLASSIC_BUTTON_PLUS,
        WPAD_CLASSIC_BUTTON_RIGHT | WPAD_CLASSIC_STICK_L_EMULATION_RIGHT, WPAD_CLASSIC_BUTTON_LEFT | WPAD_CLASSIC_STICK_L_EMULATION_LEFT,
        WPAD_CLASSIC_BUTTON_UP | WPAD_CLASSIC_STICK_L_EMULATION_UP, WPAD_CLASSIC_BUTTON_DOWN | WPAD_CLASSIC_STICK_L_EMULATION_DOWN,
        WPAD_CLASSIC_BUTTON_R, WPAD_CLASSIC_BUTTON_L | WPAD_CLASSIC_BUTTON_Y };
    static const uint32_t pro[10] = { WPAD_PRO_BUTTON_A, WPAD_PRO_BUTTON_B, WPAD_PRO_BUTTON_MINUS | WPAD_PRO_BUTTON_X, WPAD_PRO_BUTTON_PLUS,
        WPAD_PRO_BUTTON_RIGHT | WPAD_PRO_STICK_L_EMULATION_RIGHT, WPAD_PRO_BUTTON_LEFT | WPAD_PRO_STICK_L_EMULATION_LEFT,
        WPAD_PRO_BUTTON_UP | WPAD_PRO_STICK_L_EMULATION_UP, WPAD_PRO_BUTTON_DOWN | WPAD_PRO_STICK_L_EMULATION_DOWN, WPAD_PRO_BUTTON_R,
        WPAD_PRO_BUTTON_L | WPAD_PRO_BUTTON_Y };
    KPADStatus s;
    KPADError error;
    if (KPADReadEx(KPADChan(channel), &s, 1, &error)) {
        const uint32_t *map = nullptr, *extra = nullptr;
        uint32_t hold = s.hold, extraHold = 0;
        switch (s.extensionType) {
            case WPAD_EXT_CORE:
            case WPAD_EXT_MPLUS: map = sideways; break;
            case WPAD_EXT_NUNCHUK:
            case WPAD_EXT_MPLUS_NUNCHUK:
                map = upright;
                extra = nunchuk;
                extraHold = s.nunchuk.hold;
                break;
            case WPAD_EXT_CLASSIC:
            case WPAD_EXT_MPLUS_CLASSIC:
                map = classic;
                hold = s.classic.hold;
                break;
            case WPAD_EXT_PRO_CONTROLLER:
                map = pro;
                hold = s.pro.hold;
                break;
        }
        there[channel] = map;
        last[channel] = map == pro && (hold & WPAD_PRO_BUTTON_STICK_R) ? KEY_MENU
            : map == pro     ? formationKey(s.pro.rightStick.x, s.pro.rightStick.y)
            : map == classic ? formationKey(s.classic.rightStick.x, s.classic.rightStick.y)
                             : 0;
        for (int i = 0; map && i < 10; i++)
            if ((hold & map[i]) || (extra && (extraHold & extra[i]))) last[channel] |= 1 << i;
    }
    else if (error == KPAD_ERROR_INVALID_CONTROLLER) {
        there[channel] = false;
        last[channel] = 0;
    }
    connected = there[channel];
    return last[channel];
}
