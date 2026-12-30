// The app's folder on the SD card. Everything it reads or writes is in there
#pragma once
#ifdef GAME_PAL
#define APP_NAME "four-swords-reunited-pal" // Beside the US one, as each has its own disc and save
#elif defined(GAME_JPN)
#define APP_NAME "four-swords-reunited-jpn"
#else
#define APP_NAME "four-swords-reunited"
#endif
#define APP_FOLDER "fs:/vol/external01/wiiu/apps/" APP_NAME "/"
