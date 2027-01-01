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

#include "core.h"

GbaClothes gbaClothes[4];
bool gbaOtherClothes = false;
const uint8_t *(*gbaBlock)(int player, const uint32_t *rows) = nullptr;
const uint16_t *gbaBlockColors[4] = {};
const uint8_t *Gpu2D::spriteColors(const uint8_t *pal, int &player) { // Also says whose blocks are others, or -1
    player = -1;
    // His eyes, belt, boots and skin. Enemies and rupees have the same clothes and skin, but not the same eyes
    static const uint8_t body[18] = { 0x46, 0x7D, 0x2F, 0x7F, 0xDF, 0x17, 0xB2, 0x14, 0xBC, 0x14, 0x0E, 0x15, 0xF4, 0x21, 0xDB, 0x42, 0x9F, 0x5F };
    if (!gbaOtherClothes || memcmp(pal + 4, body, sizeof(body))) return pal;
    for (const GbaClothes &c : gbaClothes)
        if (!memcmp(pal + 22, c.from, 8)) {
            if (gbaBlock) {
                player = &c - gbaClothes;
                return pal;
            }
            memcpy(otherColors, pal, 32);
            memcpy(otherColors + 22, c.to, 8);
            return otherColors;
        }
    return pal;
}

const uint8_t *Gpu2D::otherBlock(int player, uint32_t address) {
    const auto block = gbaBlock; // The option may be changing just now
    if (!block) return nullptr;
    uint32_t rows[8];
    for (int i = 0; i < 8; i++) {
        const uint32_t v = core->memory.read<uint32_t>(address + i * 4), pairs = (v & 0x0F0F0F0F) << 4 | (v >> 4 & 0x0F0F0F0F);
        rows[i] = __builtin_bswap32(pairs);
    }
    return block(player, rows);
}

Gpu2D::Gpu2D(Core *core): core(core), palette(core->memory.palette), oam(core->memory.oam) {
    // All zero attributes are an 8x8 object at the top, drawn with the layers
    memset(objPass, 2, sizeof(objPass));
    memset(objHeight, 8, sizeof(objHeight));
}

void Gpu2D::reloadRegisters() {
    // Reload internal registers at the start of a frame
    internalX[0] = bgX[0];
    internalX[1] = bgX[1];
    internalY[0] = bgY[0];
    internalY[1] = bgY[1];
}

void Gpu2D::updateWindows(int line) {
    // Enable or disable vertical window areas at the set scanlines
    for (int i = 0; i < 2; i++) {
        if (line == winY2[i])
            winVFlag[i] = false;
        else if (line == winY1[i])
            winVFlag[i] = true;
    }
}

void Gpu2D::recordRegs(uint32_t *to, bool restore) {
    int n = 0;
    auto one = [&](auto &value) { if (restore) value = to[n]; else to[n] = uint32_t(value); n++; };
    one(dispCnt); one(bldCnt); one(bldAlpha); one(bldY); one(mosaic); one(winIn); one(winOut);
    for (int i = 0; i < 4; i++) one(bgCnt[i]), one(bgHOfs[i]), one(bgVOfs[i]);
    for (int i = 0; i < 2; i++) one(winX1[i]), one(winX2[i]), one(winHFlip[i]), one(winVFlag[i]);
    // Affine backgrounds, together as they're seldom used
    if (restore) {
        for (int i = 0; i < 2; i++) bgPA[i] = to[n + i] >> 16, bgPC[i] = to[n + i], internalX[i] = bgX[i] = 0, internalY[i] = 0;
    }
    else for (int i = 0; i < 2; i++) to[n + i] = uint32_t(uint16_t(bgPA[i])) << 16 | uint16_t(bgPC[i]);
}

void Gpu2D::drawScanline(int line) {
    if (record && line == record->lines) {
        if (!line) {
            memcpy(record->palette, palette, 0x400);
            memcpy(record->oam, oam, 0x400);
            for (uint32_t i = 0; i < 0x18000; i += 4) {
                uint32_t word = core->memory.read<uint32_t>(0x6000000 + i);
                for (int k = 0; k < 4; k++) record->vram[i + k] = word >> (k * 8);
            }
        }
        recordRegs(record->regs[line], false);
        drawLine(line);
        memcpy(&record->picture[line * 256], &framebuffer[line * 256], 240 * 4);
        record->lines++;
        return;
    }
    drawLine(line);
}

// The colors of a tile's 8 dots over what's there already. Dots carry which layer they're from, as a bit from 16 up
// With "two", what they cover is kept, as blending needs it; layers are painted from the back, so it's always the next one
template <bool two, bool flip, int bits> static FORCE_INLINE void paintTile(uint32_t *top, uint32_t *under, uint64_t indices, const uint8_t *pal, uint32_t tag) {
    for (int j = 0; j < 8; j++, indices >>= bits) {
        uint32_t index = uint32_t(indices) & ((1 << bits) - 1);
        if (!index) continue;
        int x = flip ? 7 - j : j;
        if (two) under[x] = top[x];
        top[x] = U8TO16(pal, index * 2) | tag;
    }
}
template <bool two, bool flip> static FORCE_INLINE void paintTile4(uint32_t *top, uint32_t *under, uint32_t v, const uint8_t *pal, uint32_t tag) {
    uint32_t some = v | v >> 1; some |= some >> 2;
    if ((some & 0x11111111) != 0x11111111) { paintTile<two, flip, 4>(top, under, v, pal, tag); return; }
    // Every dot shows, as in most tiles
    #pragma GCC unroll 8
    for (int j = 0; j < 8; j++) {
        int x = flip ? 7 - j : j;
        if (two) under[x] = top[x];
        top[x] = U8TO16(pal, (v >> (j * 4) & 0xF) * 2) | tag;
    }
}

