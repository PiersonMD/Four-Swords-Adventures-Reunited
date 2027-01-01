# Builds the Wii U app.
#
#   make            the app for playing:      build/play/four-swords.wuhb
#   make CHECK=1    the app with extra tests: build/check/four-swords.wuhb
#   make REGION=pal the app for the PAL release of the game, in build/play-pal. Goes with CHECK too, and so does
#   make REGION=jpn the Japanese one, in build/play-jpn
#   make REGION=navi Navi Trackers, the other game on the Japanese disc, in build/play-navi. Not finished
#   make REGION=navi ENGLISH=1 the same in English, in build/play-navi-english, after setup/english.py
#   make both REGION=us CHECK=1 one app with the main game and Navi Trackers, in build/check-both: in English with the US and PAL
#                   releases, in Japanese with the Japanese one. It needs what the two apps by themselves need
#   make page       the setup page that makes the app from someone's own disc: ../private/setup/four-swords-setup.html
#                   It's for the PAL and Japanese releases too if fsa-decomp has their programs, in orig/G4SP01/sys/main.dol
#                   and orig/G4SJ01/sys/main.dol.
#                   fsa-decomp can only be set up for one release at a time, so make the app for each of them once before
#
# It needs devkitPro with devkitPPC, wut and devkitARM, makerom, and fsa-decomp, already built for the same release, in ../private/fsa-decomp.

export DEVKITPRO ?= /opt/devkitpro
export DEVKITPPC ?= $(DEVKITPRO)/devkitPPC

# The release of the game: us, pal or jpn, or navi
REGION ?= us
ifeq ($(filter us pal jpn navi,$(REGION)),)
$(error REGION has to be us, pal, jpn or navi)
endif
PAL    := $(filter pal,$(REGION))
JPN    := $(filter jpn,$(REGION))
NAVI   := $(filter navi,$(REGION))
ENGLISH_NAVI := $(if $(NAVI),$(ENGLISH))
# For "make both": the release that this part's app is for. Navi Trackers is made once for each, as it shares the main game's folder
WITH   :=
# The menu of the US and PAL releases has two choices, and gets the third back
MENU_FOR_THREE := $(if $(WITH),$(if $(NAVI)$(JPN),,yes))

APP_NAME       := Four Swords Adventures: Reunited$(if $(PAL), (PAL))$(if $(JPN), (JPN))$(if $(NAVI), (Navi Trackers))
APP_SHORTNAME  := FSA: Reunited$(if $(PAL), (PAL))$(if $(JPN), (JPN))$(if $(NAVI), (Navi Trackers))
APP_AUTHOR     := PiersonMD
# Pictures from the game stay private, so without them the app has none. The setup page makes them from the disc
APP_ICON       := $(wildcard ../private/art/icon.png)
APP_TV_SPLASH  := $(wildcard ../private/art/tv.png)
APP_DRC_SPLASH := $(wildcard ../private/art/gamepad.png)
include $(DEVKITPRO)/wut/share/wut_rules

BUILD_FOR  = build/$(if $(CHECK),check,play)$(if $(filter pal jpn navi,$1),-$1)$(if $(ENGLISH_NAVI),-english)$(if $(SHARE_FROM),-share$(SHARE_FROM))$(if $(RADIO),-radio$(RADIO))$(if $(WITH),-with-$(WITH))
BUILD     := $(call BUILD_FOR,$(REGION))
GAME_ID   := $(if $(NAVI),G4SJ01_NT,$(if $(PAL),G4SP01,$(if $(JPN),G4SJ01,G4SE01)))
APP       := $(BUILD)/four-swords
DECOMP    := ../private/fsa-decomp
GAME_CODE := ../private/game-code/$(if $(PAL)$(JPN)$(NAVI),$(REGION)$(if $(ENGLISH_NAVI),-english),original)
PAGE      := ../private/setup/four-swords-setup.html
EMULATOR  := ../gba/build-wiiu/emulator.o

