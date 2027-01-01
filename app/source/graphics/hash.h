// A quick number for some data, to tell whether it's the same as before
#pragma once
#include <cstdint>
#include <cstring>

inline uint64_t hashOf(const void *data, int size, uint64_t start) { // Whole pairs of words only
    const uint32_t *w = (const uint32_t *)data;
    uint32_t a = uint32_t(start), b = uint32_t(start >> 32) ^ 0x9E3779B9;
    for (int i = 0; i + 1 < size / 4; i += 2) {
        a = (a ^ w[i]) * 0x01000193;
        b = (b ^ w[i + 1]) * 0x85EBCA6B;
        a ^= b >> 15;
    }
    return uint64_t(b) << 32 | a;
}

inline uint64_t hashAll(const void *data, uint32_t size, uint64_t start) { // The last few bytes too
    uint32_t rest[2] = {}, left = size & 7;
    memcpy(rest, (const uint8_t *)data + size - left, left);
    return hashOf(rest, 8, hashOf(data, size, start) ^ size);
}

struct Spread { // For tables by such a number, or by one with its parts next to each other. The usual one only takes the lower half
    size_t operator()(uint64_t v) const { return (uint32_t(v >> 32) * 0x9E3779B1u) ^ (uint32_t(v) * 0x85EBCA6Bu); }
};
