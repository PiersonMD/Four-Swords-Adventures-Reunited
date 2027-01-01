// The first half of drawing: turns the game's vertices into triangles on the screen, lit and with their texture
// coordinates, and its textures into plain pixels. Used by the Wii U app and by the PC renderer that checks it
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>
#include "gx.h"

// Small whole numbers as floats, since making one takes the processor far longer than looking it up
struct Wholes {
    float plain[256], withSign[256];
    constexpr Wholes() : plain(), withSign() {
        for (int i = 0; i < 256; i++) plain[i] = i, withSign[i] = i < 128 ? i : i - 256;
    }
};
inline constexpr Wholes wholes;

struct GxVertex {
    float pos[4]; // Before the division by the last part
    float color[2][4]; // 0 to 1
    float tex[8][3]; // Before the division by the last part
};

struct GxFront {
    static float real(uint32_t v) {
        float f;
        memcpy(&f, &v, 4);
        return f;
    }
    [[gnu::always_inline]] static float number(const uint8_t *p, int type, int shift) {
        if (type > 3) return real(Gx::get(p, 4));
        float k = real((127 - shift) << 23); // One over 2 to the shift
        switch (type) {
            case 0: return p[0] * k;
            case 1: return int8_t(p[0]) * k;
            case 2: return uint16_t(Gx::get(p, 2)) * k;
        }
        return int16_t(Gx::get(p, 2)) * k;
    }
    static uint32_t color(const uint8_t *p, int type) {
        // To red, green, blue, alpha from the top byte down
        auto wide = [](uint32_t v, int bits) { return bits == 4 ? v * 17 : bits == 5 ? v << 3 | v >> 2 : v << 2 | v >> 4; };
        uint32_t v;
        switch (type) {
            case 0: v = Gx::get(p, 2); return wide(v >> 11, 5) << 24 | wide(v >> 5 & 63, 6) << 16 | wide(v & 31, 5) << 8 | 255;
            case 1:
            case 2: return Gx::get(p, 3) << 8 | 255;
            case 3:
                v = Gx::get(p, 2);
                return wide(v >> 12, 4) << 24 | wide(v >> 8 & 15, 4) << 16 | wide(v >> 4 & 15, 4) << 8 | wide(v & 15, 4);
            case 4:
                v = Gx::get(p, 3);
                return wide(v >> 18, 6) << 24 | wide(v >> 12 & 63, 6) << 16 | wide(v >> 6 & 63, 6) << 8 | wide(v & 63, 6);
        }
        return Gx::get(p, 4);
    }

    static void light(const Gx &g, int control, uint32_t material, uint32_t ambient, uint32_t vertex, const float *at, const float *n,
        int from, int to, float *out) {
        // One channel's color (parts 0 to 3) or alpha (part 3)
        uint32_t c = g.xf[control], m = (c & 1) ? vertex : material, a = (c & 64) ? vertex : ambient;
        float sum[4];
        for (int i = from; i < to; i++) sum[i] = (a >> (24 - i * 8) & 255) / 255.0f;
        if (!(c & 2)) {
            for (int i = from; i < to; i++) out[i] = (m >> (24 - i * 8) & 255) / 255.0f;
            return;
        }
        uint32_t lights = (c >> 2 & 15) | (c >> 11 & 15) << 4;
        for (int l = 0; l < 8; l++) {
            if (!(lights >> l & 1)) continue;
            const uint32_t *x = g.xf + 0x600 + l * 16;
            float to3[3], d2 = 0, attn = 1;
            for (int i = 0; i < 3; i++) to3[i] = real(x[10 + i]) - at[i], d2 += to3[i] * to3[i];
            float d = sqrtf(d2);
            for (int i = 0; i < 3; i++) to3[i] = d ? to3[i] / d : 0;
            float dot = to3[0] * n[0] + to3[1] * n[1] + to3[2] * n[2];
            if (c & 0x200) {
                float cosine;
                if (c & 0x400) { // A spotlight
                    cosine = std::max(0.0f, to3[0] * real(x[13]) + to3[1] * real(x[14]) + to3[2] * real(x[15]));
                    float down = real(x[7]) + real(x[8]) * d + real(x[9]) * d2;
                    float up = real(x[4]) + real(x[5]) * cosine + real(x[6]) * cosine * cosine;
                    attn = down ? std::max(0.0f, up / down) : 0;
                }
                else { // A highlight
                    cosine = dot >= 0 ? std::max(0.0f, n[0] * real(x[13]) + n[1] * real(x[14]) + n[2] * real(x[15])) : 0;
                    float down = real(x[7]) + real(x[8]) * cosine + real(x[9]) * cosine * cosine;
                    float up = real(x[4]) + real(x[5]) * cosine + real(x[6]) * cosine * cosine;
                    attn = down ? std::max(0.0f, up / down) : 0;
                }
            }
            int diffuse = c >> 7 & 3;
            float k = attn * (diffuse == 0 ? 1 : diffuse == 1 ? dot : std::max(0.0f, dot));
            for (int i = from; i < to; i++) sum[i] += k * ((x[3] >> (24 - i * 8) & 255) / 255.0f);
        }
        for (int i = from; i < to; i++) out[i] = (m >> (24 - i * 8) & 255) / 255.0f * std::min(1.0f, std::max(0.0f, sum[i]));
    }