FOLDERS := $(wildcard source/*)
HEADERS := $(wildcard source/*/*.h ../handheld/*.h) $(BUILD)/game.h
OBJECTS := $(addprefix $(BUILD)/,game.o switch.o main.o interrupts.o disc.o unused.o log.o report.o crash.o test-script.o \
    commands.o maps.o draw.o draw-start.o batches.o soft-layers.o two-in-one.o copies.o small-picture.o textures.o kept-vertices.o $(if $(NAVI),,laundry.o basket.o) $(if $(NAVI),lit_vertex.o) tv.o letters.o screen.o gx_vertex.o movies.o sound.o sound-chip.o gba-sound.o card.o players.o handhelds.o tv-packer.o drawn-packer.o ports.o second-pad.o adapter.o menu.o rumble.o choices.o gba.o $(if $(PAL),pal.o) $(if $(JPN),$(if $(WITH),,jpn.o)) $(if $(MENU_FOR_THREE),third-choice.o) $(if $(NAVI),ax-chip.o)) $(EMULATOR)
VPATH   := $(FOLDERS)
$(shell mkdir -p $(BUILD))
COMMA := ,

INCLUDES := $(addprefix -I,$(FOLDERS)) -I$(BUILD) -I$(WUT_ROOT)/include
# Cemu stops at the compiler's check that a shared_ptr doesn't have two billion owners, without looking at how many there are
FLAGS    := -g '-D__builtin_trap()=((void)0)' $(MACHDEP) -D__WIIU__ -D__WUT__ $(if $(CHECK),-DCHECK_PICTURES) $(if $(SHARE_FROM),-DSHARE_FROM=$(SHARE_FROM)) $(if $(RADIO),-DRADIO=$(RADIO)) $(if $(PAL),-DGAME_PAL) $(if $(JPN),-DGAME_JPN) $(if $(NAVI),-DGAME_NAVI) $(if $(ENGLISH_NAVI),-DNAVI_ENGLISH) \
    $(if $(WITH),-DPART=$(if $(NAVI),playNavi,playMain) '-DTOGETHER="four-swords-reunited$(if $(filter us,$(WITH)),,-$(WITH))"' $(if $(NAVI)$(JPN),,-DMENU_FOR_THREE))
CFLAGS   := -O2 $(FLAGS) $(INCLUDES)
CXXFLAGS := -O2 -fwrapv -Wall $(FLAGS) $(INCLUDES)
LDFLAGS  := -g $(MACHDEP) $(RPXSPECS) -L$(WUT_ROOT)/lib -Wl,--wrap=GX2GetSystemDRCMode

.PHONY: all page
.DEFAULT_GOAL := all
.PRECIOUS: %.rpx
all: $(APP).wuhb
	python3 -I checks/packed.py $(APP).wuhb $(APP).rpx
	python3 -I checks/aligned.py $(APP).elf

DISC = $(DECOMP)/orig/$(1)/sys/main.dol
NAVI_PROGRAM := $(DECOMP)/orig/G4SJ01/files/DOL/framework.dol
ENGLISH_FILES := ../private/game-code/english
page:
	$(MAKE) both REGION=us
	$(MAKE) both REGION=pal
	$(MAKE) both REGION=jpn
	python3 -I ../setup/make_setup_page.py $(PAGE) \
		us,build/play-both/four-swords.rpx,$(call DISC,G4SE01),$(NAVI_PROGRAM),$(ENGLISH_FILES)/english-us.json \
		pal,build/play-both-pal/four-swords.rpx,$(call DISC,G4SP01),$(NAVI_PROGRAM),$(ENGLISH_FILES)/english-pal.json \
		jpn,build/play-both-jpn/four-swords.rpx,$(call DISC,G4SJ01),$(NAVI_PROGRAM)

$(APP).elf: $(OBJECTS)
	$(CXX) $(LDFLAGS) $^ -lwut -o $@

# One app with both games: each becomes a sealed part (see both.cpp)
PART_FILE := $(BUILD)/part.o
.PHONY: both part
part: $(PART_FILE)
$(PART_FILE): $(OBJECTS) ../setup/part.py
	python3 -I ../setup/part.py $(if $(NAVI),naviPart playNavi,mainPart playMain) $@ $(OBJECTS)
BOTH := build/$(if $(CHECK),check,play)-both$(if $(filter us,$(REGION)),,-$(REGION))
BOTH_PARTS = $(call BUILD_FOR,$(REGION))-with-$(REGION)/part.o build/$(if $(CHECK),check,play)-navi$(if $(JPN),,-english)-with-$(REGION)/part.o
both:
	$(MAKE) part REGION=$(REGION) WITH=$(REGION)
	$(MAKE) part REGION=navi $(if $(JPN),,ENGLISH=1) WITH=$(REGION)
	mkdir -p $(BOTH)
	$(CXX) $(CXXFLAGS) '-DTOGETHER="four-swords-reunited$(if $(filter us,$(REGION)),,-$(REGION))"' -c source/system/both.cpp -o $(BOTH)/both.o
	$(MAKE) $(BOTH)/four-swords.wuhb REGION=$(REGION)
	python3 -I checks/packed.py $(BOTH)/four-swords.wuhb $(BOTH)/four-swords.rpx
	python3 -I checks/aligned.py $(BOTH)/four-swords.elf
$(BOTH)/four-swords.elf: $(BOTH)/both.o $(BOTH_PARTS)
	$(CXX) $(filter-out -Wl%,$(LDFLAGS)) -Wl,--wrap=free $^ -lwut -o $@

$(BUILD)/%.o: %.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(BUILD)/%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/%.o: %.s
	$(CC) $(MACHDEP) -Wa,-mgekko $(if $(PAL)$(JPN)$(NAVI),-Wa$(COMMA)--defsym$(COMMA)GAME_$(if $(PAL),PAL,JPN)=1) $(if $(MENU_FOR_THREE),-Wa$(COMMA)--defsym$(COMMA)MENU_FOR_THREE=1) -c $< -o $@

# It packs 30 pictures a second in the time the GBAs leave
$(BUILD)/tv-packer.o: CXXFLAGS += -O3

# The part that runs the GBAs is optimized like the emulator, and uses its headers
$(BUILD)/gba.o: gba.cpp $(HEADERS) $(wildcard ../gba/src/*.h)
	$(CXX) -Ofast -Wall -fno-allow-store-data-races -ffunction-sections $(FLAGS) $(INCLUDES) -I../gba/src \
		-c $< -o $@

# The game's own code, with the functions in replaced-functions.txt sent to ours. The PAL release has no ClearArena, but asks
# for the language and for 60 Hz, also on a screen before its title
REPLACED := $(strip $(file <replaced-functions.txt))
ifdef PAL
REPLACED := $(filter-out ClearArena,$(REPLACED)) fn_800458DC fn_80045948 fn_800459B8 fn_803A34A0
endif
# The Japanese release has another game in its menu, which only the app with both games can start
ifdef JPN
REPLACED += $(if $(WITH),,fn_803DEC44)
endif
# Navi Trackers has an older library without some of these, and another program for the sound chip
ifdef NAVI
REPLACED := $(filter-out LCEnable LCStoreBlocks LCStoreData LCQueueWait OSSetSoundMode OSSetProgressiveMode ARGetDMAStatus AIStopDMA \
    DspBoot__FPFPv_v DsetupTable__FUlUlUlUlUl DsyncFrame__FUlUlUl DSPReleaseHalt2__FUl killActiveChannel__13JASDSPChannelFv \
    fn_802FC268 fn_8042DA54 fn_8030A308 fn_804283D4,$(REPLACED)) DSPCheckMailToDSP DSPCheckMailFromDSP DSPReadMailFromDSP DSPSendMailToDSP salGetStartDelay \
    $(if $(CHECK),mrvsndDebug)
endif
# Where the main game starts the other one
ifdef WITH
REPLACED += $(if $(NAVI),,OSSetBootDol)
REPLACED += $(if $(MENU_FOR_THREE),fn_803DFC6C fn_803DF9E8 fn_803DE05C fn_803DD3E0 fn_803DCCA4 \
    $(if $(PAL),fn_803D6C0C fn_803D5DE0 fn_803D54B8 fn_803D4CF4 fn_803D3F44,fn_803DFF40 fn_803DF2B4 fn_803DEC44 fn_803DE58C fn_803DD970))
endif
$(BUILD)/game.h: $(BUILD)/game.o ;
$(BUILD)/game.o: Makefile replaced-functions.txt ../setup/embed.py ../setup/elf.py ../setup/navi-names.txt $(GAME_CODE)/game.elf
	python3 -I ../setup/embed.py $(REGION) $(GAME_CODE) $@ $(REPLACED) $(if $(CHECK),GXBegin)

# Made once, from the disc's program as fsa-decomp splits it up
$(GAME_CODE)/game.elf:
	$(if $(ENGLISH_NAVI),$(error Run setup/english.py first))
	python3 -I ../setup/relink.py $(GAME_ID) $(DECOMP) $(GAME_CODE)

$(EMULATOR):
	$(MAKE) -C ../gba

# The one shader that isn't made while playing
$(BUILD)/gx_vertex.o: gx_vertex.gsh
	printf '.section .rodata\n.global gx_vertex_gsh\n.balign 32\ngx_vertex_gsh: .incbin "$<"\n' | $(CC) $(MACHDEP) -x assembler -c - -o $@
$(BUILD)/lit_vertex.o: lit_vertex.gsh
	printf '.section .rodata\n.global lit_vertex_gsh\n.balign 32\nlit_vertex_gsh: .incbin "$<"\n' | $(CC) $(MACHDEP) -x assembler -c - -o $@
# What the others in the wrong basket look like (laundry.cpp)
$(BUILD)/basket.o: basket.bin
	printf '.section .rodata\n.global basketFile\n.balign 32\nbasketFile: .incbin "$<"\n' | $(CC) $(MACHDEP) -x assembler -c - -o $@
# The letters of the options menu and the messages, from setup/make_letters.py
$(BUILD)/letters.o: letters.bin
	printf '.section .rodata\n.global letterFile\n.balign 32\nletterFile: .incbin "$<"\n' | $(CC) $(MACHDEP) -x assembler -c - -o $@
