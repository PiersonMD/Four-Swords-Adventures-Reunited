// Models with light on them, or with parts that move on their own. What light does depends on where a corner is, so it's worked out for
// each picture. The strips of a model share most of their corners though, so each different one is kept once, already read.
// The results are the same as from GxFront::vertex()
#pragma once
#include "gx_front.h"

namespace Lit {

struct Corner {
    float pos[3], normal[3];
    uint32_t color[2], matrix;
};

[[gnu::always_inline]] inline float oneByRoot(float x) {
#ifdef __PPC__
    // The processor has no root, but a good guess that two steps make exact
    double guess;
    asm("frsqrte %0,%1" : "=f"(guess) : "f"(double(x)));
    float y = guess;
    y *= 1.5f - 0.5f * x * y * y;
    return y * (1.5f - 0.5f * x * y * y);
#else
    return 1 / sqrtf(x);
#endif
}

// Around all corners that one matrix moves
struct Box {
    uint32_t matrix;
    float low[3], high[3];
    void take(const float *p) {
        for (int i = 0; i < 3; i++) low[i] = std::min(low[i], p[i]), high[i] = std::max(high[i], p[i]);
    }
};

// The light on a color (parts 0 to 3) or an alpha (part 3), with everything read from the registers once for a whole draw
class Channel {
    struct Light {
        float color[4], place[3], way[3], rise[3], fall[3];
    } lights[8];
    int count, from, to, diffuse;
    bool lit, fades, spot, ownMaterial, ownAmbient;
    float material[4], ambient[4];

    static void parts(uint32_t v, float *c) {
        for (int i = 0; i < 4; i++) c[i] = (v >> (24 - i * 8) & 255) * (1 / 255.0f);
    }

public:
    void prepare(const Gx &g, int channel, bool alpha) {
        const uint32_t c = g.xf[(alpha ? 0x1010 : 0x100E) + channel];
        from = alpha ? 3 : 0, to = alpha ? 4 : 3;
        ownMaterial = c & 1, lit = c & 2, ownAmbient = c & 64;
        fades = c & 0x200, spot = c & 0x400;
        diffuse = c >> 7 & 3;
        parts(g.xf[0x100C + channel], material);
        parts(g.xf[0x100A + channel], ambient);
        const uint32_t on = (c >> 2 & 15) | (c >> 11 & 15) << 4;
        count = 0;
        for (int l = 0; l < 8 && lit; l++) {
            if (!(on >> l & 1)) continue;
            const uint32_t *x = g.xf + 0x600 + l * 16;
            Light &light = lights[count++];
            parts(x[3], light.color);
            for (int i = 0; i < 3; i++) {
                light.rise[i] = GxFront::real(x[4 + i]), light.fall[i] = GxFront::real(x[7 + i]);
                light.place[i] = GxFront::real(x[10 + i]), light.way[i] = GxFront::real(x[13 + i]);
            }
        }
    }

    // For the chip's own shader, which has one light like that at most (see Shader::forChip)
    bool simple() const {
        if (!lit) return true;
        if (count > 1 || ownAmbient) return false;
        if (!count) return true;
        const float *f = lights[0].fall;
        return diffuse >= 2 && (!fades || (spot && f[0] >= 0 && f[1] >= 0 && f[2] >= 0));
    }
    bool plain() const { return !lit; } // Of an alpha
    void forChip(float (*to)[4], int alpha) const {
        float *own = to[7] + alpha;
        *own = ownMaterial;
        for (int i = from; i < this->to; i++) to[0][i] = ownMaterial ? 0 : material[i];
        if (alpha) return;
        for (int i = 0; i < 3; i++) to[1][i] = lit ? ambient[i] : 1;
        const bool one = lit && count;
        to[5][0] = to[6][0] = 1; // Nothing that divides by 0
        if (!one) return; // Its color stays black
        const Light &l = lights[0];
        for (int i = 0; i < 3; i++) to[2][i] = l.color[i], to[3][i] = l.place[i], to[4][i] = l.way[i];
        if (!fades) return;
        const bool never = !l.fall[0] && !l.fall[1] && !l.fall[2]; // It counts as no light then
        for (int i = 0; i < 3 && !never; i++) to[5][i] = l.rise[i], to[6][i] = l.fall[i];
        if (never) to[5][0] = 0;
    }