template <bool two> void Gpu2D::paintText(int bg, int line, const uint8_t *vram, uint32_t *top, uint32_t *under, uint32_t tag) {
    // Where the line is in the background, as in drawText
    uint16_t cnt = bgCnt[bg];
    uint32_t tileBase = (cnt << 3) & 0xF800, indexBase = (cnt << 12) & 0xC000;
    int y = (((cnt & BIT(6)) ? (line - (line % (((mosaic >> 4) & 0xF) + 1))) : line) + bgVOfs[bg]) & 0x1FF;
    tileBase += (y & 0xF8) << 3;
    if (y >= 256 && (cnt & BIT(15))) tileBase += (cnt & BIT(14)) ? 0x1000 : 0x800;
    int scroll = bgHOfs[bg], fine = scroll & 7, row = y & 7;
    uint32_t wide = (cnt & BIT(14)) ? 0x800 : 0;
    const uint8_t *map = vram + tileBase;
    int column = (scroll & 0x1FF) >> 3;
    if (cnt & BIT(7)) {
        for (int x = -fine; x < 240; x += 8, column = (column + 1) & 63) {
            uint16_t tile = U8TO16(map, (column & 31) * 2 + (column & 32 ? wide : 0));
            uint32_t at = indexBase + (tile & 0x3FF) * 64 + ((tile & BIT(11)) ? 7 - row : row) * 8;
            uint64_t v;
            if (at < 0x18000) v = U8TO32(vram, at) | uint64_t(U8TO32(vram, at + 4)) << 32;
            else v = core->memory.read<uint32_t>(0x6000000 + at) | uint64_t(core->memory.read<uint32_t>(0x6000004 + at)) << 32;
            if (!v) continue;
            (tile & BIT(10)) ? paintTile<two, true, 8>(top + x, under + x, v, palette, tag) : paintTile<two, false, 8>(top + x, under + x, v, palette, tag);
        }
        return;
    }
    for (int x = -fine; x < 240; x += 8, column = (column + 1) & 63) {
        uint16_t tile = U8TO16(map, (column & 31) * 2 + (column & 32 ? wide : 0));
        uint32_t v = U8TO32(vram, indexBase + (tile & 0x3FF) * 32 + ((tile & BIT(11)) ? 7 - row : row) * 4);
        if (!v) continue;
        const uint8_t *pal = &palette[(tile & 0xF000) >> 7];
        (tile & BIT(10)) ? paintTile4<two, true>(top + x, under + x, v, pal, tag) : paintTile4<two, false>(top + x, under + x, v, pal, tag);
    }
}

bool Gpu2D::drawFast(int line) {
    // Text backgrounds and objects, painted from the back; anything else is left to drawLine
    if ((dispCnt & 7) > 1 || ((dispCnt & 7) == 1 && (dispCnt & BIT(10)))) return false;
    const uint8_t *vram = core->memory.getReadPtr(0x6000000);
    if (!vram) return false;
    for (int i = 1; i < 0x18; i++) if (core->memory.getReadPtr(0x6000000 + i * 0x1000) != vram + i * 0x1000) return false;

    // Objects are worked out as one layer first, with the top one's priority at each dot
    uint32_t backdrop = U8TO16(palette, 0) & 0x7FFF;
    bool windows = dispCnt & 0xE000, objects = false;
    if (dispCnt & BIT(15)) {
        memset(objWindow, 0, sizeof(objWindow));
        if (dispCnt & BIT(12)) drawObjects(line, true);
    }
    uint8_t every = 0xFF, any = 0xFF; // The layers the windows allow at every dot, and at any
    if (windows) {
        // From the least important, a stretch at a time
        memset(winMasks, uint8_t(winOut), 240);
        every = any = uint8_t(winOut);
        if (dispCnt & BIT(15)) {
            uint8_t inside = winOut >> 8;
            for (int x = 0; x < 240; x++) if (objWindow[x]) winMasks[x] = inside;
            every &= inside; any |= inside;
        }
        for (int i = 1; i >= 0; i--) {
            if (!(dispCnt & BIT(13 + i)) || !winVFlag[i]) continue;
            uint8_t inside = winIn >> (i * 8);
            int from = std::min<int>(winX1[i], 240), to = std::max<int>(from, std::min<int>(winX2[i], 240));
            if (winHFlip[i]) { memset(winMasks, inside, from); memset(winMasks + to, inside, 240 - to); }
            else memset(winMasks + from, inside, to - from);
            every &= inside; any |= inside;
        }
    }
    if ((dispCnt & BIT(12)) && (any & BIT(4))) {
        for (int i = 0; i < 240; i++) layers[0][i] = 0;
        memset(priorities[0], 4, 240);
        memset(blendBits[0], 5, 240);
        objects = drawObjects(line, false);
    }

    // What blending needs: the second layer only for alpha, which objects can also ask for themselves
    int mode = (bldCnt >> 6) & 3;
    uint32_t firsts = bldCnt & 0x3F, seconds = (bldCnt >> 8) & 0x3F;
    bool semi = false;
    uint32_t present = 0; // Priorities that objects have
    if (objects) {
        uint32_t all = 0;
        for (int x = objFrom; x < objTo; x++) {
            uint32_t c = layers[0][x];
            if (c) all |= c, present |= BIT(priorities[0][x] + 1);
        }
        semi = all & BIT(25);
    }
    bool two = seconds && ((mode == 1 && firsts) || semi);

    // Up to 7 dots are painted beyond either side
    alignas(32) uint32_t tops[256], unders[256];
    uint32_t *top = tops + 8, *under = unders + 8;
    for (int x = 0; x < 240; x++) top[x] = backdrop | BIT(21);
    if (two) for (int x = 0; x < 240; x++) under[x] = backdrop | BIT(21);
    int backgrounds = (dispCnt & 7) ? 2 : 4;
    for (int priority = 3; priority >= 0; priority--) {
        for (int bg = backgrounds - 1; bg >= 0; bg--) {
            if (!(dispCnt & BIT(8 + bg)) || (bgCnt[bg] & 3) != priority || !(any & BIT(bg))) continue;
            uint32_t tag = BIT(16 + bg);
            if (every & BIT(bg)) {
                two ? paintText<true>(bg, line, vram, top, under, tag) : paintText<false>(bg, line, vram, top, under, tag);
                continue;
            }
            // A window cuts it off somewhere
            uint32_t own[256];
            for (int x = 0; x < 256; x++) own[x] = 0;
            paintText<false>(bg, line, vram, own + 8, nullptr, tag);
            for (int x = 0; x < 240; x++) if (own[x + 8] && (winMasks[x] & BIT(bg))) {
                if (two) under[x] = top[x];
                top[x] = own[x + 8];
            }
        }
        if (!(present & BIT(priority))) continue;
        const uint32_t *colors = layers[0];
        const int8_t *is = priorities[0];
        for (int x = objFrom; x < objTo; x++) if (colors[x] && is[x] == priority - 1) {
            if (two) under[x] = top[x];
            top[x] = (colors[x] & (BIT(25) | 0x7FFF)) | BIT(20);
        }
    }

    // Blend, with 15-bit colors
    uint32_t *out = &framebuffer[line * 256];
    if (!two && (mode < 2 || !firsts || !bldY)) { memcpy(out, top, 240 * 4); return true; }
    uint32_t eva = std::min((bldAlpha >> 0) & 0x1F, 16), evb = std::min((bldAlpha >> 8) & 0x1F, 16);
    for (int x = 0; x < 240; x++) {
        uint32_t a = top[x], from = a >> 16;
        // Half-transparent objects blend even where a window turns blending off, as in drawAny
        bool allowed = !windows || (winMasks[x] & BIT(5));
        bool alpha = two && (under[x] >> 16 & seconds) && ((a & BIT(25)) || (allowed && mode == 1 && (from & firsts)));
        if (alpha || (allowed && mode >= 2 && (from & firsts))) {
            if (alpha) {
                uint32_t b = under[x];
                uint32_t rb = (a & 0x7C1F) * eva + (b & 0x7C1F) * evb, g = ((a & 0x3E0) * eva + (b & 0x3E0) * evb) >> 4;
                uint32_t blue = rb >> 14, red = (rb & 0x3FF) >> 4;
                a = std::min(blue, 31u) << 10 | std::min(g >> 5, 31u) << 5 | std::min(red, 31u);
            }
            else if (bldY) {
                uint32_t r = a & 31, g = a >> 5 & 31, b = a >> 10 & 31;
                if (mode == 2) r += (31 - r) * bldY / 16, g += (31 - g) * bldY / 16, b += (31 - b) * bldY / 16;
                else r -= r * bldY / 16, g -= g * bldY / 16, b -= b * bldY / 16;
                a = b << 10 | g << 5 | r;
            }
        }
        out[x] = a;
    }
    return true;
}

