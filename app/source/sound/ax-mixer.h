// The sound chip's program AX, which Navi Trackers' sound library uses. This mixes 5 milliseconds at a time.
// How it works comes from Dolphin's AX.cpp and DSPAccelerator.cpp (Copyright 2008 Dolphin Emulator Project, GPL-2.0-or-later),
// rewritten to work directly on the game's memory. Needs a big-endian machine, or memory already swapped by 16-bit words
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

struct AxMixer {
    static const int STEP = 32, STEPS = 5, PART = STEP * STEPS; // Samples a millisecond, and milliseconds
    typedef uint16_t u16;
    typedef int16_t s16;
    typedef uint32_t u32;
    typedef int32_t s32;

    struct Long {
        u16 h, l;
        operator u32() const { return u32(h) << 16 | l; }
        void operator=(u32 v) { h = v >> 16, l = v; }
    };
    struct Volume {
        u16 now, change;
    };
    enum { MAIN_L, MAIN_R, A_L, A_R, B_L, B_R, B_S, MAIN_S, A_S, BUFFERS }; // As a voice has them
    struct Voice {
        Long next, self;
        u16 resampling, table, mixing, running, streams;
        Volume volumes[BUFFERS];
        u16 delay[7]; // Between the ears, which nothing does here
        u16 changes[STEPS]; // How many for each millisecond
        Long changesAt;
        s16 last[BUFFERS]; // What it ended with, so that the library can fade out one it drops
        s16 volume, volumeChange;
        u16 unknown[3];
        u16 loops, format;
        Long loopStart, end, at;
        s16 factors[16];
        u16 gain, scale;
        s16 y1, y2;
        Long ratio; // 0x10000 plays a sample for each one mixed
        u16 fraction;
        s16 history[4];
        u16 loopScale;
        s16 loopY1, loopY2;
        u16 lowPass;
        s16 lowY;
        u16 lowA;
        s16 lowB;
        u16 looped, rest[24];
    };
    static_assert(sizeof(Voice) == 0xF4, "voices are 244 bytes");

    const uint8_t *aram = nullptr;
    void *(*memory)(u32) = nullptr;
    bool older = false; // The first version, whose voices have no low pass filter and other settings for where they go
    u32 voicesMixed = 0, unknownCommand = 0, unknownFormat = 0;

    void run(const u16 *list) {
        // A list of commands
        u32 voices = 0;
        auto address = [&]() -> s32 * {
            const u32 a = u32(list[0]) << 16 | list[1];
            list += 2;
            return a ? (s32 *)memory(a) : nullptr;
        };
        for (int n = 0; n < 512; n++) {
            const u16 command = *list++;
            switch (command) {
                case 0x00: start((const u16 *)address()); break;
                case 0x01: {
                    const s32 *from = address();
                    for (int i = 0; i < 3; i++) {
                        const u16 volume = *list++;
                        static const int to[3][3] = { { MAIN_L, MAIN_R, MAIN_S }, { A_L, A_R, A_S }, { B_L, B_R, B_S } };
                        for (int k = 0; k < 3; k++, from += PART)
                            for (int j = 0; j < PART; j++) buffers[to[i][k]][j] += int64_t(from[j]) * volume >> 15;
                        from -= PART * 3; // They're all made of the same
                    }
                    break;
                }
                case 0x02: voices = u32(list[0]) << 16 | list[1], list += 2; break;
                case 0x03: mixVoices(voices); break;
                case 0x04:
                case 0x05: {
                    s32 *to = address(), *from = address();
                    exchange(command == 4, to, from);
                    break;
                }
                case 0x06: {
                    s32 *to = address();
                    save(MAIN_L, to), save(MAIN_R, to + PART), save(MAIN_S, to + PART * 2);
                    break;
                }
                case 0x07:
                case 0x11: { // The same on both sides, or the opposite on the left
                    const s32 *from = address();
                    if (from == surroundAt) from = surround;
                    for (int i = 0; i < PART; i++) {
                        buffers[MAIN_L][i] = command == 0x07 ? from[i] : -from[i];
                        buffers[MAIN_R][i] = from[i];
                        buffers[MAIN_S][i] = 0;
                    }
                    break;
                }
                case 0x08: list += 10; break;
                case 0x09: exchange(false, nullptr, address()); break;
                case 0x0A:
                case 0x0B:
                case 0x0C: break;
                case 0x0D: list = (const u16 *)address(); break; // It goes on there
                case 0x0E: {
                    surroundAt = address();
                    s16 *to = (s16 *)address();
                    save(MAIN_S, surroundAt);
                    memcpy(surround, buffers[MAIN_S], sizeof(surround));
                    for (int i = 0; i < PART; i++) to[i * 2] = clamp(buffers[MAIN_R][i]), to[i * 2 + 1] = clamp(buffers[MAIN_L][i]);
                    break;
                }
                case 0x0F: return;
                case 0x10: {
                    s32 *to = address();
                    const s32 *from = address();
                    save(B_L, to), save(B_R, to + PART);
                    for (int i = 0; i < PART; i++) {
                        buffers[MAIN_L][i] += buffers[B_L][i] = from[i];
                        buffers[MAIN_R][i] -= buffers[B_R][i] = from[PART + i];
                    }
                    break;
                }
                case 0x12: {
                    const u16 threshold = list[0], frames = list[1];
                    list += 2;
                    compress(threshold, frames, (const u16 *)address());
                    break;
                }
                case 0x13: {
                    s32 *a = address(), *b = address();
                    save(A_L, a), save(A_R, a + PART), save(A_S, a + PART * 2), save(B_S, b);
                    for (int to : { MAIN_L, MAIN_R, B_L, B_R }) add(to, address());
                    break;
                }
                default: unknownCommand = command | 0x10000; return;
            }
        }
    }

private:
    s32 buffers[BUFFERS][PART] = {};
    u16 compressing = 0;
    // The surround sound it gave the game, which it gets back unchanged the next time. The game also writes a byte into it by mistake,
    // when a stream has no voice yet. On a GameCube that stays in the processor's cache, and never reaches the chip
    s32 surround[PART] = {}, *surroundAt = nullptr;

