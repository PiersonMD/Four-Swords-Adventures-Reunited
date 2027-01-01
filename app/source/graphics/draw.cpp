#include <cstring>
#include <map>
#include <vector>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include "drawing.h"
#include "kept-vertices.h"
#include "lit.h"
#include "test-script.h"
#include "textures.h"

namespace Drawing {

// --- Settings ---

static bool addsColor(const Gx &g) { return (g.bp[BLEND_MODE] >> 5 & 7) == 1; } // Instead of mixing

static void setLayerBlending(const Gx &g) {
    // The layer collects colors already multiplied, and in its alpha how much of the picture behind it they hide. For light it's only
    // the sum of the alphas
    if (onLayer == LIGHT)
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD, TRUE, GX2_BLEND_MODE_ONE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD);
    else if (addsColor(g)) // Hides nothing
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD);
    else
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_COMBINE_MODE_ADD);
    GX2SetColorControl(GX2_LOGIC_OP_COPY, 1, FALSE, TRUE);
    const GX2ChannelMask none = GX2ChannelMask(0);
    GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, none, none, none, none, none, none, none);
}

bool withLight = false;

static void setBlending(Gx &g) {
    if (withLight) {
        GX2SetBlendControl(GX2_RENDER_TARGET_0, GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_SRC_COLOR, GX2_BLEND_COMBINE_MODE_ADD, TRUE,
            GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_ONE, GX2_BLEND_COMBINE_MODE_ADD);
        GX2SetColorControl(GX2_LOGIC_OP_COPY, 1, FALSE, TRUE);
        const GX2ChannelMask none = GX2ChannelMask(0);
        GX2SetTargetChannelMasks(GX2_CHANNEL_MASK_RGBA, none, none, none, none, none, none, none);
        return;
    }
    const uint32_t mode = g.bp[BLEND_MODE], fixed = g.bp[FIXED_ALPHA];
    const bool blend = mode & 1, logicOn = mode >> 1 & 1, writeColor = mode >> 3 & 1, writeAlpha = mode >> 4 & 1, subtract = mode >> 11 & 1;
    const bool noAlpha = (g.bp[PICTURE_FORMAT] & 7) != 1; // The picture has no alpha then, which counts as 1
    const bool cleared = (fixed & 0x1FF) == 0x100 && writeAlpha && !noAlpha; // Alpha is written as 0, whatever was drawn
    static const GX2BlendMode from[8] = { GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_DST_COLOR, GX2_BLEND_MODE_INV_DST_COLOR,
        GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_MODE_DST_ALPHA, GX2_BLEND_MODE_INV_DST_ALPHA };
    static const GX2BlendMode to[8] = { GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ONE, GX2_BLEND_MODE_SRC_COLOR, GX2_BLEND_MODE_INV_SRC_COLOR,
        GX2_BLEND_MODE_SRC_ALPHA, GX2_BLEND_MODE_INV_SRC_ALPHA, GX2_BLEND_MODE_DST_ALPHA, GX2_BLEND_MODE_INV_DST_ALPHA };
    auto forPicture = [&](GX2BlendMode m) {
        if (noAlpha && m == GX2_BLEND_MODE_DST_ALPHA) return GX2_BLEND_MODE_ONE;
        if (noAlpha && m == GX2_BLEND_MODE_INV_DST_ALPHA) return GX2_BLEND_MODE_ZERO;
        return m;
    };
    auto forAlpha = [](GX2BlendMode m) { // The factors made of colors mean their alpha
        switch (m) {
            case GX2_BLEND_MODE_DST_COLOR: return GX2_BLEND_MODE_DST_ALPHA;
            case GX2_BLEND_MODE_INV_DST_COLOR: return GX2_BLEND_MODE_INV_DST_ALPHA;
            case GX2_BLEND_MODE_SRC_COLOR: return GX2_BLEND_MODE_SRC_ALPHA;
            case GX2_BLEND_MODE_INV_SRC_COLOR: return GX2_BLEND_MODE_INV_SRC_ALPHA;
            default: return m;
        }
    };
    GX2BlendMode s = forPicture(from[mode >> 8 & 7]), d = forPicture(to[mode >> 5 & 7]);
    bool on = blend || subtract;
    if (subtract) s = d = GX2_BLEND_MODE_ONE;
    if (cleared && !on && !logicOn) s = GX2_BLEND_MODE_ONE, d = GX2_BLEND_MODE_ZERO, on = true;
    const GX2BlendCombineMode how = subtract ? GX2_BLEND_COMBINE_MODE_REV_SUB : GX2_BLEND_COMBINE_MODE_ADD;
    if (cleared)
        GX2SetBlendControl(GX2_RENDER_TARGET_0, s, d, how, TRUE, GX2_BLEND_MODE_ZERO, GX2_BLEND_MODE_ZERO, GX2_BLEND_COMBINE_MODE_ADD);
    else GX2SetBlendControl(GX2_RENDER_TARGET_0, s, d, how, TRUE, forAlpha(s), forAlpha(d), how);

    static const GX2LogicOp logics[16] = { GX2_LOGIC_OP_CLEAR, GX2_LOGIC_OP_AND, GX2_LOGIC_OP_REV_AND, GX2_LOGIC_OP_COPY,
        GX2_LOGIC_OP_INV_AND, GX2_LOGIC_OP_NOP, GX2_LOGIC_OP_XOR, GX2_LOGIC_OP_OR, GX2_LOGIC_OP_NOR, GX2_LOGIC_OP_EQUIV, GX2_LOGIC_OP_INV,
        GX2_LOGIC_OP_REV_OR, GX2_LOGIC_OP_INV_COPY, GX2_LOGIC_OP_INV_OR, GX2_LOGIC_OP_NOT_AND, GX2_LOGIC_OP_SET };
    GX2SetColorControl(!on && logicOn ? logics[mode >> 12 & 15] : GX2_LOGIC_OP_COPY, on ? 1 : 0, FALSE, TRUE);
    const GX2ChannelMask none = GX2ChannelMask(0);
    GX2SetTargetChannelMasks(GX2ChannelMask((writeColor ? 7 : 0) | (writeAlpha ? 8 : 0)), none, none, none, none, none, none, none);
    if ((fixed & 0x100) && writeAlpha && !noAlpha && !cleared) problem("a fixed alpha", fixed);
}