void Gpu2D::drawLine(int line) {
    if (!drawFast(line)) drawAny(line);
}

void Gpu2D::drawAny(int line) {
    // Clear layers with the backdrop (first palette index)
    uint32_t backdrop = U8TO16(palette, 0) & ~BIT(15);
    for (int i = 0; i < 240; i++) layers[0][i] = backdrop;
    memcpy(layers[1], layers[0], 240 * sizeof(uint32_t));
    memset(priorities, 4, sizeof(priorities));
    memset(blendBits, 5, sizeof(blendBits));

    // Draw the object window first if enabled, since it affects which layers are drawn
    if (dispCnt & BIT(15)) {
        memset(objWindow, 0, sizeof(objWindow));
        if (dispCnt & BIT(12)) drawObjects(line, true);
    }

    // Work out which layers the windows enable for each pixel, if windows are enabled
    if (dispCnt & 0xE000)
        calcWinMasks();

    // Draw the objects
    if (dispCnt & BIT(12))
        drawObjects(line, false);

    // Draw the background layers depending on the BG mode
    switch (dispCnt & 0x7) {
    case 0:
        if (dispCnt & BIT(11)) drawText(3, line);
        if (dispCnt & BIT(10)) drawText(2, line);
        if (dispCnt & BIT(9)) drawText(1, line);
        if (dispCnt & BIT(8)) drawText(0, line);
        break;

    case 1:
        if (dispCnt & BIT(10)) drawAffine(2);
        if (dispCnt & BIT(9)) drawText(1, line);
        if (dispCnt & BIT(8)) drawText(0, line);
        break;

    case 2:
        if (dispCnt & BIT(11)) drawAffine(3);
        if (dispCnt & BIT(10)) drawAffine(2);
        break;

    case 3: case 4: case 5:
        if (dispCnt & BIT(10)) drawBitmap(2);
        break;
    }

    // Blend the layers to form the final image
    for (int mode = (bldCnt >> 6) & 0x3, i = 0; i < 240; i++) {
        // Check if blending can/should be performed
        if (layers[0][i] & BIT(25)) { // Semi-transparent pixel
            // Force alpha blending if possible, otherwise allow brightness blending or do nothing
            if (bldCnt & BIT(8 + blendBits[1][i])) // Below pixel is blendable
                goto alpha;
            else if (mode < 2 || !(bldCnt & BIT(blendBits[0][i])))
                continue;
        }
        else if (mode == 0 || !(bldCnt & BIT(blendBits[0][i])) || (mode == 1 && !(bldCnt & BIT(8 + blendBits[1][i])))) {
            // Do nothing if blending is disabled or not possible
            continue;
        }

        // Skip blending if the pixel is in the bounds of a window that has it disabled
        if ((dispCnt & 0xE000) && !(winMasks[i] & BIT(5)))
            continue;

        // Apply blending
        switch (mode) {
        case 1: // Alpha blending
        alpha: {
            uint8_t eva = std::min((bldAlpha >> 0) & 0x1F, 16);
            uint8_t evb = std::min((bldAlpha >> 8) & 0x1F, 16);
            uint8_t r = std::min((((layers[0][i] >> 0) & 0x1F) * eva + ((layers[1][i] >> 0) & 0x1F) * evb) / 16, 31U);
            uint8_t g = std::min((((layers[0][i] >> 5) & 0x1F) * eva + ((layers[1][i] >> 5) & 0x1F) * evb) / 16, 31U);
            uint8_t b = std::min((((layers[0][i] >> 10) & 0x1F) * eva + ((layers[1][i] >> 10) & 0x1F) * evb) / 16, 31U);
            layers[0][i] = (b << 10) | (g << 5) | r;
            continue;
        }

        case 2: // Brightness increase
            if (bldY) {
                uint8_t r = (layers[0][i] >> 0) & 0x1F; r += (31 - r) * bldY / 16;
                uint8_t g = (layers[0][i] >> 5) & 0x1F; g += (31 - g) * bldY / 16;
                uint8_t b = (layers[0][i] >> 10) & 0x1F; b += (31 - b) * bldY / 16;
                layers[0][i] = (b << 10) | (g << 5) | r;
            }
            continue;

        case 3: // Brightness decrease
            if (bldY) {
                uint8_t r = (layers[0][i] >> 0) & 0x1F; r -= r * bldY / 16;
                uint8_t g = (layers[0][i] >> 5) & 0x1F; g -= g * bldY / 16;
                uint8_t b = (layers[0][i] >> 10) & 0x1F; b -= b * bldY / 16;
                layers[0][i] = (b << 10) | (g << 5) | r;
            }
            continue;
        }
    }

    // Copy the final image to the framebuffer
    memcpy(&framebuffer[line * 256], layers[0], 240 * sizeof(uint32_t));
}

