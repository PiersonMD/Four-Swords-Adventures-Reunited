/*
    Copyright 2019-2026 Hydr8gon
    Copyright 2026 michyprima

    This file comes from NooDS. It was changed for Four Swords Adventures: Reunited in 2026.

    This program is free software: you can redistribute it and/or modify it
    under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful, but
    WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
    General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program. If not, see <https://www.gnu.org/licenses/>.
*/

#pragma once

#include <cstdint>

class Core;

// Four colors of a sprite's 16 can be drawn as others, as an option of the app. They're the last ones before white, if those before them are
// Link's. The GBA's own memory stays as it is
struct GbaClothes {
    uint8_t from[8], to[8]; // Each lowest byte first
};
extern GbaClothes gbaClothes[4];
extern bool gbaOtherClothes;
// Or a block of 8 by 8 dots can have other dots. They say which of the colors, from 1, or 0 for the sprite's own
extern const uint8_t *(*gbaBlock)(int player, const uint32_t *rows); // Its rows have the first dot highest
extern const uint16_t *gbaBlockColors[4]; // 0 isn't drawn

// What a GBA's picture was drawn from: each line's registers, the memory at its start, and
// the picture. Registers are kept in the machine's own order, big endian on the Wii U
struct Gba2DRecord {
    uint32_t regs[160][32];
    uint8_t palette[0x400], oam[0x400], vram[0x18000];
    uint32_t picture[160 * 256];
    int lines; // How many are done
};

// Draws the picture, a line at a time
class Gpu2D {
public:
    Gba2DRecord *record = nullptr; // Filled from the next first line on, if set

    Gpu2D(Core *core);

    void reloadRegisters();
    void updateWindows(int line);
    void drawScanline(int line);

    uint32_t *getFramebuffer() { return framebuffer; }
    void setFramebuffer(uint32_t *buffer) { framebuffer = buffer; }

    uint16_t readDispCnt() { return dispCnt; }
    uint16_t readBgCnt(int bg) { return bgCnt[bg]; }
    uint16_t readWinIn() { return winIn; }
    uint16_t readWinOut() { return winOut; }
    uint16_t readBldCnt() { return bldCnt; }
    uint16_t readBldAlpha() { return bldAlpha; }

    void writeDispCnt(uint16_t mask, uint16_t value);
    void writeBgCnt(int bg, uint16_t mask, uint16_t value);
    void writeBgHOfs(int bg, uint16_t mask, uint16_t value);
    void writeBgVOfs(int bg, uint16_t mask, uint16_t value);
    void writeBgPA(int bg, uint16_t mask, uint16_t value);
    void writeBgPB(int bg, uint16_t mask, uint16_t value);
    void writeBgPC(int bg, uint16_t mask, uint16_t value);
    void writeBgPD(int bg, uint16_t mask, uint16_t value);
    void writeBgX(int bg, uint32_t mask, uint32_t value);
    void writeBgY(int bg, uint32_t mask, uint32_t value);
    void writeWinH(int win, uint16_t mask, uint16_t value);
    void writeWinV(int win, uint16_t mask, uint16_t value);
    void writeWinIn(uint16_t mask, uint16_t value);
    void writeWinOut(uint16_t mask, uint16_t value);
    void writeMosaic(uint16_t mask, uint16_t value);
    void writeBldCnt(uint16_t mask, uint16_t value);
    void writeBldAlpha(uint16_t mask, uint16_t value);
    void writeBldY(uint8_t value);

private:
    Core *core;
    uint8_t *palette, *oam;
    uint8_t otherColors[32];
    const uint8_t *spriteColors(const uint8_t *pal, int &player);
    const uint8_t *otherBlock(int player, uint32_t address);
    uint32_t *framebuffer = nullptr;
    bool objWindow[256] = {};

    // Each object's first 2 attributes when its lines were last worked out, which pass draws it (0 for none, 1 for the
    // object window, 2 for the layers), and its first line and height on the screen
    uint32_t objAttrs[128] = {};
    uint8_t objPass[128];
    int16_t objTop[128] = {};
    uint8_t objHeight[128];

    // Which objects may be on each line, kept as they change, and where the last objects drawn on a line were
    uint32_t objRaw[128] = {};
    uint32_t objLines[160][4] = {};
    bool objLinesReady = false;
    int objFrom = 0, objTo = 240;

    uint32_t layers[2][256] = {};
    int8_t priorities[2][256] = {};
    int8_t blendBits[2][256] = {};
    uint8_t winMasks[256] = {};

    int internalX[2] = {};
    int internalY[2] = {};
    bool winHFlip[2] = {};
    bool winVFlag[2] = {};

    uint16_t dispCnt = 0;
    uint16_t bgCnt[4] = {};
    uint16_t bgHOfs[4] = {};
    uint16_t bgVOfs[4] = {};
    // The rotation and scaling parameters start as the identity like on hardware
    int16_t bgPA[2] = { 0x100, 0x100 };
    int16_t bgPB[2] = {};
    int16_t bgPC[2] = {};
    int16_t bgPD[2] = { 0x100, 0x100 };
    int32_t bgX[2] = {};
    int32_t bgY[2] = {};
    uint16_t winX1[2] = {};
    uint16_t winX2[2] = {};
    uint16_t winY1[2] = {};
    uint16_t winY2[2] = {};
    uint16_t winIn = 0;
    uint16_t winOut = 0;
    uint16_t bldCnt = 0;
    uint16_t mosaic = 0;
    uint16_t bldAlpha = 0;
    uint8_t bldY = 0;

    void recordRegs(uint32_t *to, bool restore);

    void drawLine(int line);
    bool drawFast(int line); // For what this game uses, or false if it can't
    void drawAny(int line);
    void sortObjects();
    template <bool two> void paintText(int bg, int line, const uint8_t *vram, uint32_t *top, uint32_t *under, uint32_t tag);
    void calcWinMasks();
    void drawBgPixel(int bg, int x, uint32_t pixel);
    void drawObjPixel(int x, uint32_t pixel, int8_t priority);
    template <bool windows, bool topOnly> void insertBgLine(int bg, const uint32_t *pixels);
    void drawBgLine(int bg, const uint32_t *pixels);
    void drawText(int bg, int line);
    void drawAffine(int bg);
    void drawBitmap(int bg);
    bool drawObjects(int line, bool window);
};
