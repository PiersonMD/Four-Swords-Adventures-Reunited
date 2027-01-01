#include "textures.h"
#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <coreinit/memdefaultheap.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include "draw.h"
#include "drawn-packer.h"
#include "hash.h"
#include "system.h"

bool makeSurface(GX2Surface &s, int w, int h, GX2SurfaceFormat format, uint32_t use, GX2TileMode tiling, bool allocate) {
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D;
    s.width = w;
    s.height = h;
    s.depth = 1;
    s.mipLevels = 1;
    s.format = format;
    s.aa = GX2_AA_MODE1X;
    s.use = GX2SurfaceUse(use);
    s.tileMode = tiling;
    GX2CalcSurfaceSizeAndAlignment(&s);
    if (allocate) s.image = MEMAllocFromDefaultHeapEx(s.imageSize, s.alignment);
    return !allocate || s.image;
}

void textureOf(GX2Texture &t, const GX2Surface s) { // A copy, as it may be the texture's own surface
    memset(&t, 0, sizeof(t));
    t.surface = s;
    t.surface.use = GX2_SURFACE_USE_TEXTURE;
    t.viewNumSlices = 1;
    t.compMap = 0x00010203; // Red, green, blue, alpha
    GX2InitTextureRegs(&t);
}

static std::unordered_map<uint64_t, Cached *, Spread> textures; // By their contents
static std::vector<std::pair<uint32_t, Cached *>> leaving; // To free once the chip can't be using them

// --- What a texture holds now. Reading a whole one takes long, so that's only done if the game wrote there, and now and then
// in case it did without saying ---

struct Checked {
    uint32_t frame;
    uint64_t hash, dots; // The latter without its colors
    uint32_t count, looked;
};
static std::unordered_map<uint64_t, Checked, Spread> checked; // By place, size and format

static bool hasPalette(const GxFront::Texture &t) { return t.format >= 8 && t.format <= 10; }
static int paletteBytes(const GxFront::Texture &t) { return t.format == 8 ? 32 : t.format == 9 ? 512 : 32768; }

[[gnu::noinline]] static void check(Gx &g, const GxFront::Texture &t, const uint8_t *from, Checked &c) {
    const uint8_t *palette = hasPalette(t) ? g.memory(t.palette) : nullptr;
    const int bytes = GxFront::textureBytes(t.w, t.h, t.format);
    c.frame = drawnFrames;
    bool changed = !c.hash || drawnFrames - c.looked >= 30 || writtenSince(from, bytes, c.count) ||
        (palette && writtenSince(palette, paletteBytes(t), c.count));
    if (!changed) return;
    c.count = writeCount;
    c.looked = drawnFrames - (t.address >> 7 & 7); // Not all in the same frame
    const uint64_t before = c.hash, dots = hashOf(from, bytes, uint64_t(t.w | t.h << 10) << 32 | t.format << 4 | t.paletteFormat);
    c.hash = palette ? hashOf(palette, paletteBytes(t), dots) : dots;
    if (!before || c.dots != dots) textureChanged(from, bytes);
    if (palette && c.hash != before) textureChanged(palette, paletteBytes(t));
    c.dots = dots;
    drawStats.textureBytes += bytes;
}

// --- The game's movies. Each picture is three large textures of one byte per dot that are new every time. Those take turns in
// a few places, as keeping them all for a while like other textures would take hundreds of megabytes ---

struct Movie {
    uint64_t name;
    Cached *image;
};
static std::vector<Movie> movies;

static bool isMovie(const GxFront::Texture &t) { return t.format == 1 && t.w * t.h >= 128 * 96 && !(t.w & 7) && !(t.h & 3); }