void Gpu2D::calcWinMasks() {
    // Get the layers enabled for each pixel of a scanline, based on which window it's in, if any
    for (int x = 0; x < 240; x++) {
        if ((dispCnt & BIT(13)) && winVFlag[0] && (x >= winX1[0] && x < winX2[0]) != winHFlip[0])
            winMasks[x] = winIn >> 0; // Window 0
        else if ((dispCnt & BIT(14)) && winVFlag[1] && (x >= winX1[1] && x < winX2[1]) != winHFlip[1])
            winMasks[x] = winIn >> 8; // Window 1
        else if ((dispCnt & BIT(15)) && objWindow[x])
            winMasks[x] = winOut >> 8; // Object window
        else
            winMasks[x] = winOut >> 0; // Outside of windows
    }
}

FORCE_INLINE void Gpu2D::drawBgPixel(int bg, int x, uint32_t pixel) {
    // Skip the pixel if it's in the bounds of a window that has its layer disabled
    if ((dispCnt & 0xE000) && !(winMasks[x] & BIT(bg)))
        return;

    // Draw the pixel to one of 2 layers, depending on priority, for later blending
    if ((bgCnt[bg] & 0x3) <= priorities[0][x]) { // Higher than topmost
        // Move the topmost pixel to the second topmost
        layers[1][x] = layers[0][x];
        priorities[1][x] = priorities[0][x];
        blendBits[1][x] = blendBits[0][x];

        // Update the topmost pixel
        layers[0][x] = pixel;
        priorities[0][x] = bgCnt[bg] & 0x3;
        blendBits[0][x] = bg;
    }
    else if ((bgCnt[bg] & 0x3) <= priorities[1][x]) { // Higher than second topmost
        // Update the second topmost pixel
        layers[1][x] = pixel;
        priorities[1][x] = bgCnt[bg] & 0x3;
        blendBits[1][x] = bg;
    }
}

FORCE_INLINE void Gpu2D::drawObjPixel(int x, uint32_t pixel, int8_t priority) {
    // Skip the pixel if it's in the bounds of a window that has objects disabled
    if ((dispCnt & 0xE000) && !(winMasks[x] & BIT(4)))
        return;

    // Draw a pixel to the top layer if the old one is transparent or lower priority
    // Objects are drawn first, and are treated as one layer, so they don't push pixels down
    if (!(layers[0][x] & BIT(15)) || priority < priorities[0][x]) {
        layers[0][x] = pixel;
        priorities[0][x] = priority;
        blendBits[0][x] = 4;
    }
}

template <bool windows, bool topOnly> void Gpu2D::insertBgLine(int bg, const uint32_t *pixels) {
    // Draw a line of background pixels to the 2 layers, keeping the layer settings and arrays in registers
    // Transparent pixels are 0
    // If blending can't read the second layer, only the topmost one is kept
    int8_t priority = bgCnt[bg] & 0x3;
    uint32_t *layer0 = layers[0], *layer1 = layers[1];
    int8_t *priority0 = priorities[0], *priority1 = priorities[1];
    int8_t *blend0 = blendBits[0], *blend1 = blendBits[1];
    const uint8_t *masks = winMasks;
    for (int x = 0; x < 240; x++) {
        uint32_t pixel = pixels[x];
        if (!pixel) continue;

        // Skip the pixel if it's in the bounds of a window that has its layer disabled
        if (windows && !(masks[x] & BIT(bg))) continue;

        // Draw the pixel to one of 2 layers, depending on priority, for later blending
        if (topOnly) {
            if (priority <= priority0[x]) {
                layer0[x] = pixel;
                priority0[x] = priority;
                blend0[x] = bg;
            }
        }
        else if (priority <= priority0[x]) { // Higher than topmost
            // Move the topmost pixel to the second topmost, and update the topmost pixel
            layer1[x] = layer0[x];
            priority1[x] = priority0[x];
            blend1[x] = blend0[x];
            layer0[x] = pixel;
            priority0[x] = priority;
            blend0[x] = bg;
        }
        else if (priority <= priority1[x]) { // Higher than second topmost
            // Update the second topmost pixel
            layer1[x] = pixel;
            priority1[x] = priority;
            blend1[x] = bg;
        }
    }
}

void Gpu2D::drawBgLine(int bg, const uint32_t *pixels) {
    // Draw a line of background pixels, with window checks only if windows are enabled
    // The second layer is only read by blending when a second target is enabled
    bool topOnly = !(bldCnt & 0x3F00);
    if (dispCnt & 0xE000)
        topOnly ? insertBgLine<true, true>(bg, pixels) : insertBgLine<true, false>(bg, pixels);
    else
        topOnly ? insertBgLine<false, true>(bg, pixels) : insertBgLine<false, false>(bg, pixels);
}

