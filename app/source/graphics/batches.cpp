#include <cstring>
#include <coreinit/cache.h>
#include <gx2/draw.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/shaders.h>
#include <gx2/state.h>
#include "drawing.h"

extern "C" {
void GX2SampleTopGPUCycle(uint64_t *to);
void GX2SampleBottomGPUCycle(uint64_t *to);
OSTime GX2GPUTimeToCPUTime(uint64_t time);
}

namespace Drawing {

GX2VertexShader *lightShader = nullptr;
static bool lightOn = false;
void useLightShader(const float (*constants)[4], int count) {
    if (!lightOn) GX2SetVertexShader(lightShader);
    lightOn = true;
    GX2SetVertexUniformReg(16, count * 4, constants); // After the usual one's
}
static void endLight() {
    if (lightOn) GX2SetVertexShader(vertexGroup.vertexShader);
    lightOn = false;
}

// The vertex shader moves everything by a matrix. Only kept vertices need one that does something
bool matrixSet = true;
void setMatrix(const float (*m)[4]) {
    endLight();
    alignas(32) float u[4][4];
    memcpy(u, m, sizeof(u));
    GX2SetVertexUniformReg(0, 16, u);
}
static void clearMatrix() {
    static const float same[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    endLight();
    if (matrixSet) setMatrix(same);
    matrixSet = false;
}

// --- Collecting vertices. Draws with the same settings are sent to the chip together, as a batch. The memory for them is in
// three buffers that take turns, since the chip still reads one while the next is filled ---

uint8_t *vertexBuffers[BUFFERS];
uint16_t *indexBuffers[BUFFERS];
static OSTime bufferTimes[BUFFERS]; // The chip's time stamps, to know when it's done with them
int buffer = 0;
uint32_t usedBytes = 0, usedIndices = 0, cleanBytes = 0;
Batch batch;
bool mustWait = false;
bool drawing = false;
bool known = false;

static void waitForChip(OSTime stamp) {
    const OSTime from = OSGetTime();
    if (stamp) GX2WaitTimeStamp(stamp);
    drawStats.waitMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
}

// How long the chip takes for a picture, from its first command to its last. It writes both times itself
static const int TIMED = 8; // Pictures. The chip is never this far behind
alignas(64) static uint64_t chipTimes[TIMED][8]; // The first and the last, each picture's in cache lines of its own
static int timed = 0;
static bool timing = false;

static void startTiming() {
    if (timing) return;
    timing = true;
    uint64_t *times = chipTimes[timed];
    // First take the ones from eight pictures ago
    DCInvalidateRange(times, sizeof(chipTimes[0]));
    if (times[0] && times[1] > times[0]) {
        const uint32_t took = OSTicksToMicroseconds(GX2GPUTimeToCPUTime(times[1]) - GX2GPUTimeToCPUTime(times[0]));
        if (took < 1000000) drawStats.chipMicroseconds += took, drawStats.chipPictures++;
    }
    times[0] = times[1] = 0;
    DCFlushRange(times, sizeof(chipTimes[0]));
    GX2SampleTopGPUCycle(&times[0]);
}
void endTiming() {
    if (!timing) return;
    timing = false;
    GX2SampleBottomGPUCycle(&chipTimes[timed][1]);
    timed = (timed + 1) % TIMED;
}

void prepare() {
    // Start or go on drawing the game's picture
    GX2SetContextState(context);
    startTiming();
    const int w = W * SCALE / (onLayer ? MIST_PART : 1), h = H * SCALE / (onLayer ? MIST_PART : 1);
    GX2SetColorBuffer(onLayer ? &mist : &pictures[target], GX2_RENDER_TARGET_0);
    GX2SetDepthBuffer(&depth);
    GX2SetViewport(0, 0, w, h, 0, 1);
    GX2SetScissor(0, 0, w, h);
    GX2SetRasterizerClipControlHalfZ(TRUE, TRUE, TRUE);
    GX2SetFetchShader(&vertexGroup.fetchShader);
    GX2SetVertexShader(vertexGroup.vertexShader);
    GX2SetAlphaTest(FALSE, GX2_COMPARE_FUNC_ALWAYS, 0);
    if (mustWait) waitForChip(bufferTimes[buffer]);
    mustWait = false;
    drawing = true;
    known = lightOn = false;
    matrixSet = true;
}

void drawTriangles(const uint8_t *vertices, uint32_t bytes, uint32_t stride, const uint16_t *indices, uint32_t count) {
    GX2SetAttribBuffer(0, bytes, stride, vertices);
    GX2DrawIndexedEx(GX2_PRIMITIVE_MODE_TRIANGLES, count, GX2_INDEX_TYPE_U16, indices, 0, 1);
    drawStats.draws++;
}

void sendBatch() {
    // Draw the vertices collected so far, with the settings they came with
    if (batch.indices) {
        clearMatrix();
        const uint8_t *vertices = vertexBuffers[buffer] + batch.start;
        uint16_t *indices = indexBuffers[buffer] + usedIndices - batch.indices;
        const uint32_t bytes = batch.vertices * batch.stride;
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, (void *)vertices, bytes);
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, indices, batch.indices * 2);
        drawTriangles(vertices, bytes + sizeof(GxVertex), batch.stride, indices, batch.indices);
        usedIndices = (usedIndices + 15) & ~15; // Each batch in cache lines of its own
    }
    batch.vertices = batch.indices = 0;
}

void nextBuffer() {
    sendBatch();
    GX2Flush();
    bufferTimes[buffer] = GX2GetLastSubmittedTimeStamp();
    buffer = (buffer + 1) % BUFFERS;
    if (drawing) waitForChip(bufferTimes[buffer]);
    else mustWait = true;
    usedBytes = usedIndices = cleanBytes = 0;
}

uint8_t *makeRoom(uint32_t vertices, uint32_t indices, uint32_t stride) {
    // Where the next vertices go. addToBatch says how many it became
    if (batch.vertices && (stride != batch.stride || batch.vertices + vertices > 65535)) sendBatch();
    if (!batch.vertices) usedBytes = (usedBytes + 63) & ~63;
    if (usedBytes + vertices * stride + 64 > VERTICES * sizeof(GxVertex) || usedIndices + indices + 16 > INDICES) nextBuffer();
    if (!batch.vertices) batch.start = usedBytes, batch.stride = stride;
    return vertexBuffers[buffer] + usedBytes;
}

} // namespace Drawing

bool chipBusy() {
    using namespace Drawing;
    return mustWait && bufferTimes[buffer] && GX2GetRetiredTimeStamp() < bufferTimes[buffer];
}
