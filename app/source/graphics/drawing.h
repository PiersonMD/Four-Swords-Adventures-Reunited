// What the files that draw the game's picture share: draw (each draw and its settings), batches (their vertices), soft-layers,
// two-in-one, copies and draw-start. Nothing else needs this
#pragma once
#include <algorithm>
#include <coreinit/time.h>
#include <gx2/context.h>
#include <gx2/surface.h>
#include <gx2/texture.h>
#include <whb/gfx.h>
#include "draw.h"
#include "gx_front.h"
#include "gx_shader.h"

namespace Drawing {

const int W = PICTURE_WIDTH, H = PICTURE_HEIGHT;
const int MIST_PART = 4; // The mist's layer is this many times narrower and lower than the picture

// --- What's drawn on, and the shaders (draw-start.cpp) ---

extern GX2ColorBuffer pictures[2]; // The second is only for pictures to save
extern GX2Texture pictureTextures[2]; // The same, for copying from them
extern int target; // Which of the pictures
extern GX2DepthBuffer depth;
extern GX2ColorBuffer mist; // A smaller one: see soft-layers.cpp
extern GX2Texture mistTexture;
extern GX2ContextState *context;
extern WHBGfxShaderGroup vertexGroup;
extern GX2PixelShader *plainShader; // Shows a texture as it is
extern GX2Sampler samplers[2][3][3]; // Smooth or not, then how it repeats in each direction
GX2PixelShader *makeShader(const GxShader &s);

// --- Collecting vertices (batches.cpp) ---

const uint32_t VERTICES = 24576, INDICES = VERTICES * 3, BUFFERS = 3; // 3.5 MB each
extern uint8_t *vertexBuffers[BUFFERS]; // A batch's vertices leave out the texture coordinates it has no use for
extern uint16_t *indexBuffers[BUFFERS]; // Which vertices make each triangle, counted from the batch's first
extern int buffer;
extern uint32_t usedBytes, usedIndices, cleanBytes; // Clean: up to where the cache lines were set up
struct Batch {
    uint32_t start, stride, vertices, indices;
};
extern Batch batch; // What isn't sent yet; the start in bytes
extern bool mustWait; // The chip may still be reading this buffer
extern bool drawing; // The chip is set up for the game's picture
extern bool known; // It still has the settings of the last draw
extern bool matrixSet; // It has a matrix that moves the vertices
void setMatrix(const float (*m)[4]);
extern GX2VertexShader *lightShader; // The one that works out light (lit_vertex.vsh), only for Navi Trackers
void useLightShader(const float (*constants)[4], int count); // For the next drawTriangles(). The usual one comes back by itself
void prepare(); // Starts or goes on drawing the game's picture
void endTiming(); // The picture's last command was sent
void drawTriangles(const uint8_t *vertices, uint32_t bytes, uint32_t stride, const uint16_t *indices, uint32_t count);
void sendBatch(); // Draws the vertices collected so far, with the settings they came with
void nextBuffer();
uint8_t *makeRoom(uint32_t vertices, uint32_t indices, uint32_t stride); // Where the next vertices go
inline void addToBatch(uint32_t vertices, uint32_t indices) { // How many it became
    usedBytes += vertices * batch.stride;
    batch.vertices += vertices;
    usedIndices += indices;
    batch.indices += indices;
}
inline void clearLines(uint32_t from, uint32_t to) {
    // Empty cache lines for what's about to be written, or the processor would first read them from memory, which takes longer than the rest
    cleanBytes = std::max(cleanBytes, (from + 31) & ~31);
    for (uint8_t *b = vertexBuffers[buffer]; cleanBytes < to; cleanBytes += 32)
        asm volatile("dcbz 0,%0" : : "r"(b + cleanBytes) : "memory");
}

// --- Each draw (draw.cpp) ---

struct Box {
    int x0, y0, x1, y1;
}; // In dots of the game's picture

// Where the game draws: its viewport, as what to multiply by and add, and the part of the picture it may change
struct View {
    float scaleX, x, scaleY, y, scaleZ, z;
    Box scissor;
}; // The first six in the order that Reader wants
View viewOf(const Gx &g);
extern bool withLight; // This draw also adds its alpha to the picture's: see two-in-one.cpp
void drawNow(Gx &g, int primitive, int format, int count, const uint8_t *data, int size);
bool drawWhole(Gx &g, const uint8_t *list, uint32_t bytes); // Returns if it did, for one with nothing but draws

// --- Soft things on a smaller layer (soft-layers.cpp) ---

enum Soft { NOT_SOFT, MIST, GLOW, HAZE, LIGHT };
extern Soft onLayer; // What's drawn on it now, instead of on the picture
extern bool wide; // This draw is a large quad with a haze texture
Soft softness(const Gx &g);
bool mayBeHaze(const Gx &g);
bool belongsOnLayer(Soft kind); // There's enough of it in the picture
void beginLayer(Soft kind, const Box &scissor);
void growLayer(const Box &scissor); // More of the picture may be covered
void coverLayer(); // All of it, as something of unknown size comes
void endLayer(); // Lays it over the picture
void measureSoft(const GxVertex *four, Soft kind); // Where a quad on it is
void measureLayers(); // Once a picture

// --- Two draws as one (two-in-one.cpp) ---

void onDraw(Gx &g, int primitive, int format, int count, const uint8_t *data, int size); // Each draw comes here first
void drawHeld(); // The one that waited for the next
void forgetHeld();

// --- Copies (copies.cpp) ---

void onCopy(Gx &g);

} // namespace Drawing
