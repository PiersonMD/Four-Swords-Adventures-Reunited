// What people choose in the options menu, remembered in choices.txt
#pragma once
enum PlayerOne { USES_GAMEPAD, USES_REMOTE, USES_GAMECUBE, USES_3DS }; // The last only while 3DS systems can join
enum Rumble { FOR_PLAYER_ONE, FOR_EVERYONE, WHEN_HIT }; // The first two also have explosions and the like
const int PAIR_SECOND_PAD = 2; // Only while the menu is open
const int MOST_VOLUME = 10;
struct Choices { // Each is the number of a word in choices.cpp and in the menu, but for the volume
    int sharp = true; // Pixel art with crisp pixels, or as smooth as on a GameCube
    int playerOne = USES_GAMEPAD; // Only the GamePad shows their GBA itself. With the others it's on the TV
    int wholeGame = false; // Such a GamePad shows the game, and their GBA only while it's in use, so that one can play without a TV
    int secondPad = false; // From the next start on
    int rumble = WHEN_HIT; // The game's own options turn it off
    int remoteSound = true; // GBA tunes on the Wii Remotes' speakers, or else on the TV
    int remoteVolume = MOST_VOLUME; // From 1
    int handhelds = false; // 3DS systems can join
    int showSpeed = false;
    int laundry = 0; // Which clothes the Links wear (laundry.h)

    int playerOneCount() const { return handhelds ? 4 : 3; } // How many of them there are to choose from
    void check() { if (playerOne >= playerOneCount()) playerOne = USES_GAMEPAD; }
};
extern Choices choices;
void readChoices();
void saveChoices();
