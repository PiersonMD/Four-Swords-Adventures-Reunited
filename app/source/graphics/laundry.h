// "Link's Laundry" in the options menu: the four Links' clothes in other colors, or four others in their place
#pragma once
#include "gx_front.h"

const int CLEAN = 0, SOFTENED = 1, WRONG_BASKET = 2;
void startLaundry(Gx &g); // From then on it follows the choice
void changeLaundry(); // The choice is another one
const uint8_t *laundryMemory(uint32_t offset); // What's behind the addresses it gives to textures of its own, counted from the game's memory, or null
uint32_t laundryWritten(const void *from); // When it last wrote that, by writeCount, or 0 if it isn't its own
