// The game's disc, which is an ISO file in the app's folder
#pragma once
#include <cstdint>
const char *openDisc(); // game.iso, or else the first ISO there. Returns what's wrong, or null
uint32_t readDisc(uint8_t *to, uint32_t length, uint32_t offset); // 1 if all of it was read
extern bool naviThere; // The other game can be started from the menu
#ifdef MENU_FOR_THREE
uint32_t useMenuFiles(uint8_t *list, uint32_t size, uint32_t most); // The menu's third choice: its pictures and its movie. Returns the new size
#endif
#ifdef NAVI_ENGLISH
void useEnglishFiles(uint8_t *list); // Changes the disc's list of files, so that the translated ones are read from english.bin
#endif
void discDone(); // Tells the game that what it asked for is done
extern volatile uint32_t discReads;
extern volatile double discBytes;
