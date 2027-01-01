// One app with two games on it: Four Swords Adventures and Navi Trackers. Each is a sealed part with everything of the app in it, made by
// setup/part.py, and both.cpp runs one after the other. Without BOTH in the Makefile there's only one part, and main.cpp starts it
#pragma once
#include <cstdint>

struct Handover { // What a game leaves for the next one, as in a GameCube's memory during a restart
    bool restarted;
    uint32_t code;
    uint8_t settings[32]; // At 80700000
    bool remotesOn; // The Wii Remotes stay connected from one game to the next
    int visit; // How often this game was started, from 1. Its logs go on from the second time
};
enum class Next { CLOSE, SAME, OTHER };

extern Handover handover;
extern bool bootsOther; // The game named another program for its restart
#ifdef PART
bool canLeave(); // Always true where the other game is there too
void leave(Next to) __attribute__((noreturn)); // On our own stack
#endif
