#include "choices.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "folder.h"
#include "test-script.h"

Choices choices;
static Choices kept; // As they are in the file

static const struct {
    const char *name;
    int Choices::*value;
    const char *words[4];
} lines[] = {
    { "picture", &Choices::sharp, { "original", "sharp" } },
    { "player1", &Choices::playerOne, { "gamepad", "remote", "gamecube", "3ds" } },
    { "gamepadshows", &Choices::wholeGame, { "gba", "game" } },
    { "secondpad", &Choices::secondPad, { "off", "on" } },
    { "rumble", &Choices::rumble, { "player1", "everyone", "whenhit" } },
    { "remotesound", &Choices::remoteSound, { "off", "on" } },
    { "3ds", &Choices::handhelds, { "off", "on" } },
    { "fps", &Choices::showSpeed, { "off", "on" } },
    { "laundry", &Choices::laundry, { "clean", "softener", "basket" } },
};

static bool oldFileSays(const char *path, const char *word) {
    // Before there was a menu, two of them had files of their own
    char first[20] = "";
    if (FILE *f = fopen(path, "r")) {
        if (fscanf(f, "%19s", first) != 1) first[0] = 0;
        fclose(f);
    }
    return !strcmp(first, word);
}

void readChoices() {
    if (test.on) { // Tests say it themselves, so that they always go alike
        choices.sharp = test.sharp;
        choices.wholeGame = test.wholeGame;
        choices.laundry = test.laundry;
        choices.handhelds = test.handheldAt != ~0u;
        return;
    }
    FILE *f = fopen(APP_FOLDER "choices.txt", "r");
    if (!f) {
        choices.sharp = !oldFileSays(APP_FOLDER "picture.txt", "smooth");
        choices.playerOne = oldFileSays(APP_FOLDER "controllers.txt", "remotes") ? USES_REMOTE : USES_GAMEPAD;
        return;
    }
    char name[20], word[20];
    while (fscanf(f, "%19s %19s", name, word) == 2) {
        if (!strcmp(name, "remotevolume")) choices.remoteVolume = std::clamp(atoi(word), 1, MOST_VOLUME);
        for (auto &l : lines)
            for (int i = 0; i < 4 && l.words[i]; i++)
                if (!strcmp(name, l.name) && !strcmp(word, l.words[i])) choices.*l.value = i;
    }
    fclose(f);
    choices.check();
    kept = choices;
}

void saveChoices() {
    if (test.on || !memcmp(&kept, &choices, sizeof(kept))) return; // The SD card needn't be written for nothing
    FILE *f = fopen(APP_FOLDER "choices.txt", "w");
    if (!f) return;
    for (auto &l : lines) fprintf(f, "%s %s\n", l.name, l.words[choices.*l.value]);
    fprintf(f, "remotevolume %d\n", choices.remoteVolume);
    if (!fclose(f)) kept = choices;
}
