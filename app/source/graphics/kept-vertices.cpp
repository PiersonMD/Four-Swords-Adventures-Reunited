#include "kept-vertices.h"
#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <coreinit/memdefaultheap.h>
#include <gx2/mem.h>
#include "draw.h"
#include "hash.h"
#include "lit.h"
#include "system.h"

typedef GxFront::Reader Reader;
static std::unordered_map<uint64_t, Kept, Spread> kept; // By everything that makes the vertices what they are, but for their place
static std::vector<std::pair<uint32_t, void *>> leaving; // To free once the chip can't be using them
static uint32_t keptBytes = 0;
static const uint32_t MOST_BYTES = 48 << 20;

static void drop(Kept &k) {
    if (!k.vertices) return;
    leaving.push_back({ drawnFrames, k.vertices });
    k.vertices = nullptr;
    keptBytes -= k.bytes;
}

template <typename Each> static void eachInput(const Reader &r, Each each) { // That comes from one of the game's arrays
    auto look = [&](const Reader::Input &in) {
        if (in.mode > 1) each(in);
    };
    look(r.pos);
    for (auto &c : r.color) look(c);
    for (auto &t : r.tex) look(t);
    if (r.lit) look(r.normal);
}

static uint64_t hashArrays(const Kept &k) {
    uint64_t h = 1;
    for (int i = 0; i < k.rangeCount; i++) {
        h = hashAll(k.ranges[i].from, k.ranges[i].size, h);
        drawStats.keptChecked += k.ranges[i].size;
    }
    return h;
}

struct Part { // One draw
    int primitive, count;
    const uint8_t *data;
};

static void findRanges(Kept &k, const Reader &r, const std::vector<Part> &parts, int size) {
    // Which parts of the game's arrays are used, to know when they change
    k.rangeCount = 0;
    eachInput(r, [&](const Reader::Input &in) {
        uint32_t low = ~0u, high = 0;
        for (const Part &part : parts)
            for (int i = 0; i < part.count; i++) {
                const uint8_t *p = part.data + i * size + in.offset;
                uint32_t n = in.mode == 2 ? p[0] : Gx::get(p, 2);
                low = std::min(low, n);
                high = std::max(high, n);
            }
        k.ranges[k.rangeCount].from = in.array + low * in.stride;
        k.ranges[k.rangeCount++].size = (high - low) * in.stride + in.bytes * in.parts;
    });
}

[[gnu::noinline]] static bool convert(Kept &k, Reader &r, const std::vector<Part> &parts, int size, const uint8_t *list, uint32_t listBytes) {
    uint32_t count = 0, indices = 0;
    for (const Part &part : parts) count += part.count, indices += indexCount(part.primitive, part.count);
    const uint32_t stride = vertexBytes(r.coords), bytes = ((count * stride + 63) & ~63) + 64 + indices * 2;
    if (count > 65535 || keptBytes + bytes > MOST_BYTES) return false;
    uint8_t *to = (uint8_t *)MEMAllocFromDefaultHeapEx(bytes, 64);
    if (!to) return false;
    keptBytes += bytes;
    k.vertices = to;
    k.indices = (uint16_t *)(to + bytes - indices * 2);
    k.bytes = bytes;
    k.stride = stride;
    k.all = count;
    findRanges(k, r, parts, size);
    if (list) k.ranges[k.rangeCount].from = list, k.ranges[k.rangeCount++].size = listBytes;
    k.written = writeCount;
    k.looked = drawnFrames;
    k.arrays = hashArrays(k);
    k.count = 0;
    uint32_t first = 0;
    for (const Part &part : parts) {
        for (int i = 0; i < part.count; i++) {
            GxVertex v; // Only the coordinates in use are copied
            const uint8_t *p = part.data + i * size;
            r.rest(p, v);
            v.pos[2] = 0;
            v.pos[3] = 1;
            r.numbers(r.pos, r.find(r.pos, p), v.pos);
            memcpy(to + (first + i) * stride, &v, stride);
        }
        GxFront::order(part.primitive, part.count, [&](int a, int b, int c) {
            k.indices[k.count++] = first + a;
            k.indices[k.count++] = first + b;
            k.indices[k.count++] = first + c;
        });
        first += part.count;
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, to, bytes);
    drawStats.converted += count;
    return true;
}

