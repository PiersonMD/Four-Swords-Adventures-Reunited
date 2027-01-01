// Four Swords Adventures on the Wii U: starts everything, runs the game, and closes when the HOME menu says so
#include <csetjmp>
#include <malloc.h>
#include <coreinit/thread.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <gx2/event.h>
#include <proc_ui/procui.h>
#include <whb/log.h>
#include <whb/log_console.h>
#include <whb/proc.h>
#include <whb/sdcard.h>
#include "adapter.h"
#include "both.h"
#include "card.h"
#include "choices.h"
#include "commands.h"
#include "crash.h"
#include "disc.h"
#include "folder.h"
#include "gba.h"
#include "draw.h"
#include "tv.h"
#include "log.h"
#include "movies.h"
#include "players.h"
#include "report.h"
#include "rumble.h"
#include "sound.h"
#include "gba-sound.h"
#include "handhelds.h"
#include "second-pad.h"
#include "sound-chip.h"
#include "system.h"
#include "test-script.h"

static volatile bool released = false; // The system has the screens
static jmp_buf closing; // The game never returns, so closing the app jumps out of it
Handover handover = {};
bool bootsOther = false;
#ifdef PART
bool canLeave() { return true; }
void leave(Next to) {
    noteStep(to == Next::OTHER ? "8 going to the other game" : "8 starting anew");
    longjmp(closing, 1 + int(to));
}
#endif

static void restOthers() {
    // On 2026-12-30 Navi Trackers froze here on a console, less than two seconds after its reports, which it wrote every 16 seconds, had been
    // written. So nothing writes files or stops the game's thread while the screens go, and no picture is on its way to them
    if (!restWork(3000)) noteStep("  HOME: the reports or the save DIDN'T END");
    GX2DrawDone();
    if (!waitForScreens()) noteStep("  HOME: the last picture ISN'T SHOWN");
    noteStep("  HOME: nothing more is drawn");
}

bool tick() {
    // Under the HOME menu the screens belong to the system, and drawing anything would hang the console. So stay here until
    // they're back, or until the app is closed
    static bool away = false;
    while (true) {
        // Not WHBProcIsRunning: it doesn't tell when the screens have to go. Until 2026-12-26 the game went on for a moment after the system
        // had heard that everything was drawn, and the console sometimes hung when the HOME button was pressed
        const ProcUIStatus status = ProcUIProcessMessages(TRUE);
        if (status == PROCUI_STATUS_EXITING || test.closes) {
            allowWork();
            ProcUIShutdown();
            noteStep("9 closing");
            longjmp(closing, 1);
        }
        if (status == PROCUI_STATUS_IN_FOREGROUND && !released) break;
        if (status == PROCUI_STATUS_RELEASE_FOREGROUND) {
            restOthers();
            ProcUIDrawDoneRelease(); // They go in the next turn, which only comes back when they do, or to close
        }
        away = true;
    }
    if (graphicsFrames >= test.screensAwayAt) {
        test.screensAwayAt = ~0u;
        away = true;
        restOthers();
        handheldsLeave(nullptr);
        note("Screens given back and taken again: %s", screenAway() ? "fine" : "failed");
        handheldsReturn(nullptr);
    }
    if (away) {
        allowWork();
        drawAnew();
        noteStep("  back from it");
    }
    const bool was = away;
    away = false;
    return was;
}

static void noteLeaving() {
    // What happens between the HOME button and its menu, between the parts that do something then, in case one of them hangs
    static const struct {
        int order;
        const char *step;
    } steps[] = { { 1, "  HOME: the screens have to go" }, { 45, "  HOME: rumble stopped" }, { 60, "  HOME: sound stopped" },
        { 110, "  HOME: graphics let go" } };
    for (auto &s : steps)
        ProcUIRegisterCallback(
            PROCUI_CALLBACK_RELEASE,
            [](void *step) -> uint32_t {
                noteStep((const char *)step);
                return 0;
            },
            (void *)s.step, s.order);
    // Until everything is back
    ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, [](void *) -> uint32_t { return released = true, 0; }, nullptr, 2);
    ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, [](void *) -> uint32_t { return released = false, 0; }, nullptr, 210);
}