    static void vertex(const Gx &g, int f, const uint8_t *&p, GxVertex &o) {
        static const uint8_t types[8] = { 1, 1, 2, 2, 4, 4, 4, 4 }, colorSizes[8] = { 2, 3, 4, 2, 3, 4, 4, 4 };
        uint32_t lo = uint32_t(g.vcd & 0x1FFFF), hi = uint32_t(g.vcd >> 17), a = g.vat[f][0], b = g.vat[f][1], c = g.vat[f][2];
        uint32_t m0 = g.xf[0x1018], m1 = g.xf[0x1019];
        int matrix = m0 & 63,
            texMatrix[8] = { int(m0 >> 6 & 63), int(m0 >> 12 & 63), int(m0 >> 18 & 63), int(m0 >> 24 & 63), int(m1 & 63), int(m1 >> 6 & 63),
                int(m1 >> 12 & 63), int(m1 >> 18 & 63) };
        if (lo & 1) matrix = *p++ & 63;
        for (int i = 0; i < 8; i++)
            if (lo >> (i + 1) & 1) texMatrix[i] = *p++ & 63;
        static const uint8_t zero[64] = {};
        auto find = [&](int mode, int array, int size) -> const uint8_t * {
            // An attribute's data, in place or through an index
            const uint8_t *at = p;
            if (mode == 1) {
                p += size;
                return at;
            }
            uint32_t index = mode == 2 ? p[0] : p[0] << 8 | p[1];
            p += mode - 1;
            at = g.memory(g.base[array] + index * g.stride[array]);
            return at ? at : zero;
        };
        float pos[3] = {}, normal[3][3] = {}, tex[8][2] = {};
        uint32_t color2[2] = { 0xFFFFFFFF, 0xFFFFFFFF };
        bool dequant = a >> 30 & 1;
        auto shiftOf = [&](int type, int shift) { return type >= 2 || dequant ? shift : 0; };
        if (int mode = lo >> 9 & 3) {
            int n = (a & 1) + 2, t = a >> 1 & 7, s = shiftOf(t, a >> 4 & 31);
            const uint8_t *d = find(mode, 0, n * types[t]);
            for (int i = 0; i < n; i++) pos[i] = number(d + i * types[t], t, s);
        }
        if (int mode = lo >> 11 & 3) {
            int n = (a >> 9 & 1) ? 3 : 1, t = a >> 10 & 7, s = t == 1 ? 6 : t == 3 ? 14 : 0;
            bool three = n == 3 && a >> 31 && mode > 1;
            const uint8_t *d = nullptr;
            for (int k = 0; k < n; k++) {
                if (!k || three) d = find(mode, 1, n * 3 * types[t]);
                for (int i = 0; i < 3; i++) normal[k][i] = number(d + (k * 3 + i) * types[t], t, s);
            }
        }
        for (int i = 0; i < 2; i++)
            if (int mode = lo >> (13 + i * 2) & 3) {
                int t = a >> (14 + i * 4) & 7;
                // The format alone decides whether there's transparency; the setting for the number of parts does nothing
                color2[i] = color(find(mode, 2 + i, colorSizes[t]), t);
            }
        const uint32_t formats[8] = { a >> 21 & 0x1FF, b & 0x1FF, b >> 9 & 0x1FF, b >> 18 & 0x1FF, (b >> 27 & 15) | (c & 31) << 4,
            c >> 5 & 0x1FF, c >> 14 & 0x1FF, c >> 23 & 0x1FF };
        for (int i = 0; i < 8; i++)
            if (int mode = hi >> (i * 2) & 3) {
                int n = (formats[i] & 1) + 1, t = formats[i] >> 1 & 7, s = shiftOf(t, formats[i] >> 4 & 31);
                const uint8_t *d = find(mode, 4 + i, n * types[t]);
                for (int k = 0; k < n; k++) tex[i][k] = number(d + k * types[t], t, s);
            }

        // Into the camera's space, and onto the screen
        float eye[3], n[3];
        for (int i = 0; i < 3; i++) {
            const uint32_t *m = g.xf + matrix * 4 + i * 4;
            eye[i] = real(m[0]) * pos[0] + real(m[1]) * pos[1] + real(m[2]) * pos[2] + real(m[3]);
            const uint32_t *k = g.xf + 0x400 + (matrix & 31) * 3 + i * 3;
            n[i] = real(k[0]) * normal[0][0] + real(k[1]) * normal[0][1] + real(k[2]) * normal[0][2];
        }
        float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length)
            for (float &x : n) x /= length;
        const uint32_t *q = g.xf + 0x1020;
        if (!(q[6] & 1)) {
            o.pos[0] = real(q[0]) * eye[0] + real(q[1]) * eye[2];
            o.pos[1] = real(q[2]) * eye[1] + real(q[3]) * eye[2];
            o.pos[2] = real(q[4]) * eye[2] + real(q[5]);
            o.pos[3] = -eye[2];
        }
        else {
            o.pos[0] = real(q[0]) * eye[0] + real(q[1]);
            o.pos[1] = real(q[2]) * eye[1] + real(q[3]);
            o.pos[2] = real(q[4]) * eye[2] + real(q[5]);
            o.pos[3] = 1;
        }
        int channels = g.xf[0x1009] & 3;
        for (int i = 0; i < 2; i++) {
            if (i >= channels) {
                for (float &x : o.color[i]) x = i ? o.color[0][&x - o.color[i]] : 1;
                if (!i)
                    for (int k = 0; k < 4; k++) o.color[0][k] = (color2[0] >> (24 - k * 8) & 255) / 255.0f;
                continue;
            }
            light(g, 0x100E + i, g.xf[0x100C + i], g.xf[0x100A + i], color2[i], eye, n, 0, 3, o.color[i]);
            light(g, 0x1010 + i, g.xf[0x100C + i], g.xf[0x100A + i], color2[i], eye, n, 3, 4, o.color[i]);
        }
        int count = g.xf[0x103F] & 15;
        for (int i = 0; i < 8; i++) {
            float *t = o.tex[i];
            t[0] = t[1] = 0;
            t[2] = 1;
            if (i >= count) continue;
            uint32_t k = g.xf[0x1040 + i];
            int type = k >> 4 & 7, row = k >> 7 & 31;
            if (type >= 2) {
                t[0] = o.color[type - 2][0];
                t[1] = o.color[type - 2][1];
                continue;
            }
            float in[4] = { 0, 0, 1, 1 };
            if (row == 0) memcpy(in, pos, 12);
            else if (row == 1) memcpy(in, normal[0], 12);
            else if (row == 3 || row == 4) memcpy(in, normal[row - 2], 12);
            else if (row >= 5 && row < 13) in[0] = tex[row - 5][0], in[1] = tex[row - 5][1];
            if (!(k & 4)) in[2] = 1; // Two parts go in
            float w[3] = { 0, 0, 1 };
            for (int r = 0; r < ((k & 2) ? 3 : 2); r++) {
                const uint32_t *m = g.xf + texMatrix[i] * 4 + r * 4;
                w[r] = real(m[0]) * in[0] + real(m[1]) * in[1] + real(m[2]) * in[2] + real(m[3]) * in[3];
            }
            if (g.xf[0x1012] & 1) {
                uint32_t post = g.xf[0x1050 + i];
                if (post & 0x100) {
                    float l = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
                    if (l)
                        for (float &x : w) x /= l;
                }
                float v[3];
                for (int r = 0; r < 3; r++) {
                    const uint32_t *m = g.xf + 0x500 + ((post & 63) + r) % 64 * 4;
                    v[r] = real(m[0]) * w[0] + real(m[1]) * w[1] + real(m[2]) * w[2] + real(m[3]);
                }
                memcpy(w, v, 12);
            }
            memcpy(t, w, 12);
        }
    }

    // The same as vertex(), but with the layout and the matrices worked out once for a whole draw. Positions come out moved
    // and scaled to the picture, and texture coordinates that nothing makes are left alone. Anything the two do differently is a mistake
    struct Reader {
        struct Input {
            const uint8_t *array;
            int offset, mode, type, stride, bytes, parts;
            float scale;
        };
        struct Coord {
            int input;
            float m[3][4];
            bool copy, flat; // Flat: the third part is always 1
        }; // From a position (0), a texture coordinate (1 up) or a color (-1, -2)
        const Gx *gx;
        const float *view; // Scale and offset for x, y and z
        int format, size, coords, channels, last = -1;
        bool general = false, each, lit = false, fromColors = false; // General: only vertex() does it. The last: texture coordinates made of colors
        bool odd = false; // General not only because of its light (see lit.h)
        Input pos, normal, color[2], tex[8];
        Coord out[8];
        float m[4][4], fixed[2][4];
        bool vertexColor[2], vertexAlpha[2];

        // The next draw mostly has the same layout, so there's one reader for each format that's only set up again when something
        // changed. It's good until the next one of that format is asked for
        static Reader &of(const Gx &g, int format, int size, const float *view, Reader *own = nullptr) { // Another thread needs eight of its own
            static Reader readers[8];
            Reader &r = (own ? own : readers)[format];
            r.gx = &g;
            r.view = view;
            r.size = size;
            if (!r.lasting || r.layoutVersion != g.versions.layout || r.coordsVersion != g.versions.coords) r.setUp(format);
            else if (r.arraysVersion != g.versions.arrays && !r.moveArrays()) r.setUp(format);
            r.last = -1;
            if (!r.each) r.use(g.xf[0x1018] & 63);
            return r;
        }

    private:
        uint32_t layoutVersion = 0, arraysVersion = 0, coordsVersion = 0;
        bool lasting = false; // It depends on nothing else

        bool moveArrays() { // When they're all that changed. False if it takes more than that
            if (odd) return false;
            bool all = true;
            auto move = [&](Input &i, int array) {
                if (i.mode < 2) return;
                i.array = gx->memory(gx->base[array]), i.stride = gx->stride[array];
                all = all && i.array;
            };
            move(pos, 0);
            move(normal, 1);
            for (int i = 0; i < 2; i++) move(color[i], 2 + i);
            for (int i = 0; i < 8; i++) move(tex[i], 4 + i);
            arraysVersion = gx->versions.arrays;
            return all;
        }

        [[gnu::noinline]] void setUp(int f) {
            const Gx &g = *gx;
            format = f;
            layoutVersion = g.versions.layout, arraysVersion = g.versions.arrays, coordsVersion = g.versions.coords;
            lasting = true;
            lit = fromColors = false;
            static const uint8_t types[8] = { 1, 1, 2, 2, 4, 4, 4, 4 }, colorSizes[8] = { 2, 3, 4, 2, 3, 4, 4, 4 };
            uint32_t lo = uint32_t(g.vcd & 0x1FFFF), hi = uint32_t(g.vcd >> 17), a = g.vat[f][0], b = g.vat[f][1], c = g.vat[f][2];
            int at = __builtin_popcount(lo & 0x1FF);
            each = lo & 1;
            odd = lo & 0x1FE;
            auto input = [&](int mode, int array, int type, int bytes, int parts, int shift) {
                Input i = { nullptr, at, mode, type, mode > 1 ? int(g.stride[array]) : 0, bytes, parts, real((127 - shift) << 23) };
                if (mode > 1) {
                    i.array = g.memory(g.base[array]);
                    if (!i.array) odd = true;
                }
                at += mode == 1 ? bytes * parts : mode ? mode - 1 : 0;
                return i;
            };
            bool dequant = a >> 30 & 1;
            auto shiftOf = [&](int type, int shift) { return type >= 2 || dequant ? shift : 0; };
            int t = a >> 1 & 7;
            pos = input(lo >> 9 & 3, 0, t, types[t], (a & 1) + 2, shiftOf(t, a >> 4 & 31));
            if (!pos.mode) odd = true;
            t = a >> 10 & 7;
            normal = { (lo >> 11 & 3) > 1 ? g.memory(g.base[1]) : nullptr, at, int(lo >> 11 & 3), t, int(g.stride[1]), types[t], 3,
                real((127 - (t == 1 ? 6 : t == 3 ? 14 : 0)) << 23) };
            if (int mode = lo >> 11 & 3)
                at += mode == 1 ? ((a >> 9 & 1) ? 9 : 3) * types[a >> 10 & 7] : (mode - 1) * ((a >> 9 & 1) && (a >> 31) ? 3 : 1);
            for (int i = 0; i < 2; i++) {
                t = a >> (14 + i * 4) & 7;
                color[i] = input(lo >> (13 + i * 2) & 3, 2 + i, t, colorSizes[t], 1, 0);
            }
            const uint32_t formats[8] = { a >> 21 & 0x1FF, b & 0x1FF, b >> 9 & 0x1FF, b >> 18 & 0x1FF, (b >> 27 & 15) | (c & 31) << 4,
                c >> 5 & 0x1FF, c >> 14 & 0x1FF, c >> 23 & 0x1FF };
            for (int i = 0; i < 8; i++) {
                t = formats[i] >> 1 & 7;
                tex[i] = input(hi >> (i * 2) & 3, 4 + i, t, types[t], (formats[i] & 1) + 1, shiftOf(t, formats[i] >> 4 & 31));
            }

            channels = g.xf[0x1009] & 3;
            for (int i = 0; i < 2; i++) {
                uint32_t rgb = g.xf[0x100E + i], alpha = g.xf[0x1010 + i], material = g.xf[0x100C + i];
                if (i < channels && ((rgb | alpha) & 2)) lit = true;
                vertexColor[i] = i >= channels || (rgb & 1);
                vertexAlpha[i] = i >= channels || (alpha & 1);
                for (int k = 0; k < 4; k++) fixed[i][k] = (material >> (24 - k * 8) & 255) / 255.0f;
            }
            if (lit && normal.mode > 1 && !normal.array) odd = true;
            coords = std::min(8, int(g.xf[0x103F] & 15));
            uint32_t m0 = g.xf[0x1018], m1 = g.xf[0x1019];
            const int matrices[8] = { int(m0 >> 6 & 63), int(m0 >> 12 & 63), int(m0 >> 18 & 63), int(m0 >> 24 & 63), int(m1 & 63),
                int(m1 >> 6 & 63), int(m1 >> 12 & 63), int(m1 >> 18 & 63) };
            for (int i = 0; i < coords && !odd; i++) {
                uint32_t k = g.xf[0x1040 + i], post = g.xf[0x1050 + i];
                int type = k >> 4 & 7, row = k >> 7 & 31;
                Coord &o = out[i];
                o.copy = false;
                if (matrices[i] * 4 < int(Gx::PLACES)) lasting = false;
                if (type >= 2) {
                    o.input = type == 2 ? -1 : -2;
                    fromColors = true;
                    if (type > 3) odd = true;
                    continue;
                }
                if (row && (row < 5 || row > 12)) {
                    odd = true;
                    break;
                }
                o.input = row ? row - 4 : 0;
                float w[3][4] = { {}, {}, { 0, 0, 0, 1 } };
                for (int r = 0; r < ((k & 2) ? 3 : 2); r++) {
                    const uint32_t *x = g.xf + matrices[i] * 4 + r * 4;
                    // The third part that goes in is 1, but for a position with three
                    bool three = !row && (k & 4);
                    w[r][0] = real(x[0]);
                    w[r][1] = real(x[1]);
                    w[r][2] = three ? real(x[2]) : 0;
                    w[r][3] = three ? real(x[3]) : real(x[2]) + real(x[3]);
                }
                if (g.xf[0x1012] & 1) {
                    if (post & 0x100) {
                        odd = true;
                        break;
                    }
                    for (int r = 0; r < 3; r++) {
                        const uint32_t *x = g.xf + 0x500 + ((post & 63) + r) % 64 * 4;
                        for (int j = 0; j < 4; j++)
                            o.m[r][j] = real(x[0]) * w[0][j] + real(x[1]) * w[1][j] + real(x[2]) * w[2][j] + (j == 3 ? real(x[3]) : 0);
                    }
                }
                else memcpy(o.m, w, sizeof(w));
                static const float same[3][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 0, 1 } };
                o.copy = !memcmp(o.m, same, sizeof(same));
                o.flat = !memcmp(o.m[2], same[2], sizeof(same[2]));
            }
            general = odd || lit;
        }

    public:
        void use(int matrix) {
            // From the vertex to the picture
            if (matrix == last) return;
            last = matrix;
            const uint32_t *q = gx->xf + 0x1020, *k = gx->xf + matrix * 4;
            bool flat = q[6] & 1;
            for (int i = 0; i < 4; i++) {
                float x = real(k[i]), y = real(k[4 + i]), z = real(k[8 + i]), one = i == 3 ? 1 : 0, by = flat ? one : z,
                      w = flat ? one : -z;
                m[0][i] = (real(q[0]) * x + real(q[1]) * by) * view[0] + w * view[1];
                m[1][i] = -((real(q[2]) * y + real(q[3]) * by) * view[2] + w * view[3]);
                m[2][i] = (real(q[4]) * z + real(q[5]) * one) * view[4] + w * view[5];
                m[3][i] = w;
            }
        }
        [[gnu::always_inline]] static const uint8_t *find(const Input &i, const uint8_t *p) {
            p += i.offset;
            return i.mode < 2 ? p : i.array + (i.mode == 2 ? p[0] : Gx::get(p, 2)) * i.stride;
        }
        [[gnu::always_inline]] static void numbers(const Input &i, const uint8_t *d, float *v) {
            int n = i.parts;
            switch (i.type) {
                case 0:
                    for (int k = 0; k < n; k++) v[k] = d[k] * i.scale;
                    break;
                case 1:
                    for (int k = 0; k < n; k++) v[k] = int8_t(d[k]) * i.scale;
                    break;
                case 2:
                    for (int k = 0; k < n; k++) v[k] = uint16_t(Gx::get(d + k * 2, 2)) * i.scale;
                    break;
                case 3:
                    for (int k = 0; k < n; k++) v[k] = int16_t(Gx::get(d + k * 2, 2)) * i.scale;
                    break;
                default:
                    for (int k = 0; k < n; k++) v[k] = real(Gx::get(d + k * 4, 4));
            }
        }
        // The numbers of a face's corners one after another, with their format looked at only once
        template <typename Each> [[gnu::always_inline]] static void ofCorners(const Input &i, const uint8_t *p, int size, int corners, Each each) {
            const int parts = i.parts;
            const float scale = i.scale;
            auto all = [&](int bytes, auto number) __attribute__((always_inline)) {
                for (int j = 0; j < corners; j++, p += size) {
                    const uint8_t *d = find(i, p);
                    each(j, number(d), parts > 1 ? number(d + bytes) : 0, parts > 2 ? number(d + bytes * 2) : 0);
                }
            };
            switch (i.type) {
                case 0: all(1, [&](const uint8_t *d) { return wholes.plain[*d] * scale; }); break;
                case 1: all(1, [&](const uint8_t *d) { return wholes.withSign[*d] * scale; }); break;
                case 2: all(2, [&](const uint8_t *d) { return uint16_t(Gx::get(d, 2)) * scale; }); break;
                case 3: all(2, [&](const uint8_t *d) { return int16_t(Gx::get(d, 2)) * scale; }); break;
                default: all(4, [&](const uint8_t *d) { return real(Gx::get(d, 4)); });
            }
        }
        // position() and rest() for all corners of a face. Only for draws with one matrix that aren't general
        bool faceable() const { return !general && !each && pos.mode && !(pos.mode > 1 && !pos.array); }
        int facePositions(const uint8_t *p, int corners, uint8_t *to, int stride) {
            int beyond = 15;
            const bool level = !m[3][0] && !m[3][1] && !m[3][2] && m[3][3] == 1;
            ofCorners(pos, p, size, corners, [&](int j, float a, float b, float c) __attribute__((always_inline)) {
                float *o = ((GxVertex *)(to + j * stride))->pos;
                const float x = m[0][0] * a + m[0][1] * b + m[0][2] * c + m[0][3], y = m[1][0] * a + m[1][1] * b + m[1][2] * c + m[1][3];
                const float w = level ? 1 : m[3][0] * a + m[3][1] * b + m[3][2] * c + m[3][3];
                o[0] = x;
                o[1] = y;
                o[2] = m[2][0] * a + m[2][1] * b + m[2][2] * c + m[2][3];
                o[3] = w;
                beyond &= (x < -w) | (x > w) << 1 | (y < -w) << 2 | (y > w) << 3;
            });
            return beyond;
        }
        [[gnu::always_inline]] void colorOf(const uint8_t *p, int i, float *c) const {
            const float k = 1 / 255.0f;
            uint32_t v = 0xFFFFFFFF;
            if (color[i].mode && (vertexColor[i] || vertexAlpha[i])) v = GxFront::color(find(color[i], p), color[i].type);
            if (vertexColor[i]) c[0] = (v >> 24) * k, c[1] = (v >> 16 & 255) * k, c[2] = (v >> 8 & 255) * k;
            else c[0] = fixed[i][0], c[1] = fixed[i][1], c[2] = fixed[i][2];
            c[3] = vertexAlpha[i] ? (v & 255) * k : fixed[i][3];
        }
        void faceRest(const uint8_t *p, int corners, uint8_t *to, int stride, const float (*instead)[4]) {
            // With other colors instead, if there are any
            auto corner = [&](int j) -> GxVertex & { return *(GxVertex *)(to + j * stride); };
            if (!instead || fromColors) {
                for (int i = 0; i < 2; i++) {
                    const bool same = i && channels < 2, varies = color[i].mode && (vertexColor[i] || vertexAlpha[i]);
                    for (int j = 0; j < corners; j++) {
                        float *c = corner(j).color[i];
                        const float *from = same ? corner(j).color[0] : j && !varies ? corner(0).color[i] : nullptr;
                        if (!from) colorOf(p + j * size, i, c);
                        else
                            for (int k = 0; k < 4; k++) c[k] = from[k];
                    }
                }
            }
            for (int i = 0; i < coords; i++) {
                const Coord &c = out[i];
                if (c.input < 0) {
                    for (int j = 0; j < corners; j++) {
                        GxVertex &o = corner(j);
                        o.tex[i][0] = o.color[-1 - c.input][0];
                        o.tex[i][1] = o.color[-1 - c.input][1];
                        o.tex[i][2] = 1;
                    }
                    continue;
                }
                auto put = [&](int j, float a, float b, float d) __attribute__((always_inline)) {
                    float *t = corner(j).tex[i];
                    if (c.copy) {
                        t[0] = a;
                        t[1] = b;
                        t[2] = 1;
                        return;
                    }
                    t[0] = c.m[0][0] * a + c.m[0][1] * b + c.m[0][2] * d + c.m[0][3];
                    t[1] = c.m[1][0] * a + c.m[1][1] * b + c.m[1][2] * d + c.m[1][3];
                    t[2] = c.flat ? 1 : c.m[2][0] * a + c.m[2][1] * b + c.m[2][2] * d + c.m[2][3];
                };
                const Input &in = c.input ? tex[c.input - 1] : pos;
                if (in.mode) ofCorners(in, p, size, corners, put);
                else
                    for (int j = 0; j < corners; j++) put(j, 0, 0, 0);
            }
            if (!instead) return;
            for (int j = 0; j < corners; j++)
                for (int k = 0; k < 8; k++) corner(j).color[k / 4][k % 4] = instead[k / 4][k % 4];
        }
        int position(const uint8_t *p, GxVertex &o) {
            // And which edges of the picture it's beyond
            if (general && !pos.mode) return 0;
            if (each) use(p[0] & 63);
            float v[3] = {};
            if (pos.mode > 1 && !pos.array) return 0;
            numbers(pos, find(pos, p), v);
            for (int r = 0; r < 4; r++) o.pos[r] = m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2] + m[r][3];
            float x = o.pos[0], y = o.pos[1], w = o.pos[3];
            return (x < -w) | (x > w) << 1 | (y < -w) << 2 | (y > w) << 3;
        }
        // Most of what the game sends is beyond the picture's edges, so for flat scenes there's a quick check without the rest
        bool quick() {
            if (!each) use(gx->xf[0x1018] & 63);
            return !each && !general && pos.mode && (pos.type == 3 || pos.type > 3) && !(pos.mode > 1 && !pos.array) && !m[3][0] &&
                !m[3][1] && !m[3][2] && m[3][3] == 1;
        }
        [[gnu::always_inline]] bool outside(const uint8_t *p, int size, int corners) {
            float left = 1e30f, right = -1e30f, top = 1e30f, bottom = -1e30f;
            const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[0][3], e = m[1][0], f = m[1][1], h = m[1][2], i = m[1][3],
                        k = pos.scale;
            bool three = pos.parts > 2, whole = pos.type == 3;
            for (int j = 0; j < corners; j++, p += size) {
                const uint8_t *q = find(pos, p);
                float x, y, z = 0;
                if (whole) {
                    x = int16_t(Gx::get(q, 2)) * k;
                    y = int16_t(Gx::get(q + 2, 2)) * k;
                    if (three) z = int16_t(Gx::get(q + 4, 2)) * k;
                }
                else {
                    x = real(Gx::get(q, 4));
                    y = real(Gx::get(q + 4, 4));
                    if (three) z = real(Gx::get(q + 8, 4));
                }
                float u = a * x + b * y + c * z + d, v = e * x + f * y + h * z + i;
                left = u < left ? u : left;
                right = u > right ? u : right;
                top = v < top ? v : top;
                bottom = v > bottom ? v : bottom;
            }
            return right < -1 || left > 1 || bottom < -1 || top > 1;
        }
        [[gnu::always_inline]] void place(int coord, const uint8_t *p, float *t) const {
            // A texture coordinate that isn't made of a color
            const Coord &c = out[coord];
            const Input &in = c.input ? tex[c.input - 1] : pos;
            float v[3] = {};
            if (in.mode) numbers(in, find(in, p), v);
            if (c.copy) {
                t[0] = v[0];
                t[1] = v[1];
                t[2] = 1;
                return;
            }
            for (int r = 0; r < 3; r++) t[r] = c.m[r][0] * v[0] + c.m[r][1] * v[1] + c.m[r][2] * v[2] + c.m[r][3];
        }
        void rest(const uint8_t *p, GxVertex &o) {
            if (general) {
                vertex(*gx, format, p, o);
                float w = o.pos[3];
                o.pos[0] = o.pos[0] * view[0] + w * view[1];
                o.pos[1] = -(o.pos[1] * view[2] + w * view[3]);
                o.pos[2] = o.pos[2] * view[4] + w * view[5];
                return;
            }
            const float k = 1 / 255.0f;
            for (int i = 0; i < 2; i++) {
                if (i && channels < 2) {
                    for (int j = 0; j < 4; j++) o.color[1][j] = o.color[0][j];
                    break;
                }
                float *c = o.color[i];
                if (!vertexColor[i] && !vertexAlpha[i]) {
                    for (int j = 0; j < 4; j++) c[j] = fixed[i][j];
                    continue;
                }
                uint32_t v = 0xFFFFFFFF;
                if (color[i].mode) v = GxFront::color(find(color[i], p), color[i].type);
                if (vertexColor[i]) c[0] = (v >> 24) * k, c[1] = (v >> 16 & 255) * k, c[2] = (v >> 8 & 255) * k;
                else c[0] = fixed[i][0], c[1] = fixed[i][1], c[2] = fixed[i][2];
                c[3] = vertexAlpha[i] ? (v & 255) * k : fixed[i][3];
            }
            for (int i = 0; i < coords; i++) {
                const Coord &c = out[i];
                float *t = o.tex[i];
                if (c.input < 0) {
                    t[0] = o.color[-1 - c.input][0];
                    t[1] = o.color[-1 - c.input][1];
                    t[2] = 1;
                    continue;
                }
                place(i, p, t);
            }
        }
    };

    // A draw as triangles, each three vertices in a row, or lines and points as thin ones
    // The vertices alone, and for primitives made of triangles, the order they go in
    static void vertices(const Gx &g, int f, int count, const uint8_t *data, std::vector<GxVertex> &v) {
        if (int(v.size()) < count) v.resize(count);
        for (int i = 0; i < count; i++) vertex(g, f, data, v[i]);
    }
    template <typename T> static bool order(int primitive, int count, T add) {
        switch (primitive) {
            case 0:
            case 1:
                for (int i = 0; i + 3 < count; i += 4) add(i, i + 1, i + 2), add(i, i + 2, i + 3);
                return true;
            case 2:
                for (int i = 0; i + 2 < count; i += 3) add(i, i + 1, i + 2);
                return true;
            case 3:
                for (int i = 0; i + 2 < count; i++) (i & 1) ? add(i + 1, i, i + 2) : add(i, i + 1, i + 2);
                return true;
            case 4:
                for (int i = 1; i + 1 < count; i++) add(0, i, i + 1);
                return true;
        }
        return false;
    }
    static void triangles(const Gx &g, int primitive, int f, int count, const uint8_t *data, std::vector<GxVertex> &out) {
        static std::vector<GxVertex> v;
        vertices(g, f, count, data, v);
        if (order(primitive, count, [&](int a, int b, int c) {
                out.push_back(v[a]);
                out.push_back(v[b]);
                out.push_back(v[c]);
            }))
            return;
        {
            {
                // Widths are in sixths of a pixel, and the picture is 640 by 528 at most
                float wide = primitive == 7 ? (g.bp[0x22] >> 8 & 255) / 6.0f : (g.bp[0x22] & 255) / 6.0f;
                float sx = fabsf(real(g.xf[0x101A])), sy = fabsf(real(g.xf[0x101B]));
                auto quad = [&](GxVertex a, GxVertex b, float dx, float dy) {
                    GxVertex c = a, d = b;
                    float x = dx * wide / 2 / (sx ? sx : 320), y = dy * wide / 2 / (sy ? sy : 240);
                    a.pos[0] -= x * a.pos[3];
                    a.pos[1] -= y * a.pos[3];
                    c.pos[0] += x * c.pos[3];
                    c.pos[1] += y * c.pos[3];
                    b.pos[0] -= x * b.pos[3];
                    b.pos[1] -= y * b.pos[3];
                    d.pos[0] += x * d.pos[3];
                    d.pos[1] += y * d.pos[3];
                    for (const GxVertex *k : { &a, &b, &d, &a, &d, &c }) out.push_back(*k);
                };
                if (primitive == 7)
                    for (int i = 0; i < count; i++) {
                        GxVertex a = v[i], b = v[i];
                        float y = wide / 2 / (sy ? sy : 240);
                        a.pos[1] -= y * a.pos[3];
                        b.pos[1] += y * b.pos[3];
                        quad(a, b, 1, 0);
                    }
                else
                    for (int i = 0; i + 1 < count; i += primitive == 5 ? 2 : 1) {
                        float wa = v[i].pos[3], wb = v[i + 1].pos[3];
                        float dx = v[i + 1].pos[0] / (wb ? wb : 1) - v[i].pos[0] / (wa ? wa : 1),
                              dy = v[i + 1].pos[1] / (wb ? wb : 1) - v[i].pos[1] / (wa ? wa : 1);
                        bool flat = fabsf(dx * sx) > fabsf(dy * sy);
                        quad(v[i], v[i + 1], flat ? 0 : 1, flat ? 1 : 0);
                    }
            }
        }
    }

    struct Texture {
        uint32_t address;
        int w, h, format, paletteFormat;
        uint32_t palette;
        int wrapS, wrapT;
        bool smooth;
    };
    static inline void (*onTexture)(const Gx &g, Texture &t) = nullptr; // Can give it another picture
    static Texture texture(const Gx &g, int map) {
        int r = (map < 4 ? 0x80 : 0xA0) + (map & 3);
        uint32_t mode = g.bp[r], size = g.bp[r + 8], pal = g.bp[r + 0x18];
        Texture t = { (g.bp[r + 0x14] & 0xFFFFFF) << 5, int(size & 1023) + 1, int(size >> 10 & 1023) + 1, int(size >> 20 & 15),
            int(pal >> 10 & 3), g.palettes[pal & 0x3FF], int(mode & 3), int(mode >> 2 & 3), bool(mode >> 4 & 1) };
        if (onTexture && (t.format == 8 || t.format == 9)) onTexture(g, t);
        return t;
    }
    static int textureBytes(int w, int h, int format) {
        static const uint8_t bw[16] = { 8, 8, 8, 4, 4, 4, 4, 8, 8, 8, 4, 8, 8, 8, 8, 8 },
                             bh[16] = { 8, 4, 4, 4, 4, 4, 4, 4, 8, 4, 4, 4, 4, 4, 8, 4 };
        return (w + bw[format] - 1) / bw[format] * ((h + bh[format] - 1) / bh[format]) * (format == 6 ? 64 : 32);
    }
    static uint32_t fade(uint32_t v, int format) {
        // A 16-bit color: brightness and alpha, 565, or 5A3
        auto five = [](uint32_t x) { return x << 3 | x >> 2; };
        if (format == 0) return (v & 255) * 0x01010100 | v >> 8;
        if (format == 1) return five(v >> 11) << 24 | ((v >> 5 & 63) << 2 | (v >> 9 & 3)) << 16 | five(v & 31) << 8 | 255;
        if (v & 0x8000) return five(v >> 10 & 31) << 24 | five(v >> 5 & 31) << 16 | five(v & 31) << 8 | 255;
        uint32_t a = v >> 12 & 7;
        return (v >> 8 & 15) * 17 << 24 | (v >> 4 & 15) * 17 << 16 | (v & 15) * 17 << 8 | (a << 5 | a << 2 | a >> 1);
    }
    static bool decode(const Gx &g, const Texture &t, uint32_t *out, int pitch) {
        // To red, green, blue, alpha from the top byte down
        const uint8_t *p = g.memory(t.address), *pal = t.format >= 8 && t.format <= 10 ? g.memory(t.palette) : nullptr;
        if (!p || (t.format >= 8 && t.format <= 10 && !pal)) return false;
        auto put = [&](int x, int y, uint32_t c) {
            if (x < t.w && y < t.h) out[y * pitch + x] = c;
        };
        auto look = [&](uint32_t i) { return fade(pal[i * 2] << 8 | pal[i * 2 + 1], t.paletteFormat); };
        static const uint8_t bw[16] = { 8, 8, 8, 4, 4, 4, 4, 0, 8, 8, 4, 0, 0, 0, 8, 0 },
                             bh[16] = { 8, 4, 4, 4, 4, 4, 4, 0, 8, 4, 4, 0, 0, 0, 8, 0 };
        int w = bw[t.format], h = bh[t.format];
        if (!w) return false;
        for (int by = 0; by < t.h; by += h)
            for (int bx = 0; bx < t.w; bx += w) {
                if (t.format == 6) {
                    for (int i = 0; i < 16; i++)
                        put(bx + (i & 3), by + i / 4, p[i * 2 + 1] << 24 | p[32 + i * 2] << 16 | p[33 + i * 2] << 8 | p[i * 2]);
                    p += 64;
                }
                else if (t.format == 14) {
                    for (int s = 0; s < 4; s++, p += 8) {
                        uint32_t a = p[0] << 8 | p[1], b = p[2] << 8 | p[3], c[4] = { fade(a, 1), fade(b, 1), 0, 0 };
                        auto mix = [&](uint32_t x, uint32_t y, int m, int n, int d) {
                            uint32_t v = 0;
                            for (int k = 8; k < 32; k += 8) v |= ((x >> k & 255) * m + (y >> k & 255) * n) / d << k;
                            return v;
                        };
                        if (a > b) c[2] = mix(c[0], c[1], 5, 3, 8) | 255, c[3] = mix(c[0], c[1], 3, 5, 8) | 255;
                        else c[2] = mix(c[0], c[1], 1, 1, 2) | 255, c[3] = c[2] & ~255u;
                        for (int i = 0; i < 16; i++)
                            put(bx + (s & 1) * 4 + (i & 3), by + (s >> 1) * 4 + i / 4, c[p[4 + i / 4] >> (6 - (i & 3) * 2) & 3]);
                    }
                }
                else
                    for (int y = 0; y < h; y++)
                        for (int x = 0; x < w; x++) {
                            int i = y * w + x;
                            uint32_t c = 0;
                            switch (t.format) {
                                case 0: c = (p[i / 2] >> (i & 1 ? 0 : 4) & 15) * 0x11111111u; break;
                                case 1: c = p[i] * 0x01010101u; break;
                                case 2: c = (p[i] & 15) * 0x11111100u | (p[i] >> 4) * 17; break;
                                case 3: c = fade(p[i * 2] << 8 | p[i * 2 + 1], 0); break;
                                case 4: c = fade(p[i * 2] << 8 | p[i * 2 + 1], 1); break;
                                case 5: c = fade(p[i * 2] << 8 | p[i * 2 + 1], 2); break;
                                case 8: c = look(p[i / 2] >> (i & 1 ? 0 : 4) & 15); break;
                                case 9: c = look(p[i]); break;
                                case 10: c = look((p[i * 2] << 8 | p[i * 2 + 1]) & 0x3FFF); break;
                            }
                            put(bx + x, by + y, c);
                        }
                if (t.format != 6 && t.format != 14) p += 32;
            }
        return true;
    }
};
