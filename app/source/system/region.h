// Which release of the game this app is for. "make REGION=pal" defines GAME_PAL, and "make REGION=jpn" GAME_JPN. Navi Trackers is on the Japanese disc
#pragma once
#ifdef GAME_PAL
#define GAME_ID "G4SP01"
#define GAME_REGION "PAL"
void chooseSixtyHertz(); // Before the game starts
#elif defined(GAME_JPN) || defined(GAME_NAVI)
#define GAME_ID "G4SJ01"
#define GAME_REGION "Japanese"
#else
#define GAME_ID "G4SE01"
#define GAME_REGION "US"
#endif