void Gpu2D::drawText(int bg, int line) {
    // Get the base data addresses
    uint16_t cnt = bgCnt[bg];
    uint32_t tileBase = 0x6000000 + ((cnt << 3) & 0xF800);
    uint32_t indexBase = 0x6000000 + ((cnt << 12) & 0xC000);

    // Adjust the Y-coordinate within the background based on vertical mosaic
    int yOffset = (((cnt & BIT(6)) ? (line - (line % (((mosaic >> 4) & 0xF) + 1))) : line) + bgVOfs[bg]) & 0x1FF;
    tileBase += (yOffset & 0xF8) << 3;

    // If the Y-offset exceeds 256 and the background is 512 pixels tall, move to the next 256x256 section
    // If the background is 512 pixels wide, move 2 sections to skip the second X section
    if (yOffset >= 256 && (cnt & BIT(15)))
        tileBase += (cnt & BIT(14)) ? 0x1000 : 0x800;

    // Decode the tiles covering the line into a buffer, with 0 for transparent pixels
    // Each tile's 8 pixels are written whole, starting up to 7 pixels before the line, so the buffer is offset by 8
    uint32_t pixels[256 + 16];
    int scroll = bgHOfs[bg], fine = scroll & 0x7;
    int width = 240 + fine;
    Memory &memory = core->memory;
    if (cnt & BIT(7)) { // 8-bit
        for (int i = 0; i < width; i += 8) {
            // Move the tile address to the current tile
            int xOffset = (i + scroll) & 0x1FF;
            uint32_t tileAddr = tileBase + ((xOffset & 0xF8) >> 2);

            // If the X-offset exceeds 256 and the background is 512 pixels wide, move to the next 256x256 section
            if (xOffset >= 256 && (cnt & BIT(14)))
                tileAddr += 0x800;

            // Get the current tile
            uint16_t tile = memory.read<uint16_t>(tileAddr);

            // Get the palette indices for the current line of the tile, flipped vertically if enabled
            uint32_t indexAddr = indexBase + (tile & 0x3FF) * 64 + ((tile & BIT(11)) ? (7 - (yOffset & 7)) : (yOffset & 7)) * 8;
            uint64_t indices = memory.read<uint32_t>(indexAddr) |
                ((uint64_t)memory.read<uint32_t>(indexAddr + 4) << 32);

            // Decode the current line of the tile, flipped horizontally if enabled
            uint32_t *dst = &pixels[8 + i - fine];
            if (!indices) {
                for (int x = 0; x < 8; x++) dst[x] = 0;
                continue;
            }
            for (int j = 0; j < 8; j++, indices >>= 8) {
                uint32_t index = indices & 0xFF;
                dst[(tile & BIT(10)) ? (7 - j) : j] = index ? (U8TO16(palette, index * 2) | BIT(15)) : 0;
            }
        }
    }
    else { // 4-bit
        for (int i = 0; i < width; i += 8) {
            // Move the tile address to the current tile
            int xOffset = (i + scroll) & 0x1FF;
            uint32_t tileAddr = tileBase + ((xOffset & 0xF8) >> 2);

            // If the X-offset exceeds 256 and the background is 512 pixels wide, move to the next 256x256 section
            if (xOffset >= 256 && (cnt & BIT(14)))
                tileAddr += 0x800;

            // Get the current tile
            uint16_t tile = memory.read<uint16_t>(tileAddr);

            // Get the tile's palette
            // In 4-bit mode, the tile can select from multiple 16-color palettes
            uint8_t *pal = &palette[(tile & 0xF000) >> 7];

            // Get the palette indices for the current line of the tile, flipped vertically if enabled
            uint32_t indexAddr = indexBase + (tile & 0x3FF) * 32 + ((tile & BIT(11)) ? (7 - (yOffset & 7)) : (yOffset & 7)) * 4;
            uint32_t indices = memory.read<uint32_t>(indexAddr);

            // Decode the current line of the tile, flipped horizontally if enabled
            uint32_t *dst = &pixels[8 + i - fine];
            if (!indices) {
                for (int x = 0; x < 8; x++) dst[x] = 0;
                continue;
            }
            for (int j = 0; j < 8; j++, indices >>= 4) {
                uint32_t index = indices & 0xF;
                dst[(tile & BIT(10)) ? (7 - j) : j] = index ? (U8TO16(pal, index * 2) | BIT(15)) : 0;
            }
        }
    }

    // Draw the decoded line
    drawBgLine(bg, &pixels[8]);
}

void Gpu2D::drawAffine(int bg) {
    // Calculate the base data addresses
    uint32_t tileBase = 0x6000000 + ((bgCnt[bg] << 3) & 0xF800);
    uint32_t indexBase = 0x6000000 + ((bgCnt[bg] << 12) & 0xC000);

    // Set the initial rotscale coordinates
    int rotscaleX = internalX[bg - 2] - bgPA[bg - 2];
    int rotscaleY = internalY[bg - 2] - bgPC[bg - 2];

    // Get the background size
    int size = 128 << ((bgCnt[bg] & 0xC000) >> 14);

    // Draw a line
    for (int i = 0; i < 240; i++) {
        // Increment the rotscaled coordinates and remove the fraction
        int x = (rotscaleX += bgPA[bg - 2]) >> 8;
        int y = (rotscaleY += bgPC[bg - 2]) >> 8;

        // Handle display area overflow
        if (bgCnt[bg] & BIT(13)) { // Wraparound
            x &= size - 1;
            y &= size - 1;
        }
        else if (x < 0 || x >= size || y < 0 || y >= size) { // Transparent
            continue;
        }

        // Read the current tile
        uint32_t tileAddr = tileBase + (y / 8) * (size / 8) + (x / 8);
        uint8_t tile = core->memory.read<uint8_t>(tileAddr);

        // Read the palette index for the current pixel of the tile
        uint32_t indexAddr = indexBase + tile * 64 + (y & 7) * 8 + (x & 7);
        uint8_t index = core->memory.read<uint8_t>(indexAddr);

        // Draw a pixel if it isn't transparent
        if (index)
            drawBgPixel(bg, i, U8TO16(palette, index * 2) | BIT(15));
    }

    // Increment the internal registers at the end of the scanline
    internalX[bg - 2] += bgPB[bg - 2];
    internalY[bg - 2] += bgPD[bg - 2];
}

void Gpu2D::drawBitmap(int bg) {
    // Calculate the base data address
    // Modes 4 and 5 have two bitmaps that can be selected with DISPCNT bit 4
    uint8_t mode = dispCnt & 0x7;
    uint32_t dataBase = 0x6000000 + ((bgCnt[bg] << 3) & 0xF800) +
        ((mode > 3 && (dispCnt & BIT(4))) ? 0xA000 : 0);

    // Set the initial rotscale coordinates
    int rotscaleX = internalX[bg - 2] - bgPA[bg - 2];
    int rotscaleY = internalY[bg - 2] - bgPC[bg - 2];

    if (mode == 4) { // 256 color bitmap
        // Draw a line of the layer
        for (int i = 0; i < 240; i++) {
            // Increment the rotscaled coordinates and remove the fraction
            int x = (rotscaleX += bgPA[bg - 2]) >> 8;
            int y = (rotscaleY += bgPC[bg - 2]) >> 8;

            // Don't draw anything on display area overflow
            if (x < 0 || x >= 240 || y < 0 || y >= 160)
                continue;

            // Draw a pixel if it has a non-transparent palette index
            if (uint8_t index = core->memory.read<uint8_t>(dataBase + y * 240 + x))
                drawBgPixel(bg, i, U8TO16(palette, index * 2) | BIT(15));
        }
    }
    else { // Direct color bitmap
        // Get the bitmap size
        uint8_t sizeX = (mode == 5) ? 160 : 240;
        uint8_t sizeY = (mode == 5) ? 128 : 160;

        // Draw a line of the layer
        for (int i = 0; i < 240; i++) {
            // Increment the rotscaled coordinates and remove the fraction
            int x = (rotscaleX += bgPA[bg - 2]) >> 8;
            int y = (rotscaleY += bgPC[bg - 2]) >> 8;

            // Don't draw anything on display area overflow
            if (x < 0 || x >= sizeX || y < 0 || y >= sizeY)
                continue;

            // Draw a pixel, ignoring transparency
            uint16_t pixel = core->memory.read<uint16_t>(dataBase + (y * sizeX + x) * 2);
            drawBgPixel(bg, i, pixel | BIT(15));
        }
    }

    // Increment the internal registers at the end of the scanline
    internalX[bg - 2] += bgPB[bg - 2];
    internalY[bg - 2] += bgPD[bg - 2];
}