    [[gnu::always_inline]] void shade(const float *at, const float *n, uint32_t vertex, float *out) const {
        float own[4];
        if (ownMaterial || (lit && ownAmbient)) parts(vertex, own);
        const float *m = ownMaterial ? own : material;
        if (!lit) {
            for (int i = from; i < to; i++) out[i] = m[i];
            return;
        }
        float sum[4];
        const float *a = ownAmbient ? own : ambient;
        for (int i = from; i < to; i++) sum[i] = a[i];
        for (int l = 0; l < count; l++) {
            const Light &light = lights[l];
            float x = light.place[0] - at[0], y = light.place[1] - at[1], z = light.place[2] - at[2];
            const float d2 = x * x + y * y + z * z, by = d2 ? oneByRoot(d2) : 0;
            x *= by, y *= by, z *= by;
            const float dot = x * n[0] + y * n[1] + z * n[2];
            float strength = 1;
            if (fades) {
                float cosine, down;
                if (spot) {
                    cosine = std::max(0.0f, x * light.way[0] + y * light.way[1] + z * light.way[2]);
                    down = light.fall[0] + light.fall[1] * (d2 * by) + light.fall[2] * d2;
                }
                else { // A highlight
                    cosine = dot >= 0 ? std::max(0.0f, n[0] * light.way[0] + n[1] * light.way[1] + n[2] * light.way[2]) : 0;
                    down = light.fall[0] + light.fall[1] * cosine + light.fall[2] * cosine * cosine;
                }
                const float up = light.rise[0] + light.rise[1] * cosine + light.rise[2] * cosine * cosine;
                strength = down ? std::max(0.0f, up / down) : 0;
            }
            if (diffuse) strength *= diffuse == 1 ? dot : std::max(0.0f, dot);
            for (int i = from; i < to; i++) sum[i] += strength * light.color[i];
        }
        for (int i = from; i < to; i++) out[i] = m[i] * std::min(1.0f, std::max(0.0f, sum[i]));
    }
};

// For the current draw: its matrices, and its lights
class Shader {
    struct Matrix {
        float place[4][4], eye[3][4], normal[3][3];
    };
    static inline Matrix matrices[64];
    static inline Channel color[2], alpha[2];

    static void prepare(GxFront::Reader &r, uint64_t used) {
        const Gx &g = *r.gx;
        for (uint64_t left = used; left; left &= left - 1) {
            const int m = __builtin_ctzll(left);
            Matrix &to = matrices[m];
            r.use(m);
            memcpy(to.place, r.m, sizeof(to.place));
            for (int i = 0; i < 12; i++) to.eye[i / 4][i % 4] = GxFront::real(g.xf[(m * 4 + i) & 0xFF]);
            for (int i = 0; i < 9; i++) to.normal[i / 3][i % 3] = GxFront::real(g.xf[0x400 + (m & 31) * 3 + i]);
        }
        for (int i = 0; i < r.channels && i < 2; i++) color[i].prepare(g, i, false), alpha[i].prepare(g, i, true);
    }

public:
    static bool can(const GxFront::Reader &r) { return !r.odd && (r.lit || r.each); }

    // If all of it is beyond one of the picture's edges
    static bool outside(GxFront::Reader &r, const Box *boxes, uint32_t count) {
        int beyond = 15;
        for (uint32_t i = 0; i < count && beyond; i++) {
            const Box &b = boxes[i];
            r.use(b.matrix);
            const float (*m)[4] = r.m;
            // Beyond an edge if even the corner of the box that's nearest to it is
            float center[3], half[3];
            for (int k = 0; k < 3; k++) center[k] = (b.low[k] + b.high[k]) * 0.5f, half[k] = b.high[k] - center[k];
            for (int edge = 0; edge < 4; edge++) {
                if (!(beyond >> edge & 1)) continue;
                const float *row = m[edge >> 1], *w = m[3];
                float most = 0;
                if (edge & 1) { // To the right or below: x > w
                    most = w[3] - row[3];
                    for (int k = 0; k < 3; k++) most += (w[k] - row[k]) * center[k] + fabsf(w[k] - row[k]) * half[k];
                }
                else {
                    most = w[3] + row[3];
                    for (int k = 0; k < 3; k++) most += (w[k] + row[k]) * center[k] + fabsf(w[k] + row[k]) * half[k];
                }
                if (most >= 0) beyond &= ~(1 << edge);
            }
        }
        return beyond;
    }

    // Where the corners are
    static void places(GxFront::Reader &r, uint64_t used, const Corner *corners, uint32_t count, uint8_t *to, uint32_t stride) {
        prepare(r, used);
        for (uint32_t i = 0; i < count; i++) {
            const Corner &c = corners[i];
            const float (*m)[4] = matrices[c.matrix].place, a = c.pos[0], b = c.pos[1], d = c.pos[2];
            float *o = ((GxVertex *)(to + i * stride))->pos;
            const float x = m[0][0] * a + m[0][1] * b + m[0][2] * d + m[0][3], y = m[1][0] * a + m[1][1] * b + m[1][2] * d + m[1][3];
            o[0] = x;
            o[1] = y;
            o[2] = m[2][0] * a + m[2][1] * b + m[2][2] * d + m[2][3];
            o[3] = m[3][0] * a + m[3][1] * b + m[3][2] * d + m[3][3];
        }
    }

