// Follows the commands the game sends to a GameCube's graphics chip, keeping the state they set
#pragma once
#include <cstdint>
#include <cstring>

static const uint8_t KEPT_COMMANDS = 0x41; // Our own: commands to carry out again (place, size, number), see maps.cpp

// The chip's registers that are used here (bp), with the names of Nintendo's library where it has one
enum GxRegister : uint32_t {
    GEN_MODE = 0x00,
    INDIRECT_ORDERS = 0x27,
    STAGE_ORDERS = 0x28,
    STAGE_INDIRECT = 0x10,
    SCISSOR_TOP_LEFT = 0x20,
    SCISSOR_BOTTOM_RIGHT = 0x21,
    DEPTH_MODE = 0x40,
    BLEND_MODE = 0x41,
    FIXED_ALPHA = 0x42,
    PICTURE_FORMAT = 0x43,
    COPY_TOP_LEFT = 0x49,
    COPY_SIZE = 0x4A,
    COPY_ADDRESS = 0x4B,
    CLEAR_ALPHA_RED = 0x4F,
    CLEAR_GREEN_BLUE = 0x50,
    CLEAR_DEPTH = 0x51,
    COPY = 0x52,
    SCISSOR_OFFSET = 0x59,
    STAGE_COLORS = 0xC0,
    FOG = 0xF1,
    ALPHA_TEST = 0xF3,
    DEPTH_TEXTURE = 0xF5,
};
enum : uint32_t { VIEWPORT = 0x101A, TEXTURE_COORDS = 0x1040, DUAL_TEXTURE = 0x1012 }; // And of its transform unit (xf)

struct Gx {
    uint32_t bp[256] = {}, xf[0x1100] = {}, vat[8][3] = {}, base[16] = {}, stride[16] = {};
    uint64_t vcd = 0;
    int16_t colors[4][4] = {}, constants[4][4] = {}; // Red, green, blue, alpha
    uint32_t palettes[1024] = {};
    uint32_t matrices[2] = {}, mask = 0xFFFFFF;
    uint32_t draws = 0, vertices = 0, lists = 0, copies = 0, unknown = 0;
    // What to do with a draw (its data is big endian, as sent) and with a copy of the picture; both may be left out
    void (*onDraw)(Gx &, int primitive, int format, int count, const uint8_t *data, int size) = nullptr;
    void (*onCopy)(Gx &) = nullptr;
    void (*onPalette)(Gx &, uint32_t address) = nullptr; // One goes to texture memory
    void (*onList)(Gx &, uint32_t address, uint32_t size) = nullptr;
    const uint8_t *(*memory)(uint32_t address) = nullptr; // Finds what an address in the commands refers to

    [[gnu::always_inline]] static uint32_t get(const uint8_t *p, int n) {
        // The Wii U has the same byte order as the commands, and can read numbers from any address
        const bool swap = __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__;
#ifdef __PPC__
        // As a whole number by all means: for a float the compiler would use a float's load, which crashes at an odd address
        if (n == 4) {
            uint32_t v;
            asm("lwz%U1%X1 %0,%1" : "=r"(v) : "m"(*(const uint8_t (*)[4])p));
            return v;
        }
#endif
        if (n == 4) {
            uint32_t v;
            memcpy(&v, p, 4);
            return swap ? __builtin_bswap32(v) : v;
        }
        if (n == 2) {
            uint16_t v;
            memcpy(&v, p, 2);
            return swap ? __builtin_bswap16(v) : v;
        }
        uint32_t v = 0;
        while (n--) v = v << 8 | *p++;
        return v;
    }