static void startSystem() {
#ifndef PART // Or both.cpp has done these
    WHBMountSdCard();
#endif
    noteStep("1 card ready");
#ifndef PART
    WHBProcInit();
#endif
    noteStep("2 connected to the system");
    if (!handover.remotesOn) {
        KPADInit();
        WPADEnableURCC(TRUE); // Pro Controllers
        handover.remotesOn = true;
    }
    noteStep("3 Wii Remotes started");
    startAdapter();
    noteStep("4 GameCube adapter allowed");
    startLog();
}

static const char *findFiles() {
    // What's wrong with the files that people have to bring themselves, or null
    if (const char *problem = openDisc()) return problem;
    FILE *bios = fopen(APP_FOLDER "gba_bios.bin", "rb");
    if (!bios) return "There's no gba_bios.bin on the SD card.";
    fseek(bios, 0, SEEK_END);
    long size = ftell(bios);
    fclose(bios);
    return size == 16384 ? nullptr : "gba_bios.bin isn't a GBA BIOS. That is exactly 16 KB.";
}

static void showProblem(const char *problem) {
    // On the TV and the GamePad, until the app is closed from the HOME menu
    WHBLogConsoleInit();
    WHBLogConsoleSetColor(0x20304000);
    note("%s", problem);
    WHBLogPrint("");
    WHBLogPrint("The app's folder on the SD card is wiiu/apps/" APP_NAME ".");
    WHBLogPrint("It has to contain your ISO of the game and gba_bios.bin.");
    WHBLogPrint("Press the HOME button to close this.");
    while (WHBProcIsRunning()) {
        WHBLogConsoleDraw();
        OSSleepTicks(OSMillisecondsToTicks(50));
    }
    WHBLogConsoleFree();
}

static bool startParts() {
    watchForCrashes();
    noteStep("5 files found");
    readTestScript();
    readChoices();
    startSecondPad();
    if (!startDrawing(gx)) {
        note("The graphics couldn't start");
        return false;
    }
    noteStep("6 graphics started");
    drawSharp(choices.sharp);
    showSpeed = choices.showSpeed;
#ifdef CHECK_PICTURES
    if (test.replays) replayPictures(test.replays);
#endif
    startRumble();
    noteLeaving();
    startCard();
    startMovies();
    if (!startSound(soundMemory())) note("The sound couldn't start");
    else startGbaSound();
    if (gbaPorts)
        if (const char *wrong = startGbas(APP_FOLDER "gba_bios.bin")) note("%s", wrong);
    startHandhelds();
    if (!setUpGame()) return false;
    startReports();
    noteStep("7 game loaded, starting it");
    return true;
}

// In this order, as anything else might hang the console
static void stopControllers(bool closes) {
    stopRumble();
    stopAdapter();
    if (closes) KPADShutdown();
    noteStep("13 controllers let go");
}

static void stopParts(bool closes) {
    stopReports();
    noteStep("  reports stopped");
    stopHandhelds();
    noteStep("  3DS network closed");
    stopGbas();
    noteStep("10 GBAs stopped");
    stopMovies();
    stopCard();
    noteStep("11 save written");
    stopGbaSound();
    stopSound();
    noteStep("12 sound stopped");
    stopControllers(closes);
    stopDrawing(closes);
    stopSecondPad();
    noteStep("  graphics stopped");
    stopWatching(); // Last, so that a crash in any of these gets reported
}

static void stopSystem() {
    noteStep("14 closed");
#ifndef PART
    WHBUnmountSdCard();
    WHBProcShutdown();
#endif
}

#ifdef PART
extern "C" int PART(Handover *given) {
    handover = *given;
#else
int main(int, char **) {
#endif
    startSystem();
#ifdef PART
    note("Start %d of this game, %u KB of memory in use", handover.visit, unsigned(mallinfo().uordblks / 1024));
#endif
    if (const char *problem = findFiles()) {
        showProblem(problem);
        stopControllers(true);
        stopSystem();
        return 0;
    }
    const int left = setjmp(closing);
    if (!left) {
        if (startParts()) runGame();
        while (true) { // Something couldn't start. The log says what
            tick();
            OSSleepTicks(OSMillisecondsToTicks(16));
        }
    }
    stopParts(left == 1);
#ifdef PART
    *given = handover;
    if (left > 1) {
        noteStep("  put away");
        return left - 1;
    }
#endif
    stopSystem();
    return 0;
}
