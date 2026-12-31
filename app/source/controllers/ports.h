// The GameCube's four controller ports, as the game sees them: a GBA for each player, or a controller in the first
#pragma once
#include <cstdint>
void checkPorts(); // Raises an interrupt if a GBA has answered
void answerPorts(uint32_t *context); // Gives the game those answers
bool portsWait(); // The game waits for an answer
bool gbasBusy(); // The game is still swapping screens and buttons with them for this frame
extern bool startIgnored; // While the prison of 4-3 loads
