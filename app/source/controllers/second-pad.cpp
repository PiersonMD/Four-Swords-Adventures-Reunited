#include "second-pad.h"
#include <cstdio>
#include <gx2/display.h>
#include <nn/ccr.h>
#include <nsysccr/cdc.h>
#include <proc_ui/procui.h>
#include "choices.h"
#include "system.h"
#include "test-script.h"
#include "tv.h"

bool twoPads = false, secondPadThere = false;
static bool allowed = false, pairing = false;

// WHBGfxInit asks this for how many GamePads it has to make room, and would only hear of one that's connected already
extern "C" GX2DrcRenderMode __real_GX2GetSystemDRCMode();
extern "C" GX2DrcRenderMode __wrap_GX2GetSystemDRCMode() { return twoPads ? GX2_DRC_RENDER_MODE_DOUBLE : __real_GX2GetSystemDRCMode(); }

static void allow() {
    uint8_t now = 1;
    if (allowed || (!CCRCDCGetMultiDrc(&now) && now == 2)) return; // A plugin may have done it, and then it stays
    const int error = CCRCDCSetMultiDrc(2);
    allowed = !error;
    note("Two GamePads allowed: %d", error);
}

static void endPairing() {
    if (!pairing) return;
    CCRSysStopPairing();
    CCRSysExit();
    pairing = false;
}

void stopSecondPad() {
    // The rest of the system only knows one
    endPairing();
    secondPadThere = false;
    if (!allowed) return;
    CCRCDCDrcState state = {};
    state.state = CCR_CDC_DRC_STATE_SLEEP; // It turns off
    CCRCDCSysSetDrcState(CCR_CDC_DESTINATION_DRC1, &state);
    CCRCDCSetMultiDrc(1);
    allowed = false;
}

void startSecondPad() {
    twoPads = choices.secondPad || test.secondPadAt != ~0u;
    if (!twoPads) return;
    allow();
    // Around the graphics, which come and go at 100
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, [](void *) -> uint32_t { return allow(), 0; }, nullptr, 90);
    ProcUIRegisterCallback(
        PROCUI_CALLBACK_RELEASE,
        [](void *) -> uint32_t {
            stopSecondPad();
            noteStep("  HOME: second GamePad let go");
            return 0;
        },
        nullptr, 105);
}

void pairSecondPad() {
    static const int SECONDS = 120;
    static const char *const symbols[4] = { "Spade", "Heart", "Diamond", "Club" };
    if (pairing) return;
    uint32_t pin = 0;
    CCRSysInit();
    pairing = true;
    int error = CCRSysGetPincode(&pin);
    if (!error) error = CCRSysStartPairing(1, SECONDS);
    note("Pairing a second GamePad: %d", error);
    if (error) {
        endPairing();
        showMessage("The GamePad couldn't be paired", "Try again from the options", 8);
        return;
    }
    const auto symbol = [&](int unit) { return symbols[pin / unit % 10 & 3]; };
    char text[64];
    snprintf(text, sizeof(text), "%s, %s, %s, %s", symbol(1000), symbol(100), symbol(10), symbol(1));
    showMessage(text, "Press SYNC on the second GamePad, then enter these", SECONDS);
}

static void updatePairing() {
    if (!pairing) return;
    const CCRSysPairingState state = CCRSysGetPairingState();
    if (state == CCR_SYS_PAIRING_IN_PROGRESS) return;
    note("Pairing ended: %d", state);
    endPairing();
    if (state == CCR_SYS_PAIRING_FINISHED) showMessage("Second GamePad paired", "It connects by itself from now on", 6);
    else showMessage("The GamePad wasn't paired", "Try again from the options", 8);
}

void updateSecondPad(bool heard, bool gone) {
    static int silentFor = 0;
    if (!twoPads) return;
    updatePairing();
    if (test.secondPadAt != ~0u) {
        secondPadThere = graphicsFrames >= test.secondPadAt;
        return;
    }
    silentFor = heard ? 0 : silentFor + 1;
    const bool there = heard || (secondPadThere && !gone && silentFor < 60);
    if (there != secondPadThere) note("Second GamePad %s", there ? "connected" : "gone");
    secondPadThere = there;
}