static Cached *placeForMovie(const GxFront::Texture &t, uint64_t name) {
    for (Movie &m : movies) {
        const GX2Surface &s = m.image->texture.surface;
        if (s.width != uint32_t(t.w) || s.height != uint32_t(t.h) || drawnFrames - m.image->lastUsed < 4) continue;
        textures.erase(m.name);
        m.name = name;
        return m.image;
    }
    GX2Surface s = {};
    if (!makeSurface(s, t.w, t.h, GX2_SURFACE_FORMAT_UNORM_R8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED)) {
        problem("no memory for a movie", s.imageSize);
        return nullptr;
    }
    Cached *n = (Cached *)calloc(1, sizeof(Cached));
    textureOf(n->texture, s);
    n->texture.compMap = 0; // The byte as red, green, blue and alpha
    GX2InitTextureRegs(&n->texture);
    movies.push_back({ name, n });
    drawStats.textures++;
    return n;
}

static Cached *movieTexture(Gx &g, const GxFront::Texture &t, uint64_t name) {
    Cached *n = placeForMovie(t, name);
    if (!n) return nullptr;
    // From the GameCube's tiles of 8 by 4 to plain rows
    const GX2Surface &s = n->texture.surface;
    const uint32_t *from = (const uint32_t *)g.memory(t.address);
    for (int y = 0; y < t.h; y += 4)
        for (int x = 0; x < t.w; x += 8)
            for (int k = 0; k < 4; k++) {
                uint32_t *to = (uint32_t *)((uint8_t *)s.image + (y + k) * s.pitch + x);
                to[0] = *from++;
                to[1] = *from++;
            }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    drawStats.uploads++;
    return n;
}

// --- Pictures copied to textures, which stay with the chip instead of going to the game's memory ---

struct Copied {
    Cached *image;
    int w, h;
};
static std::unordered_map<uint32_t, Copied, Spread> copies; // By address

Cached *textureForCopy(uint32_t address, int w, int h) {
    Copied &to = copies[address];
    if (to.image && to.w == w && to.h == h) return to.image;
    if (to.image) {
        leaving.push_back({ drawnFrames, to.image });
        drawStats.copies--;
        drawStats.copyBytes -= to.image->texture.surface.imageSize;
    }
    GX2Surface s = {};
    if (!makeSurface(s, w * SCALE, h * SCALE, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8,
            GX2_SURFACE_USE_COLOR_BUFFER | GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_DEFAULT)) {
        problem("no memory for a copied picture", s.imageSize);
        copies.erase(address);
        return nullptr;
    }
    to = { (Cached *)calloc(1, sizeof(Cached)), w, h };
    textureOf(to.image->texture, s);
    drawStats.copies++;
    drawStats.copyBytes += s.imageSize;
    return to.image;
}

// --- Stacks. Flames are hundreds of small draws that take turns between a few small textures. As layers of one texture, those
// don't need separate draws: the vertices say which layer they want ---

static const int LAYERS = 16;
static std::vector<Cached *> stacks;

static Cached *newStack(int w, int h) {
    GX2Surface s = {};
    if (!makeSurface(s, w, h, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED, false))
        return nullptr;
    s.dim = GX2_SURFACE_DIM_TEXTURE_2D_ARRAY;
    s.depth = LAYERS;
    GX2CalcSurfaceSizeAndAlignment(&s);
    s.image = MEMAllocFromDefaultHeapEx(s.imageSize, s.alignment);
    if (!s.image) return nullptr;
    Cached *n = (Cached *)calloc(1, sizeof(Cached));
    textureOf(n->texture, s);
    n->texture.viewNumSlices = LAYERS;
    GX2InitTextureRegs(&n->texture);
    stacks.push_back(n);
    return n;
}

