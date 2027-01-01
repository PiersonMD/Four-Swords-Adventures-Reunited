#include <cstdio>
#include <cstring>
#include <gx2/clear.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include "drawing.h"
#include "folder.h"
#include "gba.h"
#include "kept-vertices.h"
#include "small-picture.h"
#include "textures.h"
#include "tv.h"
using namespace Drawing;

void drawPart(const GX2Texture *t, float x0, float y0, float x1, float y1, bool smooth, PartMode mode, const float *depths,
    const GX2PixelShader *shader) {
    // On whatever is set to be drawn to
    matrixSet = true;
    GX2SetFetchShader(&vertexGroup.fetchShader);
    GX2SetVertexShader(vertexGroup.vertexShader);
    GX2SetPixelShader(shader ? shader : plainShader);
    GX2SetPixelTexture(t, 0);
    GX2SetPixelSampler(&samplers[smooth][0][0], 0);
    GX2SetDepthOnlyControl(depths != nullptr, FALSE, depths ? GX2_COMPARE_FUNC_LEQUAL : GX2_COMPARE_FUNC_ALWAYS);
    GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, FALSE, FALSE);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, mode != REPLACE, FALSE, TRUE);
    if (mode != REPLACE)
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD);
    const GX2ChannelMask none = GX2ChannelMask(0);
    GX2SetTargetChannelMasks(mode == LAY_OVER ? GX2ChannelMask(7) : mode == ADD_ALPHA ? GX2ChannelMask(8) : GX2_CHANNEL_MASK_RGBA, none, none, none, none, none, none, none);
    sendBatch();
    GxVertex *corners = (GxVertex *)makeRoom(4, 6, sizeof(GxVertex));
    memset((void *)corners, 0, 4 * sizeof(GxVertex));
    for (int i = 0; i < 4; i++) {
        const bool right = i & 1, bottom = i & 2;
        GxVertex &c = corners[i];
        c.pos[0] = right ? 1 : -1;
        c.pos[1] = bottom ? -1 : 1;
        c.pos[2] = depths ? depths[bottom] : 0;
        c.pos[3] = 1;
        c.tex[0][0] = right ? x1 : x0;
        c.tex[0][1] = bottom ? y1 : y0;
        c.tex[0][2] = 1;
    }
    static const uint16_t order[6] = { 0, 1, 2, 2, 1, 3 };
    memcpy(indexBuffers[buffer] + usedIndices, order, sizeof(order));
    addToBatch(4, 6);
    sendBatch();
    known = false;
    matrixSet = true;
}

bool beginExtraPicture() {
    if (drawing || !drawnFrames || chipBusy()) return false;
    mustWait = false;
    return true;
}
void endPicture() {
    drawing = false; // So the wait for the next buffer can be left until it's needed
    endTiming();
    nextBuffer();
}

namespace Drawing {

// --- Copies: how the game shows its finished picture, or makes a texture of a part of it ---

static void savePicture() {
    // Read the picture back, for checking against the exact renderer. Cemu only gives back what's drawn in plain rows
    if (!target) return;
    const GX2Surface &plain = pictures[1].surface;
    GX2DrawDone();
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU, plain.image, plain.imageSize);
    char path[120];
    snprintf(path, sizeof(path), OWN_FILE("shot%d.ppm"), pictureNumber);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6 %d %d 255\n", W, H); // One pixel for each of the game's
    static uint8_t line[W * 3];
    for (int y = 0; y < H; y++) {
        const uint8_t *p = (uint8_t *)plain.image + y * SCALE * plain.pitch * 4;
        for (int x = 0; x < W; x++) memcpy(line + x * 3, p + x * SCALE * 4, 3);
        fwrite(line, 1, sizeof(line), f);
    }
    fclose(f);
}

static void saveForTests() {
    if (!pictureWanted) return;
    pictureWanted = false;
    savePicture();
    char path[120];
    snprintf(path, sizeof(path), OWN_FILE("gba%d.ppm"), pictureNumber);
    if (gbaPorts) saveGbaScreens(path);
}

