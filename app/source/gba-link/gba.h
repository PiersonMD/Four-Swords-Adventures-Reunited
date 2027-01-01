// Four emulated GBAs, each on a thread of its own, plugged into the game's controller ports
#pragma once
#include <cstdint>

extern uint32_t gbaPorts; // Which ports can have one, a bit each; set before startGbas
extern volatile uint32_t gbasPlugged; // Which of them the game can see
const char *startGbas(const char *bios); // Returns what went wrong, or null
void stopGbas();
int64_t gbaTick(); // Once per frame on the TV: lets each run another frame. Returns how long it waited (gbasTogether), in the clock's ticks

// The link. A command from the game is 1 byte (status, reset or read) or 5 (write), and at most one at a time for each port
void gbaSend(int port, const uint8_t *command, int size, uint32_t delayMicroseconds);
bool gbaAnswered(); // Without taking the answers
uint32_t gbaDone(); // The ports whose command was carried out since the last call
int gbaAnswer(int port, uint8_t *to, int size); // The bytes it gave back, 0 if the GBA wasn't listening
void gbaWait(uint32_t microseconds); // Until a command is done, or this long
uint32_t gbaKey(
    const uint8_t *challenge, int color, int speed, uint32_t length, uint32_t *second); // The sound chip's part of starting a GBA

void gbaKeys(int port, uint32_t held); // A, B, Select, Start, Right, Left, Up, Down, R, L from bit 0

// The screens
bool gbaInUse(int port); // It shows something of its own, and not just that the player should look at the TV
uint32_t *gbaPicture(int port); // The newest, 240 by 160 in rows of 256, ready for the graphics chip; null before the first
uint32_t gbaPictures(int port); // How many it has drawn
extern int gbaFirst; // The one on the GamePad, which is always drawn at full speed while in use, or -1
extern int gbaRest; // Frames not drawn after each that is, while the player is on the TV
extern int gbaRestInUse; // The same while their screen is in use, if the GBAs of its core take too long

// How Link's sprites are drawn for each player. Clothes: the four colors he's known by, and four others. Null to leave them.
// Block: instead of these, the 64 dots for a block of 8 by 8, each the number of a color from 1, or 0 for its own. Null if there are none for it
typedef const uint8_t *(*GbaBlock)(int player, const uint32_t *rows);
void gbaWear(const uint16_t (*clothes)[2][4], GbaBlock block, const uint16_t *const *colors);

// For the reports and tests
struct GbaStats {
    uint32_t frames, commands, unanswered, busyMicroseconds, drawn, pictureMicroseconds, turns;
    uint32_t known; // It runs the program whose waiting is skipped
};
GbaStats gbaStats(int port);
const char *gbaBlack(int port); // A GBA whose screen has been black for 3 seconds describes itself once; null if there's nothing new
void gbaRecord(const char *folder); // Saves what each GBA in use draws next
extern const char *gbaLogs; // The folder to log everything that reaches the GBAs to
extern bool gbasTogether; // The game waits for its GBAs, however slow they are
