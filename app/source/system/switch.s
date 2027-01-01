# Moving between the game's threads, and between the game's stack and ours
.text
.global game_OSSaveContext, game_OSLoadContext, hostCall, startGame
# An OSContext: registers at 0, CR 80, LR 84, CTR 88, XER 8C, floats at 90, FPSCR 190, PC 198, MSR 19C, state 1A2, paired halves 1C8
# Threads only change in function calls, so the registers that calls may change don't matter
game_OSSaveContext:
    stmw 13,52(3)
    stw 1,4(3)
    stw 2,8(3)
    mfcr 0
    stw 0,0x80(3)
    mflr 0
    stw 0,0x84(3)
    stw 0,0x198(3)
    li 0,1
    stw 0,12(3)
    lis 4,interruptsOn@ha
    lwz 4,interruptsOn@l(4)
    slwi 4,4,15
    stw 4,0x19C(3)
    lhz 4,0x1A2(3)
    ori 4,4,1
    sth 4,0x1A2(3)
    .irp n,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    stfd \n,(0x90+8*\n)(3)
    psq_st \n,(0x1C8+8*\n)(3),0,0
    .endr
    mffs 0
    stfd 0,0x190(3)
    li 3,0
    blr
game_OSLoadContext:
    lwz 4,0x198(3)
    cmplwi 4,0
    bne 2f
    # Nowhere to go: say which thread it is instead of crashing without a trace
    mr 4,3
    lis 3,emptyContext@ha
    la 3,emptyContext@l(3)
    lis 1,hostStack@ha
    lwz 1,hostStack@l(1)
    bl hostCall
2:  lhz 4,0x1A2(3)
    andi. 5,4,1
    beq 1f
    lfd 0,0x190(3)
    mtfsf 0xFF,0
    .irp n,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    psq_l \n,(0x1C8+8*\n)(3),0,0
    lfd \n,(0x90+8*\n)(3)
    .endr
1:  rlwinm 4,4,0,31,29
    sth 4,0x1A2(3)
    lwz 4,0x19C(3)
    rlwinm 4,4,17,31,31
    lis 5,interruptsOn@ha
    stw 4,interruptsOn@l(5)
    lwz 0,0x80(3)
    mtcr 0
    lwz 0,0x84(3)
    mtlr 0
    lwz 0,0x198(3)
    mtctr 0
    lmw 13,52(3)
    lwz 1,4(3)
    lwz 2,8(3)
    lwz 4,16(3)
    lwz 5,20(3)
    lwz 6,24(3)
    lwz 3,12(3)
    bctr

# hostCall(function, up to 4 arguments): runs one of our functions on our own stack, since the game's are small
hostCall:
    mflr 0
    stw 0,4(1)
    lis 12,hostStack@ha
    lwz 12,hostStack@l(12)
    stw 1,0(12)
    mr 1,12
    mtctr 3
    mr 3,4
    mr 4,5
    mr 5,6
    mr 6,7
    bctrl
    lwz 1,0(1)
    lwz 0,4(1)
    mtlr 0
    blr

# oldMovie: the game's own decoder of movie pictures, whose first instruction now leads to ours
.ifdef GAME_PAL
.set OLD_MOVIE, 0x421FC4
.endif
.ifdef GAME_JPN
.set OLD_MOVIE, 0x355504
.endif
.ifndef OLD_MOVIE
.set OLD_MOVIE, 0x42A958
.endif
.global oldMovie
oldMovie:
    stwu 1,-32(1)
    lis 12,game_code+OLD_MOVIE@ha
    addi 12,12,game_code+OLD_MOVIE@l
    mtctr 12
    bctr

# oldStop: how the game ends a movie, whose first instruction leads to ours as well
.ifdef GAME_PAL
.set OLD_STOP, 0x41C944
.else
.ifdef GAME_JPN
.set OLD_STOP, 0x34FE84
.else
.set OLD_STOP, 0x4252D8
.endif
.endif
.global oldStop
oldStop:
    stwu 1,-16(1)
    lis 12,game_code+OLD_STOP@ha
    addi 12,12,game_code+OLD_STOP@l
    mtctr 12
    bctr

.ifdef GAME_PAL
# oldTitle: a step of the game's title screen, whose first instruction also leads to ours
.set OLD_TITLE, 0x394D88
.global oldTitle
oldTitle:
    stwu 1,-240(1)
    lis 12,game_code+OLD_TITLE@ha
    addi 12,12,game_code+OLD_TITLE@l
    mtctr 12
    bctr
.endif

.ifdef GAME_JPN
# oldMenu: a step of the game's menu, whose first instruction also leads to ours
.set OLD_MENU, 0x3061C0
.global oldMenu
oldMenu:
    stwu 1,-32(1)
    lis 12,game_code+OLD_MENU@ha
    addi 12,12,game_code+OLD_MENU@l
    mtctr 12
    bctr
.endif

.ifdef MENU_FOR_THREE
# The steps of the game's menu, whose first instructions also lead to ours (third-choice.cpp)
.macro OLD_STEP name, us, pal, frame
.global \name
\name:
    stwu 1,-\frame(1)
.ifdef GAME_PAL
    lis 12,game_code+\pal@ha
    addi 12,12,game_code+\pal@l
.else
    lis 12,game_code+\us@ha
    addi 12,12,game_code+\us@l
.endif
    mtctr 12
    bctr
.endm
OLD_STEP oldMake, 0x3DCE44, 0x3D3B10, 80
OLD_STEP oldDelete, 0x3DCB70, 0x3D383C, 32
OLD_STEP oldReset, 0x3DC8EC, 0x3D35B8, 32
OLD_STEP oldIntro, 0x3DC1B8, 0x3D2CE4, 112
OLD_STEP oldChoose, 0x3DBB48, 0x3D23BC, 32
OLD_STEP oldChosen, 0x3DB490, 0x3D1BF8, 112
OLD_STEP oldConfirm, 0x3DAF60, 0x3D16C8, 32
OLD_STEP oldBack, 0x3DA874, 0x3D0E48, 112
OLD_STEP oldDraw, 0x3DA2E4, 0x3D08B8, 64
OLD_STEP oldFade, 0x3D9BA8, 0x3D017C, 64
.endif

# startGame(function, stack): leaves our stack for the game's for good
startGame:
    addi 5,1,-256
    rlwinm 5,5,0,0,25
    lis 6,hostStack@ha
    stw 5,hostStack@l(6)
    mr 1,4
    li 0,0
    stw 0,0(1)
    lis 2,game_sda2@ha
    addi 2,2,game_sda2@l
    lis 13,game_sda@ha
    addi 13,13,game_sda@l
    mtctr 3
    bctrl
2:  b 2b

# What's left at 80000000, CC000000 and E0000000 on a GameCube
.section .bss
# Each is used from its first multiple of 64 KB on. Asking for that alignment here makes the console refuse the app
.balign 64
.global game_ram_space, game_hw_space, game_lc_space
game_ram_space: .space 0x1810000
game_hw_space: .space 0x30000
game_lc_space: .space 0x20000
