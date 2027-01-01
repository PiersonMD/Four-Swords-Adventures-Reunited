#include <cstdlib>
#include <cstring>
#include <map>
#include <coreinit/memdefaultheap.h>
#include <gx2/clear.h>
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/state.h>
#include <gx2/utils.h>
#include "drawing.h"
#include "laundry.h"
#include "system.h"
#include "textures.h"
#include "tv.h"

extern "C" int screenKeep(GX2Surface *surface); // In screen.c
extern "C" const uint8_t gx_vertex_gsh[], lit_vertex_gsh[];

DrawStats drawStats = {};
uint32_t drawnFrames = 0;
bool drawingOff = false;
bool pictureWanted = false, pictureNext = false;
int pictureNumber = 0;
int fastSurfaces = 0;

void problem(const char *what, uint32_t detail) {
    static std::map<const char *, int> said;
    drawStats.problems++;
    if (said[what]++ < 3) note("Drawing: %s (%x)", what, (unsigned)detail);
}

namespace Drawing {

GX2ColorBuffer pictures[2];
GX2Texture pictureTextures[2];
int target = 0;
GX2DepthBuffer depth;
GX2ColorBuffer mist;
GX2Texture mistTexture;
GX2ContextState *context;
WHBGfxShaderGroup vertexGroup;
GX2PixelShader *plainShader;
GX2Sampler samplers[2][3][3];

GX2PixelShader *makeShader(const GxShader &s) {
    GX2PixelShader *p = (GX2PixelShader *)calloc(1, sizeof(GX2PixelShader));
    p->size = s.code.size() * 4;
    p->program = MEMAllocFromDefaultHeapEx(p->size, GX2_SHADER_PROGRAM_ALIGNMENT);
    for (size_t i = 0; i < s.code.size(); i++) ((uint32_t *)p->program)[i] = __builtin_bswap32(s.code[i]);
    p->mode = GX2_SHADER_MODE_UNIFORM_REGISTER;
    p->regs.sq_pgm_resources_ps = s.registers;
    p->regs.sq_pgm_exports_ps = s.depth ? 3 : 2;
    p->regs.spi_ps_in_control_0 = 0x14000000 | s.inputs.size();
    p->regs.num_spi_ps_input_cntl = s.inputs.size();
    for (size_t i = 0; i < s.inputs.size(); i++) p->regs.spi_ps_input_cntls[i] = 0x100 | s.inputs[i];
    p->regs.cb_shader_mask = 15;
    p->regs.cb_shader_control = 1;
    p->regs.db_shader_control = (s.depth ? 1 : 0x10) | (s.kills ? 0x40 : 0);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_SHADER, p->program, p->size);
    drawStats.shaders++;
    return p;
}



static bool keepSurface(GX2Surface &s) {
    // In the fast memory if there's room, where it has to be given back whenever the HOME menu opens
    const int kept = screenKeep(&s);
    fastSurfaces += kept == 2;
    return kept;
}

static bool loadVertexShader() {
    vertexGroup.vertexShader = WHBGfxLoadGFDVertexShader(0, gx_vertex_gsh);
    if (!vertexGroup.vertexShader) return false;
    static const char *const names[] = { "position", "color0", "color1", "tex0", "tex1", "tex2", "tex3", "tex4", "tex5", "tex6", "tex7" };
    for (int i = 0; i < 11; i++) {
        const bool coords = i >= 3;
        if (!WHBGfxInitShaderAttribute(&vertexGroup, names[i], 0, coords ? vertexBytes(i - 3) : i * 16,
                coords ? GX2_ATTRIB_FORMAT_FLOAT_32_32_32 : GX2_ATTRIB_FORMAT_FLOAT_32_32_32_32))
            return false;
    }
    return WHBGfxInitFetchShader(&vertexGroup);
}

static bool makeBuffers() {
    for (uint32_t i = 0; i < BUFFERS; i++) {
        indexBuffers[i] = (uint16_t *)MEMAllocFromDefaultHeapEx(INDICES * 2, 64);
        vertexBuffers[i] = (uint8_t *)MEMAllocFromDefaultHeapEx(VERTICES * sizeof(GxVertex), GX2_VERTEX_BUFFER_ALIGNMENT);
        if (!indexBuffers[i] || !vertexBuffers[i]) return false;
    }
    return true;
}

static bool makePicture(int i, GX2TileMode tiling) {
    GX2Surface &s = pictures[i].surface;
    pictures[i].viewNumSlices = 1;
    if (!makeSurface(s, W * SCALE, H * SCALE, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_COLOR_BUFFER | GX2_SURFACE_USE_TEXTURE,
            tiling, i > 0))
        return false;
    if (!i && !keepSurface(s)) return false;
    GX2InitColorBufferRegs(&pictures[i]);
    textureOf(pictureTextures[i], s);
    return true;
}