static void copyToScreens(const PartOf &part) {
    saveForTests();
    drawSmall(part); // While the chip is still set up for the game
    showOnScreens(part);
    drawnFrames++;
    measureLayers();
    if (pictures[1].surface.image) target = pictureNext;
    endPicture();
    smallIsSent();
    freeOldTextures();
    freeOldVertices();
}

static void copyToTexture(const Gx &g, const PartOf &part, int w, int h) {
    const uint32_t copy = g.bp[COPY], address = (g.bp[COPY_ADDRESS] & 0xFFFFFF) << 5;
    const int half = copy >> 9 & 1, format = (copy >> 4 & 7) | (copy & 8);
    if (format != 4 && format != 5 && format != 6) problem("a copy's format", format | copy << 8);
    w >>= half;
    h >>= half;
    Cached *to = textureForCopy(address, w, h);
    if (!to) return;
    // Without room for alpha in the format, it reads as solid, whatever the picture had
    const uint32_t parts = format == 4 ? 0x00010205 : 0x00010203;
    if (to->texture.compMap != parts) {
        to->texture.compMap = parts;
        GX2InitTextureRegs(&to->texture);
    }
    GX2ColorBuffer into = {};
    into.surface = to->texture.surface;
    into.surface.use = GX2SurfaceUse(GX2_SURFACE_USE_COLOR_BUFFER | GX2_SURFACE_USE_TEXTURE);
    into.viewNumSlices = 1;
    GX2InitColorBufferRegs(&into);
    GX2SetColorBuffer(&into, GX2_RENDER_TARGET_0);
    GX2SetViewport(0, 0, w * SCALE, h * SCALE, 0, 1);
    GX2SetScissor(0, 0, w * SCALE, h * SCALE);
    drawPart(part.texture, part.x0, part.y0, part.x1, part.y1, half);
    GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, into.surface.image, into.surface.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, into.surface.image, into.surface.imageSize);
}

static void clearPicture(const Gx &g) {
    auto part = [&](GxRegister r, int shift) { return (g.bp[r] >> shift & 255) / 255.0f; };
    GX2ClearColor(
        &pictures[target], part(CLEAR_ALPHA_RED, 0), part(CLEAR_GREEN_BLUE, 8), part(CLEAR_GREEN_BLUE, 0), part(CLEAR_ALPHA_RED, 8));
    GX2ClearDepthStencilEx(&depth, (g.bp[CLEAR_DEPTH] & 0xFFFFFF) / 16777215.0f, 0, GX2_CLEAR_FLAGS_BOTH);
}

void onCopy(Gx &g) {
    if (drawingOff) return;
    const uint32_t copy = g.bp[COPY], from = g.bp[COPY_TOP_LEFT], size = g.bp[COPY_SIZE];
    const bool toScreens = copy & 0x4000, clear = copy & 0x800;
    const int x = from & 1023, y = from >> 10 & 1023;
    const int w = std::min(W - x, int(size & 1023) + 1), h = std::min(H - y, int(size >> 10 & 1023) + 1);
    if (w <= 0 || h <= 0) return;
    drawHeld();
    if (onLayer) endLayer();
    sendBatch();
    if (!drawing) prepare();
    const GX2Surface &picture = pictures[target].surface;
    GX2Invalidate(GX2_INVALIDATE_MODE_COLOR_BUFFER, picture.image, picture.imageSize);
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, picture.image, picture.imageSize);
    const PartOf part = { &pictureTextures[target], float(x) / W, float(y) / H, float(x + w) / W, float(y + h) / H };
    if (toScreens) copyToScreens(part);
    else copyToTexture(g, part, w, h);
    if (clear) {
        if (w < 600 || h < 440) problem("clearing part of the picture", w | h << 16);
        clearPicture(g);
    }
    drawing = false;
}

} // namespace Drawing