    int vertexSizeOf(int f) {
        // The last answer holds until the vertices' layout changes
        if (!(sizesKnown >> f & 1)) sizes[f] = vertexSize(f), sizesKnown |= 1 << f;
        return sizes[f];
    }
    int vertexSize(int f) const {
        // Bytes a vertex takes in the commands: indices of 1 or 2 bytes, or the values themselves
        static const uint8_t types[8] = { 1, 1, 2, 2, 4, 4, 4, 4 }, colors[8] = { 2, 3, 4, 2, 3, 4, 4, 4 };
        uint32_t lo = uint32_t(vcd & 0x1FFFF), hi = uint32_t(vcd >> 17), a = vat[f][0], b = vat[f][1], c = vat[f][2];
        int size = __builtin_popcount(lo & 0x1FF);
        auto add = [&](uint32_t mode, int direct) { size += mode == 1 ? direct : mode == 2 ? 1 : mode == 3 ? 2 : 0; };
        add(lo >> 9 & 3, ((a & 1) + 2) * types[a >> 1 & 7]);
        uint32_t normal = lo >> 11 & 3;
        if (normal == 1) size += ((a >> 9 & 1) ? 9 : 3) * types[a >> 10 & 7];
        else if (normal) size += (normal - 1) * ((a >> 9 & 1) && (a >> 31) ? 3 : 1);
        add(lo >> 13 & 3, colors[a >> 14 & 7]);
        add(lo >> 15 & 3, colors[a >> 18 & 7]);
        const uint32_t tex[8] = { a >> 21, b, b >> 9, b >> 18, 0, c >> 5, c >> 14, c >> 23 };
        for (int i = 0; i < 8; i++) {
            uint32_t t = tex[i];
            if (i == 4) t = (b >> 27 & 1) | (b >> 28 & 7) << 1; // Its shift is in the next register, but its size isn't
            add(hi >> (i * 2) & 3, ((t & 1) + 1) * types[t >> 1 & 7]);
        }
        return size;
    }

    // The game sets hundreds of registers for each flame, mostly to what they were. So each group of them that's used together has a
    // number that's new whenever something in it changes, also after going back to an earlier state: the same number, the same values
    enum BpGroup : uint8_t { NO_GROUP, MODE, STAGES, OUTPUT, OFFSET, PALETTE, MAPS_1, PLACES_1, MAPS_2, PLACES_2, MAPS_3, COLORS, LAST, BP_GROUPS };
    struct Versions {
        uint32_t bp[BP_GROUPS] = {}, layout = 0, arrays = 0; // Of the vertices, and where the arrays they come from are
        uint32_t coords = 0, viewport = 0, constants = 0; // Coords: how textures are laid on
    };
    static inline uint32_t lastVersion = 0, lastApart = 0;
    static BpGroup groupOf(uint32_t reg) {
        return reg == 0 ? MODE : reg < 0x06 ? NO_GROUP : reg < 0x22 ? STAGES : reg < 0x25 ? NO_GROUP : reg < 0x44 ? OUTPUT : reg == 0x59 ? OFFSET :
            reg == 0x64 || reg == 0x65 ? PALETTE : reg < 0x80 ? NO_GROUP : reg < 0x94 ? MAPS_1 : reg < 0x98 ? PLACES_1 : reg < 0xB4 ? MAPS_2 :
            reg < 0xB8 ? PLACES_2 : reg < 0xC0 ? MAPS_3 : reg < 0xE0 ? COLORS : reg < 0xEE || reg > 0xFD ? NO_GROUP : LAST;
    }
    struct Groups {
        uint8_t of[256]; // With the top bit for those that do more than being kept
        constexpr Groups() : of() {}
    };
    static const uint8_t *groups() {
        static const Groups all = [] {
            Groups g;
            for (uint32_t r = 0; r < 256; r++)
                g.of[r] = groupOf(r) | ((r >= 0xE0 && r < 0xE8) || r == 0x65 || r == 0x45 || r == 0x52 || r == 0xFE ? 0x80 : 0);
            return g;
        }();
        return all.of;
    }
    void renewVersions() { // When the values came from somewhere else
        for (uint32_t &v : versions.bp) v = ++(apart ? lastApart : lastVersion);
        versions.layout = versions.arrays = versions.coords = versions.viewport = versions.constants = ++(apart ? lastApart : lastVersion);
    }

