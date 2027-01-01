// Where some functions and variables of the game are on a GameCube. Most names come from fsa-decomp
#pragma once
#include <cstdint>
#ifdef GAME_PAL
#define AT(us, pal, jpn) pal
#elif defined(GAME_JPN) || defined(GAME_NAVI)
#define AT(us, pal, jpn) jpn
#else
#define AT(us, pal, jpn) us
#endif
#ifdef GAME_NAVI
#include "navi-names.h"
#else
namespace at {
    enum : uint32_t {
        // The system library
        OSInit = AT(0x8003FAC4, 0x8003FAFC, 0x8003FBA4),
        OSDisableScheduler = AT(0x80045254, 0x80045EE4, 0x8004532C),
        OSEnableScheduler = AT(0x80045294, 0x80045F24, 0x8004536C),
        __OSReschedule = AT(0x800457B0, 0x80046440, 0x80045888),
        OSSleepThread = AT(0x8004613C, 0x80046DCC, 0x80046214),
        OSWakeupThread = AT(0x80046228, 0x80046EB8, 0x80046300),
        DecrementerExceptionCallback = AT(0x80040738, 0x80040878, 0x80040818),
        OSExceptionTable = AT(0x8053A3F4, 0x80557734, 0x80531074),
        __init_user = AT(0x80046804, 0x80047494, 0x800468DC),
        idleContext = AT(0x804B5548, 0x804D2868, 0x804AC0C8), // The current context while no thread runs
        RunQueueBits = AT(0x8053A488, 0x805577D0, 0x80531108), // Which priorities have a thread ready
        __VIRetraceHandler = AT(0x8004B7DC, 0x8004C380, 0x8004B8B4),
        __ARHandler = AT(0x8005007C, 0x80050BE4, 0x80050154),
        __AIDHandler = AT(0x8004FAF0, 0x80050658, 0x8004FBC8),
        GXFinishInterruptHandler = AT(0x8005C0D8, 0x8005CC40, 0x8005C1B0),
        // The link to the GBAs
        __GBA = AT(0x804B9BA0, 0x804D6EC0, 0x804B0720),
        __GBAX01 = AT(0x80075D94, 0x80076920, 0x80075E74),
        controllerOf = AT(0x8008E328, 0x8008EEB4, 0x80094464), // Our names, also the next
        afterAskingForFormation = AT(0x8024AF2C, 0x802514DC, 0x802509D8),
        gbaChannels = AT(0x804DB798, 0x804F8AB8, 0x804F2EB0), // The game's record of each player's GBA, 0xE0 bytes each
        // The graphics library
        GXInitTexObjCI = AT(0x8005D92C, 0x8005E494, 0x8005DA04),
        GXLoadTexObj = AT(0x8005DC74, 0x8005E7DC, 0x8005DD4C),
        GXInitTlutObj = AT(0x8005DCC8, 0x8005E830, 0x8005DDA0),
        GXLoadTlut = AT(0x8005DD00, 0x8005E868, 0x8005DDD8),
        GXBegin = AT(0x8005C24C, 0x8005CDB4, 0x8005C324),
        __GXData = AT(0x8053B348, 0x80558688, 0x80531FC8),
        __GXSetSUTexRegs = AT(0x8005DFD4, 0x8005EB3C, 0x8005E0AC),
        __GXUpdateBPMask = AT(0x8005E988, 0x8005F4F0, 0x8005EA60),
        __GXSetGenMode = AT(0x8005C4E4, 0x8005D04C, 0x8005C5BC),
        __GXSetVCD = AT(0x8005A958, 0x8005B4C0, 0x8005AA30),
        __GXSetVAT = AT(0x8005B290, 0x8005BDF8, 0x8005B368),
        __GXCalculateVLim = AT(0x8005AA14, 0x8005B57C, 0x8005AAEC),
        __GXSendFlushPrim = AT(0x8005C31C, 0x8005CE84, 0x8005C3F4),
        // The game itself
        Dsp_Running_Start = AT(0x8003A500, 0x8003A660, 0x8003A5E0),
        soundWritten = AT(0x8053A2E4, 0x80557624, 0x80530F64), // Which of its three blocks of sound is being mixed, and which was played last
        soundPlayed = AT(0x8053A2E8, 0x80557628, 0x80530F68),
        main = AT(0x801344C0, 0x80138BB8, 0x8013A58C),
        setMapMatrix = AT(0x8013B3CC, 0x80140F70, 0x8014113C),
        mapMatrixOwner = AT(0x8053AB10, 0x80557E58, 0x805317C8), // Our names
        paletteNames = AT(0x8046F9F0, 0x8048AA58, 0x80482968),
        startStage = AT(0x8013665C, 0x8013B464, 0x8013C50C),
        stageOwner = AT(0x8053AAF8, 0x80557E40, 0x805317B0),
        caughtPlayer = AT(0x80539F80, 0x805572D0, 0x80530C50), // By a light in 4-3, or -1. The next guard made clears it
        playerPosition = AT(0x8023E724, 0x80244CD4, 0x802441F8),
        players = AT(0x8053AC90, 0x80557FD8, 0x80531948), // Where the list of the four Links is, once a level began
        // The game's program: its code, its data, and where memory after its variables begins
        codeStart = 0x80003100,
        dataStart = AT(0x8045BD00, 0x804764C0, 0x8045C8A0),
        dataEnd = AT(0x80544000, 0x80561700, 0x8053AC00),
        allocated = AT(0x80543FE8, 0x80561610, 0x8053AB70),
        firstStack = AT(0x80553F60, 0x80571600, 0x8054AB60),
        settings = AT(0x80529DEC, 0x8054540C, 0x804E436C), // Of the game's own options
        rumbleSetting = AT(0x246, 0x24B, 0x246), // Its place in them
        moviePlayer = AT(0x8052AAD0, 0x80546110, 0x804E5050), // What it knows about the movie, how far starting it is, and whom to call after each picture
        movieStep = AT(0x8053AEB8, 0x805581D8, 0x80531A98),
        movieCallback = AT(0x8053AE90, 0x805581B0, 0x80531A70),
        VISetPostRetraceCallback = AT(0x8004BA94, 0x8004C638, 0x8004BB6C),
#ifdef GAME_PAL
        picture50 = 0x804A52F4, // The settings for a TV of 50 Hz, and for one of 60 Hz
        picture60 = 0x804A5330,
        askedForHertz = 0x23D, // Among the settings: how far its question for 50 or 60 Hz is, and two that go with it
        hertzAnswered = 0x23C,
        hertzChosen = 0x22A,
#endif
    };
}
#endif
