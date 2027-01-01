// Draws what the game sends with the Wii U's graphics chip. This is what its parts share: textures, kept-vertices and tv
#pragma once
#include <cstdint>
#include <gx2/shaders.h>
#include <gx2/texture.h>
#include "gx.h"

bool startDrawing(Gx &gx); // Once, before the game starts
void stopDrawing(bool closes); // Or the other game comes after it
bool drawsSharp();
void drawSharp(bool on); // Shows pixel art with crisp pixels. Can change at any time
void drawAnew(); // After the screens were away
extern "C" int screenAway(); // For tests, in screen.c: gives the screens back and takes them again, as the HOME menu does

// The game's picture is up to 640 by 528, drawn at a multiple of that
const int PICTURE_WIDTH = 640, PICTURE_HEIGHT = 528, SCALE = 2;
extern uint32_t drawnFrames; // Pictures shown, without those left out

extern bool drawingOff; // Leaves out whatever comes
bool chipBusy(); // It still has pictures to draw, so another would have to wait
extern int fastSurfaces; // How many are in the fast memory, for the reports

// For tests: saves the next picture that's shown. pictureNext has to be set a picture before that
extern bool pictureWanted, pictureNext;
extern int pictureNumber;

struct DrawStats {
    uint32_t mists; // Layers of soft things
    uint32_t shaders, textures, uploads, textureBytes, problems, cpuMicroseconds, waitMicroseconds;
    uint32_t asked, draws, vertices; // What the game wanted, what was sent, and its vertices
    uint32_t culled, kept, converted, keptChecked; // Vertices off the picture, kept from before and newly kept; bytes read for those
    uint32_t chipMicroseconds, chipPictures; // How long the chip took for some of them
    uint32_t roomMicroseconds; // Of the waiting, for the TV to show earlier pictures. The rest is for the chip
    uint32_t copies, copyBytes; // Pictures the game copied to textures, and the memory they take
};
extern DrawStats drawStats;

// --- Between the parts ---
void problem(const char *what, uint32_t detail); // Logs each kind a few times only
enum PartMode { REPLACE, LAY_OVER, ADD_ALPHA };
void drawPart(const GX2Texture *t, float x0, float y0, float x1, float y1, bool smooth, PartMode mode = REPLACE,
    const float *depths = nullptr, const GX2PixelShader *shader = nullptr); // Fills the target with part of a texture, or lays it over what's there. With depths, at its top and
                                    // bottom, only where nothing is in front of it. With a shader, in its own way
bool beginExtraPicture(); // For something to show between the game's pictures. False if the chip has no time for it
void endPicture(); // Goes on with memory the chip has finished with
inline uint32_t vertexBytes(int coords) { return 48 + 12 * coords; } // Position and two colors, then texture coordinates
inline uint32_t indexCount(int primitive, int count) { // Quads, triangles, or strips and fans
    return primitive < 2 ? count / 4 * 6 : primitive == 2 ? count : count * 3;
}
