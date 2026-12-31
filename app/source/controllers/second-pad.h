// A second GamePad. The system has had what it takes since it came out, but no game ever used it. It's an option, and without it nothing here does
// anything, as both GamePads get only half of the pictures then
#pragma once

extern bool twoPads; // The app was started with the option on
extern bool secondPadThere;

void startSecondPad(); // Before the graphics, as they need room for its pictures
void stopSecondPad();
void pairSecondPad(); // Once for each GamePad and console: shows what to enter on it
void updateSecondPad(bool heard, bool gone); // Once each frame: whether it said something, or the system says that there's none