    static s16 clamp(s32 v) { return std::clamp<s32>(v, -0x8000, 0x7FFF); }
    void save(int which, s32 *to) {
        memcpy(to, buffers[which], PART * 4);
    }
    void add(int which, const s32 *from) {
        for (int i = 0; from && i < PART; i++) buffers[which][i] += from[i];
    }
    void exchange(bool a, s32 *to, const s32 *from) {
        // The game adds its echo to what it gets here, and hands it back later
        if (to) save(a ? A_L : B_L, to), save(a ? A_R : B_R, to + PART), save(a ? A_S : B_S, to + PART * 2);
        if (from) add(MAIN_L, from), add(MAIN_R, from + PART), add(MAIN_S, from + PART * 2);
    }
    void start(const u16 *with) {
        // What the voices that were dropped ended with, going down to nothing
        static const int order[BUFFERS] = { MAIN_L, MAIN_R, MAIN_S, A_L, A_R, A_S, B_L, B_R, B_S };
        for (int which : order) {
            const s32 value = s32(u32(with[0]) << 16 | with[1]), change = s16(with[2]);
            with += 3;
            for (int i = 0; i < PART; i++) buffers[which][i] = value ? value + i * change : 0;
        }
    }
    void compress(int threshold, u16 frames, const u16 *tables) {
        bool loud = false;
        for (int i = 0; i < PART && !loud; i++) loud = std::abs(buffers[MAIN_L][i]) > threshold || std::abs(buffers[MAIN_R][i]) > threshold;
        int table;
        if (loud) table = compressing, compressing = frames;
        else if (compressing) table = 11 + --compressing;
        else return;
        const u16 *by = tables + table * PART;
        for (int i = 0; i < PART; i++)
            for (int side : { MAIN_L, MAIN_R }) buffers[side][i] = int64_t(buffers[side][i]) * by[i] >> 15;
    }

    // --- A voice ---

    u32 at, end, loopStart, format, scale;
    s32 y1, y2;
    int read(Voice &v) {
        // The next sample from the chip's memory. Addresses there count what the format is made of: 4, 8 or 16 bits
        s32 sample;
        u32 step;
        if (!format) { // ADPCM: a byte with a scale and two factors, then 14 samples of 4 bits
            const uint8_t two = aram[(at >> 1) & 0xFFFFFF];
            const s32 four = at & 1 ? s32(two << 28) >> 28 : s32(two << 24) >> 28;
            const s16 *f = v.factors + (scale >> 4 & 7) * 2;
            sample = clamp(four * (1 << (scale & 15)) + ((0x400 + f[0] * y1 + f[1] * y2) >> 11));
            step = 2;
            at++;
            if (!(end & 15) && at == end) at = loopStart + 1;
            else if ((end & 15) == 1 && at == end - 1) at = loopStart;
            else if (!(at & 15)) {
                scale = aram[(at >> 1) & 0xFFFFFF];
                at += 2;
                step = 4;
            }
        }
        else {
            const int bits = format & 3, shift = (format >> 4 & 3) == 0 ? 11 : (format >> 4 & 3) == 1 ? 0 : 16;
            s32 raw;
            if (bits == 1) raw = int8_t(aram[at & 0xFFFFFF]);
            else if (bits == 2) raw = s16(aram[(at * 2) & 0xFFFFFF] << 8 | aram[(at * 2 + 1) & 0xFFFFFF]);
            else raw = 0, unknownFormat = format | 0x10000;
            const s16 *f = v.factors + (scale >> 4 & 7) * 2;
            sample = s16((s32(s16(v.gain)) * raw >> shift) + (f[0] * y1 >> shift) + (f[1] * y2 >> shift));
            step = 2;
            at++;
        }
        y2 = y1;
        y1 = sample;
        if (at == end + step - 1) {
            at = loopStart;
            if (!v.loops) v.running = 0;
            else {
                scale = v.loopScale;
                if (v.streams != 1) y1 = v.loopY1, y2 = v.loopY2;
                else (older ? v.lowPass : v.looped)++; // The older program's voices end with it, without the filter
            }
        }
        return sample;
    }