Cached *stackWith(Cached *t) {
    if (t->stack) return t->stack;
    const GX2Surface &from = t->texture.surface;
    Cached *stack = nullptr;
    for (Cached *s : stacks)
        if (s->texture.surface.width == from.width && s->texture.surface.height == from.height && s->taken != (1u << LAYERS) - 1) stack = s;
    if (!stack) stack = newStack(from.width, from.height);
    if (!stack) return nullptr;
    int layer = 0;
    while (stack->taken >> layer & 1) layer++;
    stack->taken |= 1u << layer;
    t->stack = stack;
    t->layer = layer;
    const GX2Surface &to = stack->texture.surface;
    const uint32_t size = to.imageSize / LAYERS;
    uint8_t *image = (uint8_t *)to.image + layer * size;
    for (uint32_t y = 0; y < from.height; y++)
        memcpy(image + y * to.pitch * 4, (const uint8_t *)from.image + y * from.pitch * 4, from.width * 4);
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, image, size);
    return stack;
}

static void leaveStack(Cached *t) {
    // Only once the chip can't be using the texture anymore
    Cached *stack = t->stack;
    if (!stack) return;
    stack->taken &= ~(1u << t->layer);
    if (stack->taken) return;
    stacks.erase(std::find(stacks.begin(), stacks.end(), stack));
    MEMFreeToDefaultHeap(stack->texture.surface.image);
    free(stack);
}

// --- All textures ---

static Cached *decodeTexture(Gx &g, const GxFront::Texture &t) {
    GX2Surface s = {};
    if (!makeSurface(s, t.w, t.h, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED)) {
        problem("no memory for a texture", s.imageSize);
        return nullptr;
    }
    if (!GxFront::decode(g, t, (uint32_t *)s.image, s.pitch)) {
        problem("a texture format", t.format);
        memset(s.image, 0xFF, s.imageSize);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    Cached *n = (Cached *)calloc(1, sizeof(Cached));
    textureOf(n->texture, s);
    drawStats.textures++;
    drawStats.uploads++;
    return n;
}

static uint64_t nameOf(const GxFront::Texture &t) {
    return uint64_t(t.address >> 5) << 40 ^ uint64_t(t.palette) << 24 ^ uint64_t(t.w | t.h << 10) << 4 ^ t.format ^
        uint64_t(t.paletteFormat) << 62;
}

Cached *findTexture(Gx &g, const GxFront::Texture &t) {
    auto copy = copies.find(t.address);
    if (copy != copies.end() && copy->second.w == t.w && copy->second.h == t.h) {
        copy->second.image->lastUsed = drawnFrames;
        return copy->second.image;
    }
    const uint8_t *from = g.memory(t.address);
    if (!from) {
        problem("a texture outside memory", t.address);
        return nullptr;
    }
    Checked &c = checked[nameOf(t)];
    if (c.frame != drawnFrames || !c.hash) check(g, t, from, c);
    auto found = textures.find(c.hash);
    Cached *texture = found == textures.end() ? nullptr : found->second;
    if (!texture) {
        texture = isMovie(t) ? movieTexture(g, t, c.hash) : decodeTexture(g, t);
        if (!texture) return nullptr;
        textures[c.hash] = texture;
    }
    texture->lastUsed = drawnFrames;
    return texture;
}

void freeOldTextures() {
    // Those the game stopped using, a few frames later as the chip may still be reading them
    for (size_t i = 0; i < leaving.size();) {
        if (drawnFrames - leaving[i].first < 4) {
            i++;
            continue;
        }
        leaveStack(leaving[i].second);
        MEMFreeToDefaultHeap(leaving[i].second->texture.surface.image);
        free(leaving[i].second);
        leaving[i] = leaving.back();
        leaving.pop_back();
    }
    if (drawnFrames % 32) return;
    for (auto i = textures.begin(); i != textures.end();) {
        if (drawnFrames - i->second->lastUsed < 300) {
            ++i;
            continue;
        }
        leaving.push_back({ drawnFrames, i->second });
        for (size_t k = 0; k < movies.size(); k++)
            if (movies[k].image == i->second) {
                movies[k] = movies.back();
                movies.pop_back();
                break;
            }
        drawStats.textures--;
        i = textures.erase(i);
    }
    for (auto i = checked.begin(); i != checked.end();) {
        if (drawnFrames - i->second.frame > 300) i = checked.erase(i);
        else ++i;
    }
}