[[gnu::noinline]] static bool convertLit(Kept &k, Reader &r, const std::vector<Part> &parts, int size, const uint8_t *list, uint32_t listBytes) {
    // Each different vertex once, as strips next to each other share them
    static std::unordered_map<std::string_view, uint32_t> known;
    static std::vector<const uint8_t *> different;
    static std::vector<uint16_t> indices;
    known.clear(), different.clear(), indices.clear();
    std::vector<uint16_t> numbers;
    for (const Part &part : parts) {
        numbers.clear();
        for (int i = 0; i < part.count; i++) {
            const uint8_t *p = part.data + i * size;
            const auto [at, fresh] = known.try_emplace({ (const char *)p, size_t(size) }, different.size());
            if (fresh) different.push_back(p);
            numbers.push_back(at->second);
        }
        GxFront::order(part.primitive, part.count, [&](int a, int b, int c) {
            const uint16_t x = numbers[a], y = numbers[b], z = numbers[c];
            if (x != y && y != z && z != x) indices.insert(indices.end(), { x, y, z });
        });
    }
    uint64_t matrices = 0;
    for (const uint8_t *p : different) matrices |= uint64_t(1) << (r.each ? p[0] & 63 : r.gx->xf[0x1018] & 63);
    k.matrices = matrices;
    k.boxCount = __builtin_popcountll(matrices);
    const uint32_t count = different.size(), places = count * sizeof(Lit::Corner), coords = count * r.coords * 12;
    const uint32_t stride = vertexBytes(r.coords), before = (places + coords + k.boxCount * sizeof(Lit::Box) + 63) & ~63;
    const bool chip = k.boxCount <= Lit::Shader::MOST_MATRICES && Lit::Shader::chipCanPlace(r);
    const uint32_t bytes = before + (chip ? (count * stride + 64 + 63) & ~63 : 0) + indices.size() * 2;
    if (indices.empty() || count > 24576 || indices.size() + 16 > 24576 * 3 || keptBytes + bytes > MOST_BYTES) return false; // More than fits a batch
    uint8_t *to = (uint8_t *)MEMAllocFromDefaultHeapEx(bytes, 64);
    if (!to) return false;
    keptBytes += bytes;
    k.vertices = to;
    k.bytes = bytes;
    k.stride = stride;
    k.all = count;
    k.count = indices.size();
    k.forChip = chip ? (GxVertex *)(to + before) : nullptr;
    k.indices = (uint16_t *)(to + bytes - k.count * 2);
    memcpy(k.indices, indices.data(), k.count * 2);
    findRanges(k, r, parts, size);
    k.ranges[k.rangeCount].from = list, k.ranges[k.rangeCount++].size = listBytes;
    k.written = writeCount;
    k.looked = drawnFrames;
    k.arrays = hashArrays(k);
    Lit::Corner *corners = (Lit::Corner *)to;
    float (*tex)[3] = (float (*)[3])(to + places);
    Lit::Box *boxes = (Lit::Box *)(to + places + coords);
    for (uint32_t i = 0, m = 0; m < 64; m++)
        if (matrices >> m & 1) boxes[i++] = { m, { 1e30f, 1e30f, 1e30f }, { -1e30f, -1e30f, -1e30f } };
    for (uint32_t i = 0; i < count; i++) {
        Lit::Shader::read(r, different[i], corners[i], tex + i * r.coords);
        const uint64_t before = matrices & ((uint64_t(1) << corners[i].matrix) - 1);
        boxes[__builtin_popcountll(before)].take(corners[i].pos);
        GxVertex full;
        if (!chip) continue;
        Lit::Shader::forChip(r, corners[i], tex + i * r.coords, matrices, full);
        memcpy((uint8_t *)k.forChip + i * stride, &full, stride);
    }
    GX2Invalidate(GX2_INVALIDATE_MODE_CPU_ATTRIBUTE_BUFFER, to, bytes);
    drawStats.converted += count;
    return true;
}

static uint64_t nameOf(const Gx &g, const Reader &r, int primitive, int format, int count, const uint8_t *data, int size, bool byPlace = false) {
    // Everything that makes the vertices what they are, but for the place. A list is known by where it is, and looked at like the arrays
    struct {
        uint32_t layout[20];
        float fixed[2][4];
    } key = {};
    uint32_t *v = key.layout;
    *v++ = primitive | format << 4 | r.coords << 8 | r.channels << 12;
    *v++ = count;
    *v++ = uint32_t(g.vcd >> 32);
    *v++ = uint32_t(g.vcd);
    for (int i = 0; i < 3; i++) *v++ = g.vat[format][i];
    for (int i = 0; i < 2; i++) *v |= (r.vertexColor[i] | r.vertexAlpha[i] << 1) << i * 2;
    const bool lit = byPlace && Lit::Shader::can(r);
    if (!lit) memcpy(key.fixed, r.fixed, sizeof(key.fixed)); // Colors are worked out each time then
    else if (!r.each) *++v = 0x100 | (g.xf[0x1018] & 63); // The matrix
    uint64_t h = hashOf(&key, sizeof(key), 7);
    eachInput(r, [&](const Reader::Input &in) {
        const uint32_t array[2] = { uint32_t(in.array), uint32_t(in.stride) };
        h = hashOf(array, 8, h);
    });
    for (int i = 0; i < r.coords; i++) {
        const auto &c = r.out[i];
        const uint32_t from[2] = { uint32_t(c.input), c.copy || c.input < 0 };
        h = hashOf(from, 8, h);
        if (!from[1]) h = hashOf(c.m, sizeof(c.m), h);
    }
    if (g.stable) { // From commands that are kept themselves (maps.cpp), so there's no need to read them all
        const uint32_t which[2] = { g.stable, uint32_t(data) };
        return hashOf(which, 8, h ^ 0x5AB1E);
    }
    if (byPlace) {
        const uint32_t which[2] = { 0, uint32_t(uintptr_t(data)) }; // Two, as hashOf() leaves out a single one
        return hashOf(which, 8, h ^ 0x11575);
    }
    return hashAll(data, count * size, h);
}