// Everything a draw needs from the chip, but for the numbers its shader uses
struct Settings {
    uint32_t cull;
    Box scissor;
    Soft soft;
    uint32_t depth, blending, picture; // Picture: its format, and the fixed alpha
    GxShaderKey shader;
    struct {
        Cached *texture;
        int sampler;
    } maps[8];
};
static Settings current;
static std::map<GxShaderKey, GX2PixelShader *> shaders; // Each combination of the game's texture stages gets one when it first comes up
alignas(32) static float currentUniforms[GxShader::UNIFORMS][4];

// Whether two color registers come with the vertices (see gx_shader.h). Mist and sparks are hundreds of small draws that only
// differ in those
static bool carrying = false;

// The texture map that's a stack (see textures.cpp), or -1, and which of its layers the next vertices want
static int stackedMap = -1, layer = 0;
static int addressOf(int map) { return (map < 4 ? 0x94 : 0xB4) + (map & 3); } // The register with a map's place in memory

enum Change { NOTHING, CARRIED_COLORS, OTHER_LAYER, MORE };
static Change changedRegisters(const Gx &g) {
    // Compare everything the settings are made from with the last draw's, which is quicker than making them
    // Only the groups where something was set since then
    static const struct {
        Gx::BpGroup group;
        uint8_t from, count;
    } ranges[] = { { Gx::MODE, 0x00, 1 }, { Gx::STAGES, 0x06, 0x1C }, { Gx::OUTPUT, 0x25, 0x1F }, { Gx::OFFSET, 0x59, 1 },
        { Gx::PALETTE, 0x64, 2 }, { Gx::MAPS_1, 0x80, 0x14 }, { Gx::PLACES_1, 0x94, 4 }, { Gx::MAPS_2, 0x98, 0x1C }, { Gx::PLACES_2, 0xB4, 4 },
        { Gx::MAPS_3, 0xB8, 8 }, { Gx::COLORS, 0xC0, 0x20 }, { Gx::LAST, 0xEE, 0x10 } };
    static Gx::Versions seen;
    static const int CARRIED = GxShader::FIRST_CARRIED;
    static uint32_t bp[256], projections = 0;
    static int16_t colors[4][4];
    uint32_t p = projections;
    if (seen.coords != g.versions.coords) {
        seen.coords = g.versions.coords;
        p = g.xf[DUAL_TEXTURE] & 1;
        for (int i = 0; i < 8; i++) p = p << 1 | (g.xf[TEXTURE_COORDS + i] >> 1 & 1);
    }
    Change change = p == projections && seen.constants == g.versions.constants ? NOTHING : MORE;
    if (memcmp(colors, g.colors, sizeof(colors))) {
        const size_t one = sizeof(colors[0]);
        const bool others = memcmp(colors[0], g.colors[0], one * CARRIED) || memcmp(colors[CARRIED + 2], g.colors[CARRIED + 2], one);
        // The shader is another one for values beyond 8 bits
        uint32_t bits = 0;
        for (int i = CARRIED; i < CARRIED + 2; i++)
            for (int k = 0; k < 4; k++) bits |= uint16_t(colors[i][k]) | uint16_t(g.colors[i][k]);
        if (others || bits > 255) change = MORE;
        else if (change == NOTHING) change = CARRIED_COLORS;
        memcpy(colors, g.colors, sizeof(colors));
    }
    if (stackedMap >= 0) {
        uint32_t &last = bp[addressOf(stackedMap)], now = g.bp[addressOf(stackedMap)];
        if (last != now && change < OTHER_LAYER) change = OTHER_LAYER;
        last = now;
    }
    for (auto &r : ranges) {
        const uint32_t now = g.versions.bp[r.group];
        if (seen.bp[r.group] == now) continue;
        seen.bp[r.group] = now;
        if (!memcmp(bp + r.from, g.bp + r.from, r.count * 4)) continue;
        change = MORE;
        memcpy(bp + r.from, g.bp + r.from, r.count * 4);
    }
    projections = p;
    seen.constants = g.versions.constants;
    return change;
}

