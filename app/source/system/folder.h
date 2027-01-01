// The app's folder on the SD card. Everything it reads or writes is in there
#pragma once
#ifdef TOGETHER // Navi Trackers in the folder of the main game
#define APP_NAME TOGETHER
#elif defined(GAME_PAL)
#define APP_NAME "four-swords-reunited-pal" // Beside the US one, as each has its own disc and save
#elif defined(GAME_NAVI)
#define APP_NAME "four-swords-reunited-navi"
#elif defined(GAME_JPN)
#define APP_NAME "four-swords-reunited-jpn"
#else
#define APP_NAME "four-swords-reunited"
#endif
#define APP_FOLDER "fs:/vol/external01/wiiu/apps/" APP_NAME "/"
// Files that each game has for itself. The options are for both
#if defined(TOGETHER) && defined(GAME_NAVI)
#define OWN_FILE(name) APP_FOLDER "navi-" name
#define SAVE_NAME "navi-save"
#else
#define OWN_FILE(name) APP_FOLDER name
#define SAVE_NAME "fsa-save"
#endif