// Object widths and heights by shape and size
static const uint8_t objSizes[] = {
    8, 8, 16, 16, 32, 32, 64, 64, // Square
    16, 8, 32, 8, 32, 16, 64, 32, // Horizontal
    8, 16, 8, 32, 16, 32, 32, 64, // Vertical
    0, 0, 0, 0, 0, 0, 0, 0 // Prohibited
};

void Gpu2D::sortObjects() {
    // Note which lines each object that changed may be on: a line's mask can have some too many, but none too few
    auto mark = [&](int i, uint32_t attrs, bool on) {
        if ((attrs & 0x300) == 0x200) return; // Turned off
        int top = attrs & 0xFF, height = objSizes[((attrs >> 11) & 0x18) | ((attrs >> 29) & 0x6) | 1] << ((attrs & 0x300) == 0x300);
        if (top >= 192) top -= 256;
        if (attrs & BIT(12)) height += 15; // Mosaic shows a line on the ones after it
        for (int y = std::max(top, 0), end = std::min(top + height, 160); y < end; y++) {
            if (on) objLines[y][i >> 5] |= BIT(i & 31); else objLines[y][i >> 5] &= ~BIT(i & 31);
        }
    };
    if (!objLinesReady) {
        objLinesReady = true;
        memset(objLines, 0, sizeof(objLines));
        for (int i = 0; i < 128; i++) mark(i, objRaw[i], true);
    }
    for (int i = 0; i < 128; i++) {
        uint32_t attrs = U8TO32(oam, i * 8);
        if (attrs == objRaw[i]) continue;
        mark(i, objRaw[i], false);
        mark(i, objRaw[i] = attrs, true);
    }
}