    // The chip's own shader (lit_vertex.vsh) does all of it for the light nearly every model has: at most one, on one channel. This
    // makes its constants, from C4 on: 8 for the light, then 10 for each matrix. Its corners keep the number of theirs in pos.w
    static const int MOST_MATRICES = 24, BEFORE = 8, EACH = 10;
    static bool chipCanPlace(const GxFront::Reader &r) { // Cartoon shading has a coordinate made of the color, always one of the first two
        for (int i = 2; i < r.coords; i++)
            if (r.out[i].input < 0) return false;
        return true;
    }
    static bool chipCan(const GxFront::Reader &r) { return r.channels < 2 && (!r.channels || (color[0].simple() && alpha[0].plain())); }
    static bool forChip(GxFront::Reader &r, uint64_t used, float (*to)[4]) {
        prepare(r, used);
        if (!chipCan(r)) return false;
        memset(to, 0, BEFORE * sizeof(to[0]));
        if (r.channels) color[0].forChip(to, 0), alpha[0].forChip(to, 1);
        else {
            for (int i = 0; i < 3; i++) to[1][i] = 1;
            to[5][0] = to[6][0] = to[7][0] = to[7][1] = 1;
        }
        for (int i = 0; i < r.coords && i < 2; i++) to[7][2 + i] = r.out[i].input < 0; // From the color
        to += BEFORE;
        for (uint64_t left = used; left; left &= left - 1) {
            const int m = __builtin_ctzll(left);
            const Matrix &from = matrices[m];
            memcpy(to, from.place, 64);
            memcpy(to + 4, from.eye, 48);
            for (int i = 0; i < 3; i++) memcpy(to[7 + i], from.normal[i], 12), to[7 + i][3] = 0;
            to += EACH;
        }
        return true;
    }
    static void forChip(const GxFront::Reader &r, const Corner &c, const float (*tex)[3], uint64_t used, GxVertex &to) {
        static const float none[3] = {};
        const uint64_t before = used & ((uint64_t(1) << c.matrix) - 1);
        for (int k = 0; k < 3; k++) to.pos[k] = c.pos[k], to.color[1][k] = c.normal[k];
        to.pos[3] = __builtin_popcountll(before) * EACH, to.color[1][3] = 0;
        for (int k = 0; k < 4; k++) to.color[0][k] = (c.color[0] >> (24 - k * 8) & 255) * (1 / 255.0f);
        for (int k = 0; k < r.coords; k++) memcpy(to.tex[k], r.out[k].input < 0 ? none : tex[k], 12);
    }

    // The rest of them. The texture coordinates that colors don't make were worked out before
    static void colors(const GxFront::Reader &r, const Corner *corners, const float (*tex)[3], uint32_t count, uint8_t *to, uint32_t stride) {
        const int channels = std::min(r.channels, 2), coords = r.coords;
        for (uint32_t i = 0; i < count; i++) {
            const Corner &c = corners[i];
            const Matrix &m = matrices[c.matrix];
            GxVertex &o = *(GxVertex *)(to + i * stride);
            float eye[3], n[3];
            if (r.lit) {
                for (int k = 0; k < 3; k++) {
                    eye[k] = m.eye[k][0] * c.pos[0] + m.eye[k][1] * c.pos[1] + m.eye[k][2] * c.pos[2] + m.eye[k][3];
                    n[k] = m.normal[k][0] * c.normal[0] + m.normal[k][1] * c.normal[1] + m.normal[k][2] * c.normal[2];
                }
                const float length2 = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
                if (length2) {
                    const float by = oneByRoot(length2);
                    for (float &x : n) x *= by;
                }
            }
            for (int k = 0; k < channels; k++) {
                color[k].shade(eye, n, c.color[k], o.color[k]);
                alpha[k].shade(eye, n, c.color[k], o.color[k]);
            }
            if (!channels)
                for (int k = 0; k < 4; k++) o.color[0][k] = (c.color[0] >> (24 - k * 8) & 255) * (1 / 255.0f);
            if (channels < 2)
                for (int k = 0; k < 4; k++) o.color[1][k] = o.color[0][k];
            for (int k = 0; k < coords; k++, tex++) {
                const int input = r.out[k].input;
                float *t = o.tex[k];
                if (input >= 0) t[0] = tex[0][0], t[1] = tex[0][1], t[2] = tex[0][2];
                else t[0] = o.color[-1 - input][0], t[1] = o.color[-1 - input][1], t[2] = 1;
            }
        }
    }

    // One corner as it's kept
    static void read(GxFront::Reader &r, const uint8_t *p, Corner &c, float (*tex)[3]) {
        c = {};
        r.numbers(r.pos, r.find(r.pos, p), c.pos);
        if (r.normal.mode) r.numbers(r.normal, r.find(r.normal, p), c.normal);
        for (int i = 0; i < 2; i++) c.color[i] = r.color[i].mode ? GxFront::color(r.find(r.color[i], p), r.color[i].type) : 0xFFFFFFFF;
        c.matrix = r.each ? p[0] & 63 : r.gx->xf[0x1018] & 63;
        for (int i = 0; i < r.coords; i++)
            if (r.out[i].input >= 0) r.place(i, p, tex[i]);
    }
};

} // namespace Lit