    void setLayout(uint32_t &to, uint32_t v) {
        if (to == v) return;
        to = v;
        versions.layout = ++(apart ? lastApart : lastVersion);
    }
    void setCp(uint32_t reg, uint32_t v) {
        int n = reg & 15;
        if (reg >= 0xA0 && reg < 0xC0) { // By far the most, as models set all arrays again and again
            uint32_t &to = reg < 0xB0 ? base[n] : stride[n];
            if (reg >= 0xB0) v &= 0xFF;
            if (to == v) return;
            to = v;
            versions.arrays = ++(apart ? lastApart : lastVersion);
            return;
        }
        switch (reg >> 4) {
            case 3: matrices[0] = v; break;
            case 4: matrices[1] = v; break;
            case 5:
            case 6: {
                const uint64_t now = (reg >> 4) == 5 ? (vcd & ~uint64_t(0x1FFFF)) | (v & 0x1FFFF) : (vcd & 0x1FFFF) | uint64_t(v & 0xFFFF) << 17;
                if (now == vcd) break;
                vcd = now;
                sizesKnown = 0;
                versions.layout = ++(apart ? lastApart : lastVersion);
                break;
            }
            case 7:
            case 8:
            case 9:
                if (vat[n & 7][(reg >> 4) - 7] != v) sizesKnown = 0;
                setLayout(vat[n & 7][(reg >> 4) - 7], v);
                break;
        }
    }
    [[gnu::always_inline]] void setBp(uint32_t v, const uint8_t *group) {
        const uint32_t reg = v >> 24, was = bp[reg], now = (was & ~mask) | (v & mask), kind = group[reg];
        mask = 0xFFFFFF;
        if (now != was) {
            bp[reg] = now;
            versions.bp[kind & 0x7F] = ++(apart ? lastApart : lastVersion);
        }
        if (!(kind & 0x80)) return;
        if (reg >= 0xE0 && reg < 0xE8) setColor(reg - 0xE0, v);
        else setSpecial(reg, v);
    }
    [[gnu::always_inline]] void setColor(int which, uint32_t v) {
        // Color registers and constants share these numbers, told apart by the top bit
        const bool constant = v & 0x800000;
        int16_t *c = (constant ? constants : colors)[which / 2];
        auto part = [](uint32_t x) { return int16_t(int16_t(x << 5) >> 5); };
        int16_t &one = c[which & 1 ? 2 : 0], &two = c[which & 1 ? 1 : 3]; // Blue and green, or red and alpha
        const int16_t first = part(v), second = part(v >> 12);
        if (constant && (one != first || two != second)) versions.constants = ++(apart ? lastApart : lastVersion);
        one = first, two = second;
    }
    [[gnu::noinline]] void setSpecial(uint32_t reg, uint32_t v) {
        if (reg == 0xFE) mask = v & 0xFFFFFF; // For the next register only
        if (reg == 0x65) { // Where a palette in texture memory came from
            palettes[v & 0x3FF] = bp[0x64] << 5;
            if (onPalette) onPalette(*this, bp[0x64] << 5);
        }
        if (reg == 0x45 && (v & 2)) finish = true;
        if (reg == 0x52) {
            copies++;
            if (onCopy) onCopy(*this);
        }
    }
    static const uint32_t PLACES = 0x78; // Before it there are only the matrices for where things are, which change all the time
    void setXf(uint32_t at, const uint8_t *from, int n) {
        uint32_t *to = xf + at;
        if (at + n <= PLACES || (at >= 0x400 && at + n <= 0x500)) { // Or how normals are turned
            for (int i = 0; i < n; i++) to[i] = get(from + i * 4, 4);
            return;
        }
        for (int i = 0; i < n && at < 0x1100; i++, at++) {
            const uint32_t v = get(from + i * 4, 4);
            if (xf[at] == v) continue;
            xf[at] = v;
            if (at >= VIEWPORT && at < VIEWPORT + 6) versions.viewport = ++(apart ? lastApart : lastVersion);
            else if (at < 0x400 || (at >= 0x500 && at < 0x600) || at >= 0x1000) versions.coords = ++(apart ? lastApart : lastVersion);
        }
    }

