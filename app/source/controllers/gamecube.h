// GameCube controllers through a USB adapter: what its reports mean, and which controller plays as which player.
// Nothing here needs the console
#pragma once
#include <cstdint>
#include <cstdlib>
#include <algorithm>

static const int ADAPTER_REPORT = 37; // 0x21, then nine bytes for each port

// The right stick or C-Stick chooses a formation: one of four directions, after the GBA's buttons and KEY_MENU
enum : uint32_t { FORMATION_UP = 0x20000, FORMATION_DOWN = 0x40000, FORMATION_LEFT = 0x80000, FORMATION_RIGHT = 0x100000,
    FORMATIONS = FORMATION_UP | FORMATION_DOWN | FORMATION_LEFT | FORMATION_RIGHT };
inline uint32_t formationKey(float x, float y) { // Pushed all the way is 1. Nothing in between two directions, as in the game
    const float across = x < 0 ? -x : x, along = y < 0 ? -y : y;
    if (std::max(across, along) < 0.5f || std::min(across, along) > std::max(across, along) * 0.414f) return 0;
    return across > along ? x > 0 ? FORMATION_RIGHT : FORMATION_LEFT : y > 0 ? FORMATION_UP : FORMATION_DOWN;
}

struct GameCubePort {
    bool there = false;
    int center[4], rest[2]; // Where the sticks and triggers are when let go, taken when it's plugged in
    uint32_t keys = 0; // GBA keys: A, B, Select, Start, Right, Left, Up, Down, R, L from bit 0, and the C-Stick's formation

    void read(const uint8_t *b) {
        // Bits 4 and 5 say there's a controller, with a wire or without
        if (!(b[0] & 0x30)) {
            there = false;
            keys = 0;
            return;
        }
        if (!there) {
            there = true;
            // One held while it's plugged in would be off by that much for good
            for (int i = 0; i < 4; i++) center[i] = abs(b[3 + i] - 128) < 40 ? b[3 + i] : 128;
            for (int i = 0; i < 2; i++) rest[i] = b[7 + i] < 70 ? b[7 + i] : 35;
        }
        uint32_t k = 0;
        if (b[1] & 0x01) k |= 1 << 0; // A
        if (b[1] & 0x02) k |= 1 << 1; // B
        if ((b[2] & 0x02) || (b[1] & 0x04)) k |= 1 << 2; // Z and X are Select
        if (b[2] & 0x01) k |= 1 << 3; // Start
        if (b[1] & 0x20) k |= 1 << 4;
        if (b[1] & 0x10) k |= 1 << 5;
        if (b[1] & 0x80) k |= 1 << 6;
        if (b[1] & 0x40) k |= 1 << 7;
        // Y is L, too. The triggers count well before their click at the end
        if ((b[2] & 0x04) || b[8] > rest[1] + 60) k |= 1 << 8;
        if ((b[2] & 0x08) || (b[1] & 0x08) || b[7] > rest[0] + 60) k |= 1 << 9;
        if (!(k & 0xF0)) {
            // The stick as eight equal directions
            int x = b[3] - center[0], y = b[4] - center[1], most = std::max(abs(x), abs(y));
            if (x * x + y * y > 35 * 35) {
                if (abs(x) * 1000 > most * 414) k |= x > 0 ? 1 << 4 : 1 << 5;
                if (abs(y) * 1000 > most * 414) k |= y > 0 ? 1 << 6 : 1 << 7;
            }
        }
        keys = k | formationKey((b[5] - center[2]) / 90.0f, (b[6] - center[3]) / 90.0f);
    }
};

// Wii Remotes are controllers 0-3, GameCube ports 4-7, the GamePad 8 and 3DS systems 9-12. A port is always the player with its own number; port 1 shares
// player 1 with the GamePad if that plays. A second GamePad is 13, and never player 1. A remote or 3DS keeps its player once it has one, also while it sleeps, unless a
// GameCube controller comes for it. If player 1 uses a 3DS, the first one that joins is player 1, and remotes start at 2
static const int GAMEPAD = 8, FIRST_3DS = 9, SECOND_PAD = 13, CONTROLLERS = 14;
inline bool is3ds(int i) { return i >= FIRST_3DS && i < SECOND_PAD; }
inline bool movesAround(int i) { return i < 4 || i >= FIRST_3DS; } // It has no player of its own

struct Seats {
    int player[CONTROLLERS] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    int first = 1; // The first player a remote may be: 1 if the GamePad is player 1

    bool handheldFirst = false; // Player 1 uses a 3DS

    void clear(int from, bool handheld = false) {
        first = from;
        handheldFirst = handheld;
        for (int &p : player) p = -1;
    }
    // Returns if a GameCube controller just got its player
    bool update(const bool *connected) {
        bool arrived = false;
        for (int i = 4; i < 8; i++) {
            if (connected[i] && player[i] < 0) arrived = true;
            player[i] = connected[i] ? i - 4 : -1;
        }
        for (int i = 0; i < CONTROLLERS; i++) {
            if (!movesAround(i) || !connected[i] || (player[i] >= 0 && !connected[4 + player[i]])) continue;
            int owner[4];
            for (int p = 0; p < 4; p++) owner[p] = connected[4 + p] ? 4 + p : -1;
            for (int k = 0; k < CONTROLLERS; k++)
                if (k != i && movesAround(k) && player[k] >= 0 && owner[player[k]] < 0) owner[player[k]] = k;
            int want = i + first, to = i < 4 && want < 4 && owner[want] < 0 ? want : -1; // Its own number if it can
            if (handheldFirst && is3ds(i) && (owner[0] < 0 || !connected[owner[0]])) {
                if (owner[0] >= 0) player[owner[0]] = -1; // It may come back as another one
                to = 0;
            }
            const int from = i == SECOND_PAD ? 1 : first;
            for (int p = from; p < 4 && to < 0; p++)
                if (owner[p] < 0) to = p;
            for (int p = from; p < 4 && to < 0; p++)
                if (!connected[owner[p]]) player[owner[p]] = -1, to = p; // Or one whose remote is off
            if (to >= 0) player[i] = to; // Else it goes on sharing its player, if it had one
        }
        return arrived;
    }
};