bool Gpu2D::drawObjects(int line, bool window) {
    bool drawn = false;
    sortObjects();
    objFrom = 240;
    objTo = 0;

    // Loop through and draw the 128 sprites in OAM
    for (int i = 0; i < 128; i++) {
        // Go straight to the next that may be on the line
        uint32_t left = objLines[line][i >> 5] >> (i & 31);
        if (!left) { i |= 31; continue; }
        i += __builtin_ctz(left);

        // Skip objects that are disabled, are/aren't window type, or aren't on the line, by what their first 2 attributes
        // gave when they last changed, as worked out below
        uint32_t attrs = U8TO32(oam, i * 8);
        if (attrs != objAttrs[i]) {
            uint8_t byte = attrs >> 8;
            objAttrs[i] = attrs;
            objPass[i] = ((byte & 0x3) == 2) ? 0 : (((byte >> 2) & 0x3) == 2) ? 1 : 2;
            int top = attrs & 0xFF;
            objTop[i] = (top >= 192) ? (top - 256) : top;
            objHeight[i] = objSizes[((attrs >> 11) & 0x18) | ((attrs >> 29) & 0x6) | 1] << ((attrs & 0x300) == 0x300);
        }
        if (objPass[i] != (window ? 1 : 2) ||
                uint32_t(((attrs & BIT(12)) ? (line - (line % (((mosaic >> 12) & 0xF) + 1))) : line) - objTop[i]) >= objHeight[i])
            continue;

        drawn = true;

        // Get an object's 6 attribute bytes (the unused 2 bytes are for rotscale)
        uint16_t object[3] = { U8TO16(oam, i * 8 + 0), U8TO16(oam, i * 8 + 2), U8TO16(oam, i * 8 + 4) };

        // Get the object's dimensions based on its shape and size
        uint8_t type = (object[0] >> 10) & 0x3;
        const uint8_t *size = &objSizes[((object[0] >> 11) & 0x18) | ((object[1] >> 13) & 0x6)];
        const uint8_t width = size[0];
        const uint8_t height = size[1];

        // Double the object bounds for rotscale objects with the double size bit set
        bool shift = ((object[0] & 0x300) == 0x300);
        uint8_t width2 = width << shift;
        uint8_t height2 = height << shift;

        // Get the Y coordinate and wrap it around if it exceeds the screen bounds
        int y = object[0] & 0xFF;
        if (y >= 192) y -= 256;

        // Adjust the Y-coordinate within the sprite based on vertical mosaic
        int spriteY = ((object[0] & BIT(12)) ? (line - (line % (((mosaic >> 12) & 0xF) + 1))) : line) - y;
        if (spriteY < 0 || spriteY >= height2)
            continue;

        // Get the X coordinate and wrap it around if it exceeds the screen bounds
        int x = object[1] & 0x1FF;
        if (x >= 256) x -= 512;

        if (x >= 240 || x + width2 <= 0) continue;
        objFrom = std::min(objFrom, std::max(x, 0));
        objTo = std::max(objTo, std::min(x + width2, 240));

        // Objects are higher priority than background layers, so the priority is given a little boost
        int8_t priority = ((object[2] >> 10) & 0x3) - 1;

        // Get the base tile address
        uint32_t tileBase = 0x6010000 + (object[2] & 0x3FF) * 32;

        if (object[0] & BIT(8)) { // Rotscale
            // Get the rotscale parameters
            int16_t params[4] = {
                (int16_t)U8TO16(oam, ((object[1] >> 9) & 0x1F) * 0x20 + 0x06),
                (int16_t)U8TO16(oam, ((object[1] >> 9) & 0x1F) * 0x20 + 0x0E),
                (int16_t)U8TO16(oam, ((object[1] >> 9) & 0x1F) * 0x20 + 0x16),
                (int16_t)U8TO16(oam, ((object[1] >> 9) & 0x1F) * 0x20 + 0x1E)
            };

            if (object[0] & BIT(13)) { // 8-bit
                int mapWidth = (dispCnt & BIT(6)) ? width : 128;

                uint8_t *pal = &palette[0x200];

                // Draw a line of the object
                for (int j = 0; j < width2; j++) {
                    int offset = x + j;
                    if (offset < 0 || offset >= 240) continue;

                    // Calculate the rotscaled X coordinate relative to the object
                    int rotscaleX = ((params[0] * (j - width2 / 2) + params[1] * (spriteY - height2 / 2)) >> 8) + width / 2;
                    if (rotscaleX < 0 || rotscaleX >= width) continue;

                    // Calculate the rotscaled Y coordinate relative to the object
                    int rotscaleY = ((params[2] * (j - width2 / 2) + params[3] * (spriteY - height2 / 2)) >> 8) + height / 2;
                    if (rotscaleY < 0 || rotscaleY >= height) continue;

                    // Get the palette index for the current pixel
                    uint8_t index = core->memory.read<uint8_t>(tileBase +
                        ((rotscaleY / 8) * mapWidth + rotscaleY % 8) * 8 + (rotscaleX / 8) * 64 + rotscaleX % 8);

                    if (index && type == 2) { // Object window
                        // Mark object window pixels with an extra bit, and don't draw anything
                        objWindow[offset] = true;
                    }
                    else {
                        // Draw a pixel, marking semi-transparent pixels with an extra bit
                        if (index)
                            drawObjPixel(offset, ((type == 1) << 25) | BIT(15) | U8TO16(pal, index * 2), priority);

                        // Update the priority even if the pixel is transparent
                        // This is a quirky behavior of the GBA
                        if (priority < priorities[0][offset] && blendBits[0][offset] == 4)
                            priorities[0][offset] = priority;
                    }
                }
            }
            else { // 4-bit
                int mapWidth = (dispCnt & BIT(6)) ? width : 256;

                // Get the object's palette
                // In 4-bit mode, the object can select from multiple 16-color palettes
                int player;
                const uint8_t *pal = spriteColors(&palette[0x200 + ((object[2] & 0xF000) >> 12) * 32], player);

                // Draw a line of the object
                for (int j = 0; j < width2; j++) {
                    int offset = x + j;
                    if (offset < 0 || offset >= 240) continue;

                    // Calculate the rotscaled X coordinate relative to the object
                    int rotscaleX = ((params[0] * (j - width2 / 2) + params[1] * (spriteY - height2 / 2)) >> 8) + width / 2;
                    if (rotscaleX < 0 || rotscaleX >= width) continue;

                    // Calculate the rotscaled Y coordinate relative to the object
                    int rotscaleY = ((params[2] * (j - width2 / 2) + params[3] * (spriteY - height2 / 2)) >> 8) + height / 2;
                    if (rotscaleY < 0 || rotscaleY >= height) continue;

                    // Get the palette index for the current pixel
                    uint8_t index = core->memory.read<uint8_t>(tileBase +
                        ((rotscaleY / 8) * mapWidth + rotscaleY % 8) * 4 + (rotscaleX / 8) * 32 + (rotscaleX % 8) / 2);
                    index = (rotscaleX & 1) ? ((index & 0xF0) >> 4) : (index & 0x0F);

                    if (index && type == 2) { // Object window
                        // Mark object window pixels with an extra bit, and don't draw anything
                        objWindow[offset] = true;
                    }
                    else {
                        // Draw a pixel, marking semi-transparent pixels with an extra bit
                        if (index)
                            drawObjPixel(offset, ((type == 1) << 25) | BIT(15) | U8TO16(pal, index * 2), priority);

                        // Update the priority even if the pixel is transparent
                        // This is a quirky behavior of the GBA
                        if (priority < priorities[0][offset] && blendBits[0][offset] == 4)
                            priorities[0][offset] = priority;
                    }
                }
            }
        }
        else if (object[0] & BIT(13)) { // 8-bit
            // Adjust the current tile to align with the current Y coordinate relative to the object
            int mapWidth = (dispCnt & BIT(6)) ? width : 128;
            if (object[1] & BIT(13)) // Vertical flip
                tileBase += (7 - (spriteY % 8) + ((height - 1 - spriteY) / 8) * mapWidth) * 8;
            else
                tileBase += ((spriteY % 8) + (spriteY / 8) * mapWidth) * 8;

            uint8_t *pal = &palette[0x200];

            // Draw a line of the object, reading the palette indices of each tile's row at once
            uint64_t indices = 0;
            for (int j = 0; j < width; j++) {
                if (!(j & 7)) {
                    uint32_t indexAddr = tileBase + (j / 8) * 64;
                    indices = core->memory.read<uint32_t>(indexAddr) |
                        ((uint64_t)core->memory.read<uint32_t>(indexAddr + 4) << 32);

                }

                // Determine the horizontal pixel offset based on whether or not the sprite is horizontally flipped
                int offset = (object[1] & BIT(12)) ? (x + width - j - 1) : (x + j);
                if (offset < 0 || offset >= 240) continue;

                // Get the palette index for the current pixel
                uint8_t index = indices >> ((j & 7) * 8);

                if (index && type == 2) { // Object window
                    // Mark object window pixels with an extra bit, and don't draw anything
                    objWindow[offset] = true;
                }
                else {
                    // Draw a pixel, marking semi-transparent pixels with an extra bit
                    if (index)
                        drawObjPixel(offset, ((type == 1) << 25) | BIT(15) | U8TO16(pal, index * 2), priority);

                    // Update the priority even if the pixel is transparent
                    // This is a quirky behavior of the GBA
                    if (priority < priorities[0][offset] && blendBits[0][offset] == 4)
                        priorities[0][offset] = priority;
                }
            }
        }
        else { // 4-bit
            // Adjust the current tile to align with the current Y coordinate relative to the object
            int mapWidth = (dispCnt & BIT(6)) ? width : 256;
            if (object[1] & BIT(13)) // Vertical flip
                tileBase += (7 - (spriteY % 8) + ((height - 1 - spriteY) / 8) * mapWidth) * 4;
            else
                tileBase += ((spriteY % 8) + (spriteY / 8) * mapWidth) * 4;

            // Get the palette of the object
            // In 4-bit mode, the object can select from multiple 16-color palettes
            int player;
            const uint8_t *pal = spriteColors(&palette[0x200 + ((object[2] & 0xF000) >> 12) * 32], player);
            const int row = (object[1] & BIT(13)) ? 7 - spriteY % 8 : spriteY % 8;
            const uint8_t *others = nullptr;

            // Draw a line of the object, reading the palette indices of each tile's row at once
            uint32_t indices = 0;
            for (int j = 0; j < width; j++) {
                if (!(j & 7)) {
                    indices = core->memory.read<uint32_t>(tileBase + (j / 8) * 32);
                    if (player >= 0 && (others = otherBlock(player, tileBase + (j / 8) * 32 - row * 4))) others += row * 8;
                }

                // Determine the horizontal pixel offset based on whether or not the sprite is horizontally flipped
                int offset = (object[1] & BIT(12)) ? (x + width - j - 1) : (x + j);
                if (offset < 0 || offset >= 240) continue;

                // Get the palette index for the current pixel
                uint8_t index = (indices >> ((j & 7) * 4)) & 0xF;
                uint16_t color = U8TO16(pal, index * 2);
                if (others && others[j & 7]) {
                    color = gbaBlockColors[player][others[j & 7] - 1];
                    index = color ? 1 : 0;
                }

                if (index && type == 2) { // Object window
                    // Mark object window pixels with an extra bit, and don't draw anything
                    objWindow[offset] = true;
                }
                else {
                    // Draw a pixel, marking semi-transparent pixels with an extra bit
                    if (index)
                        drawObjPixel(offset, ((type == 1) << 25) | BIT(15) | color, priority);

                    // Update the priority even if the pixel is transparent
                    // This is a quirky behavior of the GBA
                    if (priority < priorities[0][offset] && blendBits[0][offset] == 4)
                        priorities[0][offset] = priority;
                }
            }
        }
    }
    return drawn;
}

