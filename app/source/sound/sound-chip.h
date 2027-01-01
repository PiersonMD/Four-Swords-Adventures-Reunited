// The parts of the GameCube's sound hardware the game talks to itself: its memory, its output and its messages.
// What its program does with the sounds is in sound.cpp
#pragma once
#include <cstdint>
uint8_t *soundMemory(); // The chip's 16 MB, or null if there's no room
extern uint64_t nextSoundBlock; // When the game has to deliver more, on its clock
bool soundBlockDue(uint64_t now); // Time for the next one, and the game has it ready
void startSoundBlock(); // The samples the game set up start playing
bool soundPartDone(); // The chip has something to say, as a part of a frame is mixed
void soundChipMessage(uint32_t *context); // Passes the chip's message on to the game