static uint32_t usedMaps(const Gx &g, int stages) {
    uint32_t maps = 0;
    for (int s = 0; s < stages; s++) {
        const uint32_t order = g.bp[STAGE_ORDERS + s / 2] >> (s & 1 ? 12 : 0);
        if (order & 64) maps |= 1 << (order & 7);
        if (GxShader::indirectOn(g, s)) maps |= 1 << (g.bp[INDIRECT_ORDERS] >> ((g.bp[STAGE_INDIRECT + s] & 3) * 6) & 7);
    }
    return maps;
}

static int mapToStack(const Gx &g) {
    // The first stage's, if it's a small texture of light, smoke or fire
    const uint32_t order = g.bp[STAGE_ORDERS], map = order & 7;
    if (!(order & 64)) return -1;
    const GxFront::Texture t = GxFront::texture(g, map);
    return t.format <= 3 && t.w <= 64 && t.h <= 64 ? int(map) : -1;
}

static void findSettings(Gx &g, const Box &scissor, int stages, bool carry, Settings &s) {
    memset(&s, 0, sizeof(s)); // Also what's between its parts, as it's compared whole
    s.cull = g.bp[GEN_MODE] >> 14 & 3;
    s.scissor = scissor;
    s.depth = g.bp[DEPTH_MODE] & 31;
    s.blending = g.bp[BLEND_MODE];
    s.picture = (g.bp[PICTURE_FORMAT] & 7) | (g.bp[FIXED_ALPHA] & 0x1FF) << 8;
    bool projected[8];
    for (int i = 0; i < 8; i++) projected[i] = (g.xf[TEXTURE_COORDS + i] & 2) || (g.xf[DUAL_TEXTURE] & 1);
    s.shader = GxShader::key(g, projected);
    stackedMap = carry ? mapToStack(g) : -1;
    const uint32_t maps = usedMaps(g, stages);
    for (int i = 0; i < 8; i++)
        if (maps >> i & 1) {
            const GxFront::Texture t = GxFront::texture(g, i);
            s.maps[i].texture = findTexture(g, t);
            Cached *&found = s.maps[i].texture;
            if (i == stackedMap) {
                // A copied part of the picture isn't in memory, and has another size
                Cached *stack = found && found->texture.surface.width == uint32_t(t.w) ? stackWith(found) : nullptr;
                if (stack) layer = found->layer, found = stack;
                else stackedMap = -1;
            }
            s.maps[i].sampler = t.smooth << 4 | std::min(t.wrapS, 2) << 2 | std::min(t.wrapT, 2);
        }
    s.shader.v[GxShader::CARRIED] = carry | (stackedMap + 1) << 8;
}