static bool makeMist() {
    mist.viewNumSlices = 1;
    if (!makeSurface(mist.surface, W * SCALE / MIST_PART, H * SCALE / MIST_PART, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8,
            GX2_SURFACE_USE_COLOR_BUFFER | GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_DEFAULT, false))
        return false;
    if (!keepSurface(mist.surface)) return false;
    GX2InitColorBufferRegs(&mist);
    textureOf(mistTexture, mist.surface);
    return true;
}

static bool makeDepth() {
    depth.viewNumSlices = 1;
    if (!makeSurface(
            depth.surface, W * SCALE, H * SCALE, GX2_SURFACE_FORMAT_FLOAT_R32, GX2_SURFACE_USE_DEPTH_BUFFER, GX2_TILE_MODE_DEFAULT, false))
        return false;
    if (!keepSurface(depth.surface)) return false;
    GX2InitDepthBufferRegs(&depth);
    return true;
}

static void makeSamplers() {
    static const GX2TexClampMode wraps[3] = { GX2_TEX_CLAMP_MODE_CLAMP, GX2_TEX_CLAMP_MODE_WRAP, GX2_TEX_CLAMP_MODE_MIRROR };
    for (int smooth = 0; smooth < 2; smooth++)
        for (int s = 0; s < 3; s++)
            for (int t = 0; t < 3; t++) {
                GX2Sampler *sampler = &samplers[smooth][s][t];
                GX2InitSampler(sampler, GX2_TEX_CLAMP_MODE_CLAMP, smooth ? GX2_TEX_XY_FILTER_MODE_LINEAR : GX2_TEX_XY_FILTER_MODE_POINT);
                GX2InitSamplerClamping(sampler, wraps[s], wraps[t], GX2_TEX_CLAMP_MODE_CLAMP);
            }
}

static void makePlainShader() {
    // One stage that gives the texture's color
    static Gx plain;
    plain.bp[STAGE_ORDERS] = 64;
    plain.bp[STAGE_COLORS] = 0x08FFF8;
    plain.bp[STAGE_COLORS + 1] = 0x08FFC0;
    plain.bp[ALPHA_TEST] = 0x3F0000; // Always passes
    plain.bp[0xF6] = 4; // Colors in their usual order
    plain.bp[0xF7] = 14;
    static const bool none[8] = {};
    plainShader = makeShader(GxShader(GxShader::key(plain, none)));
}

static void clearAll() {
    GX2ClearColor(&pictures[target], 0, 0, 0, 1);
    GX2ClearDepthStencilEx(&depth, 1, 0, GX2_CLEAR_FLAGS_BOTH);
}

} // namespace Drawing

using namespace Drawing;

bool startDrawing(Gx &g) {
    if (!WHBGfxInit()) return false;
    GX2SetTVEnable(FALSE); // Until there's a picture
    GX2SetDRCEnable(FALSE);
    if (!loadVertexShader() || !makeBuffers()) return false;
    if (!makePicture(0, GX2_TILE_MODE_DEFAULT)) return false;
#ifdef CHECK_PICTURES
    if (!makePicture(1, GX2_TILE_MODE_LINEAR_ALIGNED)) return false;
#endif
    if (!makeDepth() || !makeMist()) return false;
    makeSamplers();
    makePlainShader();
    context = (GX2ContextState *)MEMAllocFromDefaultHeapEx(sizeof(GX2ContextState), GX2_CONTEXT_STATE_ALIGNMENT);
    if (!context) return false;
    GX2SetupContextStateEx(context, TRUE);
    clearAll();
    g.onDraw = onDraw;
#ifdef GAME_NAVI // Its models are thousands of small draws. The main game has few, and stays as it was
    g.onWhole = drawWhole;
    lightShader = WHBGfxLoadGFDVertexShader(0, lit_vertex_gsh);
    if (!lightShader) note("No shader for light"); // The processor does it then
#endif
    g.onCopy = onCopy;
#ifndef GAME_NAVI
    startLaundry(g);
#endif
    return true;
}

void stopDrawing(bool closes) {
    if (!closes) {
        // The other game comes after this one, and the screens would show memory that's something else by then. They're on again with its first picture
        waitForScreens();
        GX2SetTVEnable(FALSE);
        GX2SetDRCEnable(FALSE);
        GX2DrawDone();
        GX2WaitForVsync();
    }
    WHBGfxShutdown(); // It waits for the chip itself, if the screens are still ours
}

bool drawsSharp() { return GxShader::sharp; }
void drawSharp(bool on) {
    if (on != GxShader::sharp) known = false; // The next draw takes other shaders
    GxShader::sharp = on;
}

void drawAnew() {
    // The picture was lost with the screens, and may be somewhere else now
    drawing = known = false;
    forgetHeld();
    onLayer = NOT_SOFT;
    matrixSet = true;
    textureOf(pictureTextures[0], pictures[0].surface);
    textureOf(mistTexture, mist.surface);
    target = 0;
    clearAll();
}