    void take(Voice &v, s16 *to) {
        // A millisecond of it, at the speed it wants
        at = v.at, end = v.end, loopStart = v.loopStart, format = v.format, scale = v.scale;
        y1 = v.y1, y2 = v.y2;
        auto next = [&] { return v.running ? read(v) : 0; };
        if (v.resampling == 2) {
            for (int i = 0; i < STEP; i++) to[i] = next();
            memcpy(v.history, to + STEP - 4, 8);
        }
        else {
            s16 *h = v.history;
            u32 place = v.fraction;
            const u32 ratio = v.ratio;
            for (int i = 0; i < STEP; i++) {
                for (place += ratio; place >= 0x10000; place -= 0x10000) h[0] = h[1], h[1] = h[2], h[2] = h[3], h[3] = next();
                // Between two samples in a straight line. The chip has tables for a rounder one, which are Nintendo's
                to[i] = (h[0] * s32((0x10000 - place) >> 1) + h[1] * s32(place >> 1)) >> 15;
            }
            v.fraction = place;
        }
        v.at = at, v.scale = scale;
        v.y1 = y1, v.y2 = y2;
    }

    u32 whereTo(u32 mixing) const {
        // Two bits for each buffer: it goes there, and its volume moves
        u32 to = 0;
        auto put = [&](int which, bool on, bool moves) { to |= (on ? 1u : 0) << which * 2 | (moves ? 2u : 0) << which * 2; };
        auto bit = [&](int n) { return mixing >> n & 1; };
        if (!older) {
            put(MAIN_L, bit(0), bit(3)), put(MAIN_R, bit(1), bit(3)), put(MAIN_S, bit(2), bit(3));
            put(A_L, bit(4), bit(6)), put(A_R, bit(5), bit(6)), put(A_S, bit(7), bit(8));
            put(B_L, bit(9), bit(11)), put(B_R, bit(10), bit(11)), put(B_S, bit(12), bit(13));
        }
        else {
            const bool two = bit(4), a = two ? (mixing & 7) == 1 : bit(0), b = two ? !(mixing & 6) : bit(1), s = !two && bit(2), moves = bit(3);
            put(MAIN_L, true, moves), put(MAIN_R, true, moves), put(MAIN_S, s, moves);
            put(A_L, a, moves), put(A_R, a, moves), put(A_S, a && (two || s), moves);
            put(B_L, b, moves), put(B_R, b, moves), put(B_S, b && s, moves);
        }
        return to;
    }

    void mixVoices(u32 first) {
        for (u32 a = first; a;) {
            Voice &v = *(Voice *)memory(a);
            const u16 *changes = v.changesAt ? (const u16 *)memory(v.changesAt) : nullptr;
            const bool on = v.running == 1;
            for (int ms = 0; ms < STEPS; ms++) {
                for (int i = v.changes[ms]; i > 0 && changes; i--, changes += 2)
                    if (changes[0] < sizeof(Voice) / 2) ((u16 *)&v)[changes[0]] = changes[1];
                if (v.running == 1) mixStep(v, ms * STEP);
            }
            if (on || v.running == 1) voicesMixed++;
            a = v.next;
        }
    }

    void mixStep(Voice &v, int from) {
        s16 samples[STEP];
        take(v, samples);
        for (s16 &s : samples) {
            s = clamp(s * v.volume >> 15);
            v.volume += v.volumeChange;
        }
        if (!older && v.lowPass)
            for (s16 &s : samples) v.lowY = s = clamp((v.lowA * s + v.lowB * v.lowY) >> 15);
        static const int lasts[BUFFERS] = { 0, 3, 1, 4, 2, 5, 8, 6, 7 }; // They're saved in another order
        const u32 to = whereTo(v.mixing);
        for (int which = 0; which < BUFFERS; which++) {
            if (!(to >> which * 2 & 1)) continue;
            Volume &volume = v.volumes[which];
            const u16 change = to >> which * 2 & 2 ? volume.change : 0;
            s32 *out = buffers[which] + from, s = 0;
            for (int i = 0; i < STEP; i++) {
                s = clamp(s32(samples[i]) * volume.now >> 15);
                out[i] += s;
                volume.now += change;
            }
            v.last[lasts[which]] = s;
        }
    }
};