static bool changeLayer(Gx &g) {
    // Whether the texture that's wanted now is another layer of the same stack, so that nothing has to be sent
    Cached *t = findTexture(g, GxFront::texture(g, stackedMap));
    if (!t || !t->stack || t->stack != current.maps[stackedMap].texture) return false;
    layer = t->layer;
    return true;
}

static void sendUniforms(int first, int count, const float (*from)[4]) {
    GX2SetPixelUniformReg(first * 4, count * 4, from[first]);
    memcpy(currentUniforms[first], from[first], count * 16);
}

static void setScissor(const Box &box) {
    // On a layer outwards to whole dots and one more, as smoothing mixes in the dots next to the edge
    const int part = onLayer ? MIST_PART : 1, more = onLayer ? 1 : 0;
    const int x0 = std::max(0, box.x0 * SCALE / part - more), x1 = std::min(W * SCALE / part, (box.x1 * SCALE + part - 1) / part + more);
    const int y0 = std::max(0, box.y0 * SCALE / part - more), y1 = std::min(H * SCALE / part, (box.y1 * SCALE + part - 1) / part + more);
    GX2SetScissor(x0, y0, x1 - x0, y1 - y0);
}

static void useSettings(Gx &g, const Box &scissor, bool carry) {
    // Work out what this draw needs, and if any of it changed, send what was collected and then the changes
    static Settings next;
    alignas(32) static float uniforms[GxShader::UNIFORMS][4];
    const int stages = (g.bp[GEN_MODE] >> 10 & 15) + 1;
    findSettings(g, scissor, stages, carry, next);
    next.soft = carry || wide ? softness(g) : NOT_SOFT; // The others are always small draws whose colors go with them
    const Soft kind = belongsOnLayer(next.soft) ? next.soft : NOT_SOFT;
    if (kind != onLayer) {
        if (onLayer) endLayer();
        if (kind) beginLayer(kind, scissor);
    }
    else if (kind) growLayer(scissor);
    GxShader::uniforms(g, uniforms);
    carrying = carry;
    if (carry) memcpy(uniforms[GxShader::FIRST_CARRIED], currentUniforms[GxShader::FIRST_CARRIED], 2 * sizeof(uniforms[0])); // Not used
    const bool all = !known;
    auto differ = [&](int first, int count) { return all || memcmp(uniforms[first], currentUniforms[first], count * 16); };
    const bool colors = differ(0, 10), scales = differ(GxShader::SCALES, stages);
    const bool moves = GxShader::indirects(g) && differ(GxShader::INDIRECT, stages * 2);
    if (!colors && !scales && !moves && !memcmp(&next, &current, sizeof(current))) return;

    sendBatch();
    if (all || next.cull != current.cull) GX2SetCullOnlyControl(GX2_FRONT_FACE_CCW, next.cull == 1, next.cull == 2);
    if (all || memcmp(&next.scissor, &current.scissor, sizeof(Box))) setScissor(scissor);
    if (all || next.depth != current.depth) {
        const bool test = (next.depth & 1) && !onLayer, write = next.depth >> 4 & 1;
        GX2SetDepthOnlyControl(test, test && write, GX2CompareFunction(next.depth >> 1 & 7));
    }
    if (all || next.blending != current.blending || next.picture != current.picture) onLayer ? setLayerBlending(g) : setBlending(g);
    if (all || memcmp(&next.shader, &current.shader, sizeof(GxShaderKey))) {
        GX2PixelShader *&shader = shaders[next.shader];
        if (!shader) shader = makeShader(GxShader(next.shader));
        GX2SetPixelShader(shader);
    }
    if (colors) sendUniforms(0, 10, uniforms);
    if (scales) sendUniforms(GxShader::SCALES, stages, uniforms);
    if (moves) sendUniforms(GxShader::INDIRECT, stages * 2, uniforms);
    for (int i = 0; i < 8; i++) {
        auto &a = next.maps[i], &b = current.maps[i];
        if (!a.texture) {
            if (!all) a = b;
            continue;
        } // Still set, though unused
        if (all || a.texture != b.texture) GX2SetPixelTexture(&a.texture->texture, i);
        if (all || a.texture != b.texture || a.sampler != b.sampler)
            GX2SetPixelSampler(&samplers[a.sampler >> 4][a.sampler >> 2 & 3][a.sampler & 3], i);
    }
    current = next;
    known = true;
    if (g.bp[FOG] >> 21 & 7) problem("fog", g.bp[FOG]);
    if ((g.bp[DEPTH_TEXTURE] >> 2 & 3) == 1) problem("depth textures added", g.bp[DEPTH_TEXTURE]);
}