void Gpu2D::writeDispCnt(uint16_t mask, uint16_t value) {
    // Write to the DISPCNT register
    dispCnt = (dispCnt & ~mask) | (value & mask);
}

void Gpu2D::writeBgCnt(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGCNT registers
    if (bg < 2) mask &= 0xDFFF;
    bgCnt[bg] = (bgCnt[bg] & ~mask) | (value & mask);
}

void Gpu2D::writeBgHOfs(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGHOFS registers
    mask &= 0x01FF;
    bgHOfs[bg] = (bgHOfs[bg] & ~mask) | (value & mask);
}

void Gpu2D::writeBgVOfs(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGVOFS registers
    mask &= 0x01FF;
    bgVOfs[bg] = (bgVOfs[bg] & ~mask) | (value & mask);
}

void Gpu2D::writeBgPA(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGPA registers
    bgPA[bg - 2] = (bgPA[bg - 2] & ~mask) | (value & mask);
}

void Gpu2D::writeBgPB(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGPB registers
    bgPB[bg - 2] = (bgPB[bg - 2] & ~mask) | (value & mask);
}

void Gpu2D::writeBgPC(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGPC registers
    bgPC[bg - 2] = (bgPC[bg - 2] & ~mask) | (value & mask);
}

void Gpu2D::writeBgPD(int bg, uint16_t mask, uint16_t value) {
    // Write to one of the BGPD registers
    bgPD[bg - 2] = (bgPD[bg - 2] & ~mask) | (value & mask);
}

void Gpu2D::writeBgX(int bg, uint32_t mask, uint32_t value) {
    // Write to one of the BGX registers
    mask &= 0x0FFFFFFF;
    bgX[bg - 2] = (bgX[bg - 2] & ~mask) | (value & mask);

    // Extend the sign to 32 bits
    if (bgX[bg - 2] & BIT(27)) bgX[bg - 2] |= 0xF0000000; else bgX[bg - 2] &= ~0xF0000000;

    // Reload the internal register
    internalX[bg - 2] = bgX[bg - 2];
}

void Gpu2D::writeBgY(int bg, uint32_t mask, uint32_t value) {
    // Write to one of the BGY registers
    mask &= 0x0FFFFFFF;
    bgY[bg - 2] = (bgY[bg - 2] & ~mask) | (value & mask);

    // Extend the sign to 32 bits
    if (bgY[bg - 2] & BIT(27)) bgY[bg - 2] |= 0xF0000000; else bgY[bg - 2] &= ~0xF0000000;

    // Reload the internal register
    internalY[bg - 2] = bgY[bg - 2];
}

void Gpu2D::writeWinH(int win, uint16_t mask, uint16_t value) {
    // Write to one of the WINH registers
    if (mask & 0x00FF) winX2[win] = (value & 0x00FF) >> 0;
    if (mask & 0xFF00) winX1[win] = (value & 0xFF00) >> 8;

    // Invert the window if X1 exceeds X2
    if ((winHFlip[win] = (winX1[win] > winX2[win])))
        std::swap(winX1[win], winX2[win]);
}

void Gpu2D::writeWinV(int win, uint16_t mask, uint16_t value) {
    // Write to one of the WINV registers
    if (mask & 0x00FF) winY2[win] = (value & 0x00FF) >> 0;
    if (mask & 0xFF00) winY1[win] = (value & 0xFF00) >> 8;
}

void Gpu2D::writeWinIn(uint16_t mask, uint16_t value) {
    // Write to the WININ register
    mask &= 0x3F3F;
    winIn = (winIn & ~mask) | (value & mask);
}

void Gpu2D::writeWinOut(uint16_t mask, uint16_t value) {
    // Write to the WINOUT register
    mask &= 0x3F3F;
    winOut = (winOut & ~mask) | (value & mask);
}

void Gpu2D::writeMosaic(uint16_t mask, uint16_t value) {
    // Write to the MOSAIC register
    mosaic = (mosaic & ~mask) | (value & mask);
}

void Gpu2D::writeBldCnt(uint16_t mask, uint16_t value) {
    // Write to the BLDCNT register
    mask &= 0x3FFF;
    bldCnt = (bldCnt & ~mask) | (value & mask);
}

void Gpu2D::writeBldAlpha(uint16_t mask, uint16_t value) {
    // Write to the BLDALPHA register
    mask &= 0x1F1F;
    bldAlpha = (bldAlpha & ~mask) | (value & mask);
}

void Gpu2D::writeBldY(uint8_t value) {
    // Write to the BLDY register
    bldY = value & 0x1F;
    if (bldY > 16) bldY = 16;
}