static void checkArrays(Kept &k, uint64_t name) {
    // The game may have changed what the indices lead to
    bool look = drawnFrames - k.looked >= 30;
    for (int i = 0; i < k.rangeCount && !look; i++) look = writtenSince(k.ranges[i].from, k.ranges[i].size, k.written);
    if (!look) {
        k.changes = std::min(k.changes, 8u);
        return;
    }
    const uint32_t written = writeCount;
    if (hashArrays(k) == k.arrays) {
        k.written = written;
        k.looked = drawnFrames - (name & 7); // Not all in the same picture
    }
    else {
        drop(k);
        k.changes++;
    }
}

Kept *findKept(const Gx &g, Reader &r, int primitive, int format, int count, const uint8_t *data, int size) {
    const uint64_t name = nameOf(g, r, primitive, format, count, data, size);
    Kept &k = kept[name];
    const bool before = k.seen && drawnFrames - k.lastUsed < 30;
    if (k.lastUsed != drawnFrames || !k.seen) k.seen++;
    k.lastUsed = drawnFrames;
    if (k.vertices) checkArrays(k, name);
    if (k.vertices) return &k;
    // Worth it only for what comes again, and not for what's different each time
    static std::vector<Part> one(1);
    one[0] = { primitive, count, data };
    if (!before || k.changes > 8 || !convert(k, r, one, size, nullptr, 0)) return nullptr;
    return &k;
}

static bool drawsOf(const uint8_t *list, uint32_t bytes, int format, int size, std::vector<Part> &parts) {
    // Every draw of a list, or false if there's anything else in it
    parts.clear();
    for (const uint8_t *p = list, *end = list + bytes; p < end;) {
        const int op = *p++;
        if (!op) continue;
        if (op < 0x80 || op >= 0xA8 || (op & 7) != format || end - p < 2) return false; // Not lines or points either
        const int count = Gx::get(p, 2);
        p += 2;
        if (end - p < count * size) return false;
        if (count) parts.push_back({ op >> 3 & 7, count, p });
        p += count * size;
    }
    return !parts.empty();
}

bool onlyDraws(const uint8_t *list, uint32_t bytes, int format, int size) {
    struct Looked {
        uint32_t bytes, shape, when;
        bool only;
    };
    static std::unordered_map<const uint8_t *, Looked> lists; // Models come and go, so it starts over now and then
    static std::vector<Part> parts;
    if (lists.size() > 4096) lists.clear();
    Looked &l = lists[list];
    const uint32_t shape = format << 8 | size;
    if (l.bytes != bytes || l.shape != shape || writtenSince(list, bytes, l.when)) l = { bytes, shape, writeCount, drawsOf(list, bytes, format, size, parts) };
    return l.only;
}

Kept *findKeptList(const Gx &g, Reader &r, int format, const uint8_t *list, uint32_t bytes, int size) {
    const uint64_t name = nameOf(g, r, 8, format, bytes, list, size, true);
    Kept &k = kept[name];
    const bool before = k.seen && drawnFrames - k.lastUsed < 30;
    if (k.lastUsed != drawnFrames || !k.seen) k.seen++;
    k.lastUsed = drawnFrames;
    if (k.vertices) checkArrays(k, name);
    if (!k.vertices) {
        static std::vector<Part> parts;
        if (!before || k.changes > 8 || !drawsOf(list, bytes, format, size, parts)) return nullptr;
        if (!(Lit::Shader::can(r) ? convertLit : convert)(k, r, parts, size, list, bytes)) return nullptr;
    }
    return &k;
}

void freeOldVertices() {
    for (size_t i = 0; i < leaving.size();) {
        if (drawnFrames - leaving[i].first < 4) {
            i++;
            continue;
        }
        MEMFreeToDefaultHeap(leaving[i].second);
        leaving[i] = leaving.back();
        leaving.pop_back();
    }
    if (drawnFrames % 32) return;
    for (auto i = kept.begin(); i != kept.end();) {
        if (drawnFrames - i->second.lastUsed <= 120) {
            ++i;
            continue;
        }
        drop(i->second);
        i = kept.erase(i);
    }
}