// --- Drawing ---

View viewOf(const Gx &g) {
    static View last;
    static uint32_t viewport = ~0u, scissor = ~0u, move = ~0u; // What it was made from
    if (viewport == g.versions.viewport && scissor == g.versions.bp[Gx::STAGES] && move == g.versions.bp[Gx::OFFSET]) return last;
    viewport = g.versions.viewport, scissor = g.versions.bp[Gx::STAGES], move = g.versions.bp[Gx::OFFSET];
    auto real = GxFront::real;
    const uint32_t *port = g.xf + VIEWPORT, offset = g.bp[SCISSOR_OFFSET];
    const int left = (offset & 0x3FF) * 2, top = (offset >> 10 & 0x3FF) * 2; // Of the picture, in the chip's own coordinates
    const uint32_t from = g.bp[SCISSOR_TOP_LEFT], to = g.bp[SCISSOR_BOTTOM_RIGHT];
    View v;
    v.scaleX = real(port[0]) / (W / 2);
    v.scaleY = real(port[1]) / (H / 2);
    v.scaleZ = real(port[2]) / 16777216;
    v.x = (real(port[3]) - left) / (W / 2) - 1;
    v.y = (real(port[4]) - top) / (H / 2) - 1;
    v.z = real(port[5]) / 16777216;
    v.scissor = { std::max(0, int(from >> 12 & 0x7FF) - left), std::max(0, int(from & 0x7FF) - top),
        std::min(W, int(to >> 12 & 0x7FF) - left + 1), std::min(H, int(to & 0x7FF) - top + 1) };
    last = v;
    return v;
}

static void useSettingsIfChanged(Gx &g, const View &view, bool mayCarry, bool small) {
    // Compare first, as it also remembers the registers
    const Change change = changedRegisters(g);
    if (wide != (current.soft == HAZE)) known = false;
    if (known && change == NOTHING && (mayCarry || !carrying)) return;
    if (known && change == CARRIED_COLORS && mayCarry && carrying) return;
    if (known && change == OTHER_LAYER && mayCarry && carrying && changeLayer(g)) return;
    useSettings(g, view.scissor, mayCarry && small && !test.apart && GxShader::canCarry(g));
}

static void drawKept(Gx &g, const View &view, const Kept &k, const GxFront::Reader &reader, int count) {
    useSettingsIfChanged(g, view, false, false);
    sendBatch();
    setMatrix(reader.m);
    matrixSet = true;
    drawTriangles(k.vertices, count * k.stride + 64, k.stride, k.indices, k.count);
    drawStats.kept += count;
}