    static inline bool (*pause)() = nullptr; // Asked after each draw whether to stop there for now
    static inline bool paused = false;
    static inline bool (*noRoom)() = nullptr;
    const uint8_t *run(const uint8_t *p, const uint8_t *end, bool list = false) {
        // Runs whole commands, and returns where the first unfinished one starts
        const uint8_t *first = p, *group = groups();
        while (p < end && !(endFrame && !list)) {
            const uint8_t *start = p;
            int left = int(end - p) - 1, op = *p++;
            if (op == 0) { // Nothing: lists are filled up with these
                while (end - p >= 4 && !get(p, 4)) p += 4;
                continue;
            }
            if (op == 0x48 || op == 0x44) continue;
            if (op == 0x61 && left >= 4 && p[0] != COPY) { // Most are this
                do { // And there are many in a row
                    setBp(get(p, 4), group);
                    p += 5;
                } while (end - p >= 4 && p[-1] == 0x61 && p[0] != COPY);
                p--;
            }
            else if (op == 0x08) {
                if (left < 5) return start;
                setCp(p[0], get(p + 1, 4));
                p += 5;
            }
            else if (op == 0x61) {
                if (left < 4) return start;
                if (!list && !apart && noRoom && p[0] == COPY && (p[2] & 0x40) && noRoom()) { // A picture is done, but can't be shown yet
                    paused = true;
                    return start;
                }
                setBp(get(p, 4), group);
                p += 4;
            }
            else if (op == 0x10) {
                if (left < 4) return start;
                int n = (get(p, 2) & 15) + 1;
                uint32_t at = get(p + 2, 2);
                if (left < 4 + n * 4) return start;
                setXf(at, p + 4, n);
                p += 4 + n * 4;
            }
            else if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) {
                // A matrix or light from an array
                if (left < 4) return start;
                int array = 12 + (op - 0x20) / 8, n = (p[2] >> 4) + 1;
                uint32_t at = get(p + 2, 2) & 0xFFF;
                const uint8_t *from = memory(base[array] + get(p, 2) * stride[array]);
                if (from) setXf(at, from, n);
                p += 4;
            }
            else if (op == 0x40) {
                if (left < 8) return start;
                uint32_t at = get(p, 4), size = get(p + 4, 4);
                const uint8_t *from = memory(at);
                if (apart && from && !memory(at + size - 1)) from = nullptr; // The game may write something else there meanwhile
                lists++;
                if (onList) onList(*this, at, size);
                if (from && !list && !(onWhole && onWhole(*this, from, size))) run(from, from + size, true);
                p += 8;
            }
            else if (op == KEPT_COMMANDS && !list) {
                // Our own, not a GameCube's: commands anywhere in memory, with a number that's new whenever they are. Never from a
                // list, as the game may have reused its memory already, and anything there could look like this
                if (left < 12) return start;
                const uint8_t *from = (const uint8_t *)(uintptr_t)get(p, 4);
                stable = get(p + 8, 4);
                run(from, from + get(p + 4, 4), true);
                stable = 0;
                p += 12;
                if (pause && !list && !apart && pause()) {
                    paused = true;
                    return p;
                }
            }
            else if (op >= 0x80 && op < 0xC0) {
                if (left < 2) return start;
                int n = get(p, 2), size = vertexSizeOf(op & 7);
                if (left < 2 + n * size) return start;
                draws++;
                vertices += n;
                if (onDraw && n) onDraw(*this, op >> 3 & 7, op & 7, n, p + 2, size);
                p += 2 + n * size;
                if (pause && !list && !apart && pause()) {
                    paused = true;
                    return p;
                }
            }
            else {
                if (!unknown++) {
                    badOp = op;
                    badLeft = left;
                    memcpy(badBytes, start - (start - first < 48 ? start - first : 48), 64);
                    badAt = int(start - first);
                }
                if (list) return end; // Whatever follows isn't commands either
            }
        }
        return p;
    }
    uint32_t stable = 0; // While in commands that stay the same: their number
    bool finish = false; // The game wants to know when everything up to here is drawn
    bool endFrame = false; // Set by onCopy to make run() return after this command
    int badOp = -1, badLeft = 0, badAt = 0;
    uint8_t badBytes[64];
    int sizes[8] = {};
    uint32_t sizesKnown = 0;
    Versions versions; // At the end, as saved pictures begin with the rest
    bool (*onWhole)(Gx &, const uint8_t *from, uint32_t size) = nullptr; // Returns if it drew a whole list, which then has nothing but draws
    bool apart = false; // It carries out a copy of the commands on another thread (drawn-packer.cpp), so it never stops for others
};
