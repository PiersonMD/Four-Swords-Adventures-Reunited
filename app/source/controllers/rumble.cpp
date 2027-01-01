#include "rumble.h"
#include <cstring>
#include <padscore/wpad.h>
#include <proc_ui/procui.h>
#include <vpad/input.h>
#include "adapter.h"
#include "choices.h"
#include "game-names.h"
#include "gamecube.h"
#include "system.h"
#include "test-script.h"

uint32_t rumbles = 0, shakes = 0, hits[4];
static volatile bool wanted = false; // By the game, which says it again and again
static volatile int atLeast =
    0; // Frames that it still lasts. The game's patterns have pulses of a single one, too short for some controllers
static uint32_t rumbling = 0; // Controllers, a bit each
static int padFor[2]; // Frames since each GamePad was told

static void rumbleGamepad(int which, bool on) {
    // It gets a pattern of at most 120 parts, about a second, so a longer one has to be sent again
    static uint8_t pattern[15];
    memset(pattern, 0xFF, sizeof(pattern));
    if (on) VPADControlMotor(VPADChan(which), pattern, 120);
    else VPADStopMotor(VPADChan(which));
    padFor[which] = 0;
}

static void rumble(uint32_t which) {
    const uint32_t changed = which ^ rumbling;
    for (int i = 0; i < 4; i++)
        if (changed >> i & 1) WPADControlMotor(WPADChan(i), which >> i & 1);
    for (int i = 0; i < 2; i++) {
        const int bit = i ? SECOND_PAD : GAMEPAD, on = which >> bit & 1;
        if ((changed >> bit & 1) || (on && ++padFor[i] >= 30)) rumbleGamepad(i, on);
    }
    adapterRumble(which >> 4 & 15);
    if (which && !rumbling) rumbles++;
    rumbling = which;
}

void startRumble() {
    ProcUIRegisterCallback(
        PROCUI_CALLBACK_RELEASE,
        [](void *) -> uint32_t {
            stopRumble();
            return 0;
        },
        nullptr, 40);
}

// --- Hits. The game doesn't say who its rumble is for, so this looks at whose hearts went down ---

static int hitFor[4]; // Frames that each player's hit still rumbles
static int sinceHit = 1000; // Frames since anyone's

static void lookForHits() {
#ifdef GAME_NAVI
    return;
#endif
    struct Seen {
        uint32_t link;
        int hearts;
    };
    static Seen before[4];
    const uint32_t list = gameWord(at::players);
    const bool allowed = ((const uint8_t *)gameAddress(at::settings))[at::rumbleSetting];
    if (sinceHit < 1000) sinceHit++;
    for (int i = 0; i < 4; i++) {
        if (hitFor[i]) hitFor[i]--;
        const uint32_t link = list ? *(uint32_t *)(list + 4 + i * 4) : 0;
        // A Link that follows another has the other's hearts. So whoever plays with several feels it for all of them
        if (!link || !*(uint8_t *)(link + 0xCAC) || *(int *)(link + 0xD60) >= 0) {
            before[i] = {};
            continue;
        }
        const Seen now = { link, *(int *)(link + 0xBFC) }; // In quarters
        const int lost = before[i].link == link ? before[i].hearts - now.hearts : 0;
        before[i] = now;
        if (lost <= 0) continue;
        sinceHit = 0;
        hits[i]++;
        if (allowed) hitFor[i] = lost < 4 ? 20 : 40;
    }
}

void updateRumble(const int *controllers) {
    static bool forHit = false, shook = false; // The game's own rumble is for a hit, which is felt by that player only
    lookForHits();
    const bool on = wanted || atLeast > 0;
    if (atLeast > 0) atLeast = atLeast - 1;
    if (!on) forHit = false;
    else if (sinceHit < 4) forHit = true;
    const bool shake = on && !forHit;
    if (shake && !shook) shakes++;
    shook = shake;
    uint32_t which = 0;
    for (int i = 0; i < 4; i++) {
        const bool feels = choices.rumble != FOR_PLAYER_ONE || i == 0;
        if (feels && ((shake && choices.rumble != WHEN_HIT) || hitFor[i] || testRumble()) && controllers[i] >= 0) which |= 1u << controllers[i];
    }
    rumble(which);
}
void stopRumble() { rumble(0); }

extern "C" void game_PADControlMotor(uint32_t port, uint32_t command) {
    const uint32_t START = 1;
    if (port) return;
    if (command == START && !wanted) atLeast = 2;
    wanted = command == START;
}