static void drawLines(Gx &g, const View &view, int primitive, int format, int count, const uint8_t *data) {
    // Lines and points, which become triangles
    static std::vector<GxVertex> corners;
    corners.clear();
    GxFront::triangles(g, primitive, format, count, data, corners);
    if (corners.empty()) return;
    if (corners.size() > VERTICES) {
        problem("too many vertices", corners.size());
        return;
    }
    if (!drawing) prepare();
    useSettingsIfChanged(g, view, false, false);
    uint8_t *to = makeRoom(corners.size(), corners.size(), sizeof(GxVertex));
    uint16_t *indices = indexBuffers[buffer] + usedIndices;
    uint32_t n = 0;
    for (GxVertex &corner : corners) {
        float *p = corner.pos, w = p[3];
        p[0] = p[0] * view.scaleX + w * view.x;
        p[1] = -(p[1] * view.scaleY + w * view.y);
        p[2] = p[2] * view.scaleZ + w * view.z;
        memcpy(to + n * sizeof(corner), &corner, sizeof(corner));
        indices[n] = batch.vertices + n;
        n++;
    }
    drawStats.vertices += n;
    addToBatch(n, n);
}

static void drawFaces(Gx &g, const View &view, GxFront::Reader &reader, int primitive, int count, const uint8_t *data, int size) {
    // Leaves out the quads and triangles that are off the picture, as the game sends whole maps. All of them may be, so
    // settings wait for the first one to keep. Strips and fans are looked at whole
    const int corners = primitive < 2 ? 4 : primitive == 2 ? 3 : count;
    const uint32_t stride = vertexBytes(reader.coords);
    const bool quick = corners <= 4 && reader.quick(), whole = reader.faceable();
    uint8_t *start = nullptr; // Where this draw's vertices go
    float carried[2][4]; // Color registers that go with them
    uint32_t n = 0, indices = 0;
    auto placeFace = [&] {
        if (!start) {
            useSettingsIfChanged(g, view, true, count <= 8); // One or two faces, as mist and flames have
            for (int i = 0; carrying && i < 8; i++) carried[i / 4][i % 4] = g.colors[GxShader::FIRST_CARRIED + i / 4][i % 4] / 255.0f;
            if (carrying && stackedMap >= 0) carried[1][0] = GxShader::withLayer(carried[1][0], layer);
            if (current.soft && corners != 4) // Not measured, so it may be anywhere
                coverLayer();
            start = makeRoom(count, indexCount(primitive, count), stride);
        }
        uint8_t *face = start + n * stride;
        const uint32_t at = face - vertexBuffers[buffer];
        clearLines(at, at + corners * stride);
        return face;
    };
    for (int i = 0; i + corners <= count; i += corners, data += corners * size) {
        if (quick && reader.outside(data, size, corners)) {
            drawStats.culled += corners;
            continue;
        }
        // The positions first, as they tell if it's needed at all
        GxVertex few[4];
        uint8_t *face = (uint8_t *)few;
        uint32_t each = sizeof(GxVertex);
        if (start || corners > 4) face = placeFace(), each = stride;
        int beyond = 15; // Which edges of the picture all corners are beyond, a bit each
        if (whole) beyond = reader.facePositions(data, corners, face, each);
        else
            for (int j = 0; j < corners; j++) beyond &= reader.position(data + j * size, *(GxVertex *)(face + j * each));
        if (beyond && !(reader.general && !reader.pos.mode)) continue;
        if (face == (uint8_t *)few) {
            face = placeFace();
            for (int j = 0; j < corners; j++) memcpy(face + j * stride, few[j].pos, sizeof(few[j].pos));
            if (current.soft && corners == 4) measureSoft(few, current.soft);
        }
        if (whole) reader.faceRest(data, corners, face, stride, carrying ? carried : nullptr);
        for (int j = 0; j < corners && !whole; j++) {
            GxVertex &to = *(GxVertex *)(face + j * stride);
            if (!reader.general) reader.rest(data + j * size, to);
            else {
                GxVertex full = {}; // It fills in everything, also what there's no room for
                reader.rest(data + j * size, full);
                memcpy((void *)&to, &full, stride);
            }
            if (carrying) memcpy(to.color, carried, sizeof(carried));
        }
        uint16_t *to = indexBuffers[buffer] + usedIndices;
        const uint32_t first = batch.vertices + n;
        GxFront::order(primitive, corners, [&](int a, int b, int c) {
            to[indices] = first + a;
            to[indices + 1] = first + b;
            to[indices + 2] = first + c;
            indices += 3;
        });
        n += corners;
    }
    drawStats.vertices += n;
    addToBatch(n, indices);
}

