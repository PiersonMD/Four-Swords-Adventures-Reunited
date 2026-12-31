# Builds the Wii U app.
#
#   make            the app for playing:      build/play/four-swords.wuhb
#   make CHECK=1    the app with extra tests: build/check/four-swords.wuhb
#   make REGION=pal the app for the PAL release of the game, in build/play-pal. Goes with CHECK too
#   make REGION=jpn the same for the Japanese release, in build/play-jpn
#   make page       the setup page that makes the app from someone's own disc: ../private/setup/four-swords-setup.html
#                   It's for the PAL and Japanese releases too if fsa-decomp has their programs, in orig/G4SP01/sys/main.dol
#                   and orig/G4SJ01/sys/main.dol.
#                   fsa-decomp can only be set up for one release at a time, so make the app for each of them once before
#
# It needs devkitPro with devkitPPC, wut and devkitARM, makerom, and fsa-decomp, already built for the same release, in ../private/fsa-decomp.

export DEVKITPRO ?= /opt/devkitpro
export DEVKITPPC ?= $(DEVKITPRO)/devkitPPC

# The release of the game: us, pal or jpn
REGION ?= us
ifeq ($(filter us pal jpn,$(REGION)),)
$(error REGION has to be us, pal or jpn)
endif
PAL    := $(filter pal,$(REGION))
JPN    := $(filter jpn,$(REGION))

APP_NAME       := Four Swords Adventures: Reunited$(if $(PAL), (PAL))$(if $(JPN), (JPN))
APP_SHORTNAME  := FSA: Reunited$(if $(PAL), (PAL))$(if $(JPN), (JPN))
APP_AUTHOR     := PiersonMD
# Pictures from the game stay private, so without them the app has none. The setup page makes them from the disc
APP_ICON       := $(wildcard ../private/art/icon.png)
APP_TV_SPLASH  := $(wildcard ../private/art/tv.png)
APP_DRC_SPLASH := $(wildcard ../private/art/gamepad.png)
include $(DEVKITPRO)/wut/share/wut_rules

BUILD_FOR  = build/$(if $(CHECK),check,play)$(if $(filter pal jpn,$1),-$1)$(if $(SHARE_FROM),-share$(SHARE_FROM))$(if $(RADIO),-radio$(RADIO))
BUILD     := $(call BUILD_FOR,$(REGION))
GAME_ID   := $(if $(PAL),G4SP01,$(if $(JPN),G4SJ01,G4SE01))
APP       := $(BUILD)/four-swords
DECOMP    := ../private/fsa-decomp
GAME_CODE := ../private/game-code/$(if $(PAL)$(JPN),$(REGION),original)
PAGE      := ../private/setup/four-swords-setup.html
EMULATOR  := ../gba/build-wiiu/emulator.o

FOLDERS := $(wildcard source/*)
HEADERS := $(wildcard source/*/*.h ../handheld/*.h) $(BUILD)/game.h
OBJECTS := $(addprefix $(BUILD)/,game.o switch.o main.o interrupts.o disc.o unused.o log.o report.o crash.o test-script.o \
    commands.o maps.o draw.o draw-start.o batches.o soft-layers.o two-in-one.o copies.o small-picture.o textures.o kept-vertices.o tv.o letters.o screen.o gx_vertex.o movies.o sound.o sound-chip.o gba-sound.o card.o players.o handhelds.o tv-packer.o drawn-packer.o ports.o second-pad.o adapter.o menu.o rumble.o choices.o gba.o $(if $(PAL),pal.o) $(if $(JPN),jpn.o)) $(EMULATOR)
VPATH   := $(FOLDERS)
$(shell mkdir -p $(BUILD))
COMMA := ,

INCLUDES := $(addprefix -I,$(FOLDERS)) -I$(BUILD) -I$(WUT_ROOT)/include
# Cemu stops at the compiler's check that a shared_ptr doesn't have two billion owners, without looking at how many there are
FLAGS    := -g '-D__builtin_trap()=((void)0)' $(MACHDEP) -D__WIIU__ -D__WUT__ $(if $(CHECK),-DCHECK_PICTURES) $(if $(SHARE_FROM),-DSHARE_FROM=$(SHARE_FROM)) $(if $(RADIO),-DRADIO=$(RADIO)) $(if $(PAL),-DGAME_PAL) $(if $(JPN),-DGAME_JPN)
CFLAGS   := -O2 $(FLAGS) $(INCLUDES)
CXXFLAGS := -O2 -fwrapv -Wall $(FLAGS) $(INCLUDES)
LDFLAGS  := -g $(MACHDEP) $(RPXSPECS) -L$(WUT_ROOT)/lib -Wl,--wrap=GX2GetSystemDRCMode

.PHONY: all page
.DEFAULT_GOAL := all
.PRECIOUS: %.rpx
all: $(APP).wuhb
	python3 -I checks/packed.py $(APP).wuhb $(APP).rpx
	python3 -I checks/aligned.py $(APP).elf

PAL_DISC := $(wildcard $(DECOMP)/orig/G4SP01/sys/main.dol)
JPN_DISC := $(wildcard $(DECOMP)/orig/G4SJ01/sys/main.dol)
page:
	$(MAKE) REGION=us
	$(if $(PAL_DISC),$(MAKE) REGION=pal)
	$(if $(JPN_DISC),$(MAKE) REGION=jpn)
	python3 -I ../setup/make_setup_page.py $(PAGE) us $(call BUILD_FOR,us)/four-swords.rpx $(DECOMP)/orig/G4SE01/sys/main.dol \
		$(if $(PAL_DISC),pal $(call BUILD_FOR,pal)/four-swords.rpx $(PAL_DISC)) \
		$(if $(JPN_DISC),jpn $(call BUILD_FOR,jpn)/four-swords.rpx $(JPN_DISC))

$(APP).elf: $(OBJECTS)
	$(CXX) $(LDFLAGS) $^ -lwut -o $@

$(BUILD)/%.o: %.cpp $(HEADERS)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(BUILD)/%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@
$(BUILD)/%.o: %.s
	$(CC) $(MACHDEP) -Wa,-mgekko $(if $(PAL)$(JPN),-Wa$(COMMA)--defsym$(COMMA)GAME_$(if $(PAL),PAL,JPN)=1) -c $< -o $@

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
# The Japanese release has another game in its menu
ifdef JPN
REPLACED += fn_803DEC44
endif
$(BUILD)/game.h: $(BUILD)/game.o ;
$(BUILD)/game.o: Makefile replaced-functions.txt ../setup/embed.py ../setup/elf.py $(GAME_CODE)/game.elf
	python3 -I ../setup/embed.py $(REGION) $(GAME_CODE) $@ $(REPLACED) $(if $(CHECK),GXBegin)

# Made once, from the disc's program as fsa-decomp splits it up
$(GAME_CODE)/game.elf:
	python3 -I ../setup/relink.py $(GAME_ID) $(DECOMP) $(GAME_CODE)

$(EMULATOR):
	$(MAKE) -C ../gba

# The one shader that isn't made while playing
$(BUILD)/gx_vertex.o: gx_vertex.gsh
	printf '.section .rodata\n.global gx_vertex_gsh\n.balign 32\ngx_vertex_gsh: .incbin "$<"\n' | $(CC) $(MACHDEP) -x assembler -c - -o $@
# The letters of the options menu and the messages, from setup/make_letters.py
$(BUILD)/letters.o: letters.bin
	printf '.section .rodata\n.global letterFile\n.balign 32\nletterFile: .incbin "$<"\n' | $(CC) $(MACHDEP) -x assembler -c - -o $@
