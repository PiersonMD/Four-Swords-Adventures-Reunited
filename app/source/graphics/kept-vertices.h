// The game sends its maps whole for every picture, mostly the same ones, and only their place changes. So what comes again is
// kept as the chip reads it, without its place, which the vertex shader's matrix adds
#pragma once
#include <cstdint>
#include "gx.h"
#include "gx_front.h"

struct Kept {
    uint8_t *vertices; // Null if they aren't kept, or not any more
    uint16_t *indices; // Behind them, in the same piece of memory
    uint32_t bytes, stride, count, all; // Count: of the indices. All: the vertices, for a list
    uint32_t lastUsed, seen, looked, written, changes;
    uint64_t arrays; // A hash of what the indices lead to
    struct {
        const uint8_t *from;
        uint32_t size;
    } ranges[13]; // Where that is
    int rangeCount;
    uint64_t matrices; // For a model with light or moving parts: which ones it uses. Its vertices are Lit::Corner then, with their texture
    uint32_t boxCount; // coordinates and a Lit::Box for each matrix after them
    GxVertex *forChip; // The same for the chip's own shader, or null if it can't do them
};
static const int KEEP_FROM = 48; // Vertices: fewer aren't worth it

// Those of this draw, or null if it should be sent the usual way
Kept *findKept(const Gx &g, GxFront::Reader &r, int primitive, int format, int count, const uint8_t *data, int size);
// The same for a list of commands with nothing but draws, all in one format. Models come as hundreds of strips of a few vertices
Kept *findKeptList(const Gx &g, GxFront::Reader &r, int format, const uint8_t *list, uint32_t bytes, int size);
bool onlyDraws(const uint8_t *list, uint32_t bytes, int format, int size); // So that it can be skipped when nothing is drawn
void freeOldVertices(); // Once a picture