void drawNow(Gx &g, int primitive, int format, int count, const uint8_t *data, int size) {
    const bool lines = primitive >= 5, neitherSide = (g.bp[GEN_MODE] >> 14 & 3) == 3;
    if (neitherSide && !lines) return;
    const View view = viewOf(g);
    if (view.scissor.x1 <= view.scissor.x0 || view.scissor.y1 <= view.scissor.y0 || !count) return;
    if (lines) {
        drawLines(g, view, primitive, format, count, data);
        return;
    }
    if (uint32_t(count) > VERTICES || indexCount(primitive, count) + 16 > INDICES) {
        problem("too many vertices", count);
        return;
    }
    if (!drawing) prepare();
    GxFront::Reader &reader = GxFront::Reader::of(g, format, size, &view.scaleX);
    if (count >= KEEP_FROM && !reader.general && !reader.each && reader.pos.mode) {
        if (Kept *k = findKept(g, reader, primitive, format, count, data, size)) {
            drawKept(g, view, *k, reader, count);
            return;
        }
    }
    drawFaces(g, view, reader, primitive, count, data, size);
}

static void drawLit(Gx &g, const View &view, const Kept &k, GxFront::Reader &reader) {
    const Lit::Corner *corners = (const Lit::Corner *)k.vertices;
    const float (*tex)[3] = (const float (*)[3])(corners + k.all);
    if (Lit::Shader::outside(reader, (const Lit::Box *)(tex + k.all * reader.coords), k.boxCount)) {
        drawStats.culled += k.all;
        return;
    }
    useSettingsIfChanged(g, view, false, false);
    if (current.soft) coverLayer();
    alignas(32) static float constants[Lit::Shader::BEFORE + Lit::Shader::MOST_MATRICES * Lit::Shader::EACH][4];
    if (k.forChip && lightShader && k.all >= 12 && Lit::Shader::forChip(reader, k.matrices, constants)) {
        sendBatch();
        useLightShader(constants, Lit::Shader::BEFORE + k.boxCount * Lit::Shader::EACH);
        drawTriangles((const uint8_t *)k.forChip, k.all * k.stride + 64, k.stride, k.indices, k.count);
        drawStats.kept += k.all;
        return;
    }
    uint8_t *to = makeRoom(k.all, k.count, k.stride);
    clearLines(to - vertexBuffers[buffer], to - vertexBuffers[buffer] + k.all * k.stride);
    Lit::Shader::places(reader, k.matrices, corners, k.all, to, k.stride);
    Lit::Shader::colors(reader, corners, tex, k.all, to, k.stride);
    uint16_t *indices = indexBuffers[buffer] + usedIndices;
    const uint32_t first = batch.vertices;
    for (uint32_t i = 0; i < k.count; i++) indices[i] = first + k.indices[i];
    drawStats.vertices += k.all;
    addToBatch(k.all, k.count);
}

bool drawWhole(Gx &g, const uint8_t *list, uint32_t bytes) {
    static const uint32_t WORTH_IT = 128; // Bytes: also leaves out the many lists that only set a matrix or two
    if (bytes < WORTH_IT || list[0] < 0x80 || list[0] >= 0xA8) return false;
    const int format = list[0] & 7, size = g.vertexSizeOf(format);
    if (drawingOff) return onlyDraws(list, bytes, format, size);
    if ((g.bp[GEN_MODE] >> 14 & 3) == 3) return false;
    const View view = viewOf(g);
    if (view.scissor.x1 <= view.scissor.x0 || view.scissor.y1 <= view.scissor.y0) return false;
    GxFront::Reader &reader = GxFront::Reader::of(g, format, size, &view.scaleX);
    const bool lit = Lit::Shader::can(reader);
    if (!lit && (reader.general || reader.each || !reader.pos.mode)) return false;
    Kept *k = findKeptList(g, reader, format, list, bytes, size);
    if (!k) return false;
    drawHeld();
    if (!drawing) prepare();
    GxFront::Reader &again = GxFront::Reader::of(g, format, size, &view.scaleX); // As what was held had others
    if (lit) drawLit(g, view, *k, again);
    else drawKept(g, view, *k, again, k->all);
    return true;
}

} // namespace Drawing
