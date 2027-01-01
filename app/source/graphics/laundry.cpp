// All four Links on the TV come from the same drawings, each with a table of 16 colors. In it the last four before white are
// those of their clothes, and the nine before these are always the same: their eyes, belt, boots and skin. That's how such a table is known,
// wherever the game has it, when the game gives it to the graphics chip. Enemies and rupees have tables with the same skin and clothes, but not
// the same eyes. It's changed in the game's memory, which is where the 3DS
// systems' picture comes from as well.
//
// The faces at the edge of the screen are pictures of their own, with 256 colors each, of which the caps have some to themselves.
//
// The others have more colors and some dots of their own, so they need other pictures. Link's are in blocks of 8 by 8 dots, which are the same
// for the TV and for the GBAs, in whatever order the game puts them together. Basket.bin knows those blocks by a hash, and says for each of the
// four which dots have another color. It has nothing of the game's own pictures.
#include "laundry.h"
#include <cstring>
#include <cstdlib>
#include "choices.h"
#include "drawing.h"
#include "gba.h"
#include "hash.h"
#include "system.h"

typedef uint16_t Shades[4]; // From dark to light
static const uint16_t BODY[9] = { 0x995F, 0xBF3F, 0xFFC5, 0xC8A5, 0xF0A5, 0xB905, 0xD1E8, 0xEED0, 0xFF97 };
static const Shades CLOTHES[4][2] = {
    { { 0x95C5, 0xA6C9, 0xB347, 0xCB73 }, { 0xCAE9, 0xE3B0, 0xEFD6, 0xF7DA } }, // Green
    { { 0xC8A5, 0xE0A5, 0xF185, 0xF694 }, { 0xE18E, 0xFAB6, 0xFB1A, 0xFF9C } }, // Red
    { { 0x94B5, 0x9E19, 0xBADB, 0xCF9D }, { 0x9A77, 0xAF3E, 0xCF7F, 0xE7BF } }, // Blue
    { { 0xC0B0, 0xE4F9, 0xF1DC, 0xFEBF }, { 0xC9B5, 0xE69B, 0xEF1D, 0xF77E } }, // Purple
};
// The GBAs' have red in the lowest bits
static const Shades GBA_CLOTHES[4][2] = {
    { { 0x15C5, 0x26C9, 0x17AA, 0x4F72 }, { 0x26F2, 0x43B8, 0x5BDB, 0x6BDD } },
    { { 0x14B2, 0x14BB, 0x155F, 0x529F }, { 0x3998, 0x5ABE, 0x6B1E, 0x739F } },
    { { 0x54A5, 0x6A25, 0x7EED, 0x7393 }, { 0x5E66, 0x7B2B, 0x7F73, 0x7FB9 } },
    { { 0x40B0, 0x6CBB, 0x7D7F, 0x7EBF }, { 0x55B2, 0x6E99, 0x771B, 0x7B7D } },
};

static const int FACE_COLORS = 250; // What comes after them isn't used, and differs between the releases
struct Cap {
    uint64_t name; // Of the whole table as it is on the disc
    struct {
        uint8_t at;
        uint16_t color;
    } colors[40];
};
static const Cap CAPS[4] = {
    // Green
    { 0x2453E209CA36E26CULL, { { 4, 0xCAEA }, { 5, 0xDF8F }, { 6, 0xCAEA }, { 10, 0xCF2B }, { 11, 0xCB0A }, { 12, 0xE3B1 }, { 13, 0xE7B2
        }, { 14, 0xEBD5 }, { 15, 0xEFD7 }, { 16, 0xEFD7 }, { 17, 0xE7B1 }, { 18, 0xCAE9 }, { 19, 0xE3B0 }, { 20, 0xEBD4 }, { 21, 0xEBD4 },
        { 22, 0xF3D8 }, { 23, 0xE3B0 }, { 24, 0xE7B3 }, { 25, 0xEBB3 }, { 26, 0xEFD6 }, { 28, 0xEBD4 }, { 34, 0xD32C }, { 35, 0xE3B0 }, {
        36, 0xEBD4 }, { 41, 0xE7B3 }, { 43, 0xD32C }, { 44, 0xE3B1 }, { 45, 0xE7B2 }, { 51, 0xDFAF }, { 54, 0xE7B3 } } },
    // Red
    { 0x65F16283D226D45EULL, { { 5, 0xEE12 }, { 7, 0xE18E }, { 8, 0xF675 }, { 10, 0xFAB7 }, { 11, 0xFB3A }, { 12, 0xF254 }, { 13, 0xFAD7
        }, { 14, 0xFB19 }, { 15, 0xE5AF }, { 16, 0xFB5B }, { 17, 0xFAD8 }, { 18, 0xFAD8 }, { 19, 0xFB19 }, { 20, 0xFAF8 }, { 21, 0xFAF9 },
        { 23, 0xFB19 }, { 24, 0xFB19 }, { 28, 0xFAB7 }, { 34, 0xE5B0 }, { 35, 0xFAB6 }, { 36, 0xFAD7 }, { 37, 0xFB5B }, { 42, 0xFAD8 }, {
        45, 0xFAD8 }, { 48, 0xFAF9 }, { 64, 0xFB5B }, { 65, 0xFB5B } } },
    // Blue
    { 0x6687C443BD2EEAFDULL, { { 4, 0x9E78 }, { 5, 0xA6DB }, { 6, 0x9E99 }, { 8, 0x9E78 }, { 9, 0xAB1D }, { 11, 0xB75E }, { 12, 0xBB5E },
        { 13, 0xD79F }, { 14, 0xD79F }, { 15, 0xB75E }, { 16, 0xA2BA }, { 18, 0xAF3E }, { 19, 0xAB1D }, { 20, 0xCB7E }, { 21, 0xB33E }, {
        22, 0xBB5E }, { 23, 0xC77E }, { 24, 0xDB9F }, { 25, 0xD79F }, { 26, 0xB33E }, { 27, 0xBF5E }, { 28, 0xC35E }, { 29, 0xCF7F }, {
        30, 0xAF3E }, { 32, 0xAF3E }, { 33, 0xBF5E }, { 39, 0xDB9F }, { 40, 0xC35E }, { 48, 0xB33E }, { 49, 0xB33E }, { 58, 0xBF5E }, {
        59, 0xB75E } } },
    // Purple
    { 0xD3B6B0718802C212ULL, { { 4, 0xC9B5 }, { 5, 0xD618 }, { 6, 0xC9B5 }, { 9, 0xD1F7 }, { 10, 0xDA39 }, { 12, 0xCDB6 }, { 13, 0xE6BC },
        { 14, 0xEABC }, { 15, 0xF33D }, { 16, 0xF35D }, { 17, 0xE6BC }, { 18, 0xDE5A }, { 19, 0xE69B }, { 20, 0xE27B }, { 21, 0xEADC }, {
        22, 0xEF1D }, { 23, 0xE69B }, { 24, 0xEADC }, { 25, 0xEAFC }, { 26, 0xE27B }, { 27, 0xEADC }, { 28, 0xF33D }, { 29, 0xEF3D }, {
        31, 0xEADC }, { 36, 0xD5F7 }, { 37, 0xF35D }, { 43, 0xDE5A }, { 44, 0xE6BC }, { 54, 0xEADC } } },
};
static struct {
    bool known;
    uint64_t pastelName;
    uint16_t clean[FACE_COLORS];
} faces[4];

static uint64_t nameOf(const uint16_t *table) {
    uint64_t name = 14695981039346656037ULL;
    for (int i = 0; i < FACE_COLORS; i++) name = (name ^ table[i]) * 1099511628211ULL;
    return name;
}

static void washClothes(uint16_t *table) {
    if (memcmp(table + 2, BODY, sizeof(BODY))) return;
    for (auto &c : CLOTHES)
        if (!memcmp(table + 11, c[choices.laundry != SOFTENED], sizeof(Shades))) {
            memcpy(table + 11, c[choices.laundry == SOFTENED], sizeof(Shades));
            memoryWritten(table, 32);
            return;
        }
}

static void washFace(uint16_t *table) {
    static const uint16_t FIRST[4] = { 0, 0x6000, 0x8000, 0x5000 }; // All four have these
    if (memcmp(table, FIRST, sizeof(FIRST))) return;
    const uint64_t name = nameOf(table);
    for (int i = 0; i < 4; i++) {
        auto &face = faces[i];
        if (choices.laundry == SOFTENED && name == CAPS[i].name) {
            memcpy(face.clean, table, sizeof(face.clean));
            for (auto &c : CAPS[i].colors)
                if (c.at) table[c.at] = c.color;
            face.pastelName = nameOf(table);
            face.known = true;
        }
        else if (choices.laundry != SOFTENED && face.known && name == face.pastelName) memcpy(table, face.clean, sizeof(face.clean));
        else continue;
        memoryWritten(table, sizeof(face.clean));
        return;
    }
}

static void onPalette(Gx &g, uint32_t address) { // The game always says that it has 256 colors
    uint16_t *table = (uint16_t *)g.memory(address);
    if (!table || !g.memory(address + 511)) return;
    washClothes(table);
    washFace(table);
}

// --- The others ---

static const int MOST_BLOCKS = 512, BLOCK = 64, FACE = 32 * 32, SHEET = 256 * 256; // Dots
extern "C" const uint8_t basketFile[]; // basket.bin
struct Others {
    int blocks;
    uint64_t names[MOST_BLOCKS];
    uint16_t at[2048]; // Where to find a name, from 1. 0 is free
    struct {
        uint16_t colors[32], gbaColors[32];
        uint8_t dots[MOST_BLOCKS * BLOCK]; // The number of its color from 1, or 0 for Link's own
        uint16_t faceColors[128];
        uint8_t faceDots[FACE];
    } players[4];
};
static Others *others = nullptr;

// Pictures of our own, which textures find at addresses where the game has no memory
static const uint32_t OURS = 0x3000000, STEP = 0x20000, SHEETS = 12;
struct Sheet {
    uint8_t dots[SHEET]; // In the chip's order for 256 colors: blocks of 8 by 4
    uint16_t colors[256];
    uint8_t was[SHEET / 2]; // The game's, which it was made from
    uint32_t address, count, lastUsed, written;
    int player;
};
struct Face {
    uint8_t dots[FACE];
    uint16_t colors[256];
    bool made;
    uint32_t written;
};
static Sheet *sheets[SHEETS];
static Face otherFaces[4];

const uint8_t *laundryMemory(uint32_t offset) {
    if (offset < OURS || offset >= OURS + (SHEETS + 4) * STEP) return nullptr;
    const uint32_t which = (offset - OURS) / STEP, at = (offset - OURS) % STEP;
    if (which < SHEETS) return sheets[which] && at < SHEET + 512 ? sheets[which]->dots + at : nullptr;
    return at < FACE + 512 ? otherFaces[which - SHEETS].dots + at : nullptr;
}

uint32_t laundryWritten(const void *from) {
    const uint8_t *p = (const uint8_t *)from;
    for (Sheet *s : sheets)
        if (s && p >= s->dots && p < (const uint8_t *)(s + 1)) return s->written;
    for (Face &f : otherFaces)
        if (p >= f.dots && p < (const uint8_t *)(&f + 1)) return f.written;
    return 0;
}

static const uint8_t *unpack(const uint8_t *from, uint16_t *colors, int most, uint8_t *dots) {
    const uint32_t size = ((const uint32_t *)from)[1];
    memcpy(colors, from + 8, most * 2);
    from += 8 + most * 2;
    for (uint32_t i = 0; i + 1 < size; i += 2) {
        memset(dots, from[i + 1], from[i]);
        dots += from[i];
    }
    return from + size;
}
static bool readOthers() {
    if (others) return true;
    Others *o = (Others *)calloc(1, sizeof(Others));
    if (!o) return false;
    o->blocks = *(const uint32_t *)basketFile;
    memcpy(o->names, basketFile + 4, o->blocks * 8);
    for (int i = 0; i < o->blocks; i++) {
        uint32_t k = uint32_t(o->names[i]) % 2048;
        while (o->at[k]) k = (k + 1) % 2048;
        o->at[k] = i + 1;
    }
    const uint8_t *from = basketFile + 4 + o->blocks * 8;
    for (auto &p : o->players) {
        from = unpack(from, p.colors, 32, p.dots);
        for (int i = 0; i < 32; i++) { // Red is lowest there, and the top bit isn't used. 0 stays what can be seen through
            const uint16_t c = p.colors[i];
            p.gbaColors[i] = c ? (c & 31) << 10 | (c & 0x3E0) | (c >> 10 & 31) | 0x8000 : 0;
        }
    }
    for (auto &p : o->players) from = unpack(from, p.faceColors, 128, p.faceDots);
    others = o;
    return true;
}
static int findBlock(const uint32_t *rows) { // 8 of them, with the first dot highest. -1 if it isn't one that changes
    const uint64_t name = hashOf(rows, 32, 0);
    for (uint32_t k = uint32_t(name) % 2048; others->at[k]; k = (k + 1) % 2048)
        if (others->names[others->at[k] - 1] == name) return others->at[k] - 1;
    return -1;
}

static void makeSheet(Sheet &s, const uint8_t *from, bool all) {
    for (int b = 0; b < 1024; b++) {
        const uint32_t *rows = (const uint32_t *)(from + b * 32);
        if (!all && !memcmp(s.was + b * 32, rows, 32)) continue;
        memcpy(s.was + b * 32, rows, 32);
        const int found = findBlock(rows);
        const uint8_t *other = found < 0 ? nullptr : others->players[s.player].dots + found * BLOCK;
        uint8_t *to = s.dots + (b / 32 * 64 + b % 32) * 32;
        for (int y = 0; y < 8; y++, to += y == 4 ? 32 * 32 - 32 : 0)
            for (int x = 0; x < 8; x++, to++) {
                const uint8_t v = other ? *other++ : 0;
                *to = v ? 15 + v : rows[y] >> (28 - x * 4) & 15;
            }
    }
}

static int playerOf(const uint16_t *table) { // Whose clothes these are, as they are in the game
    if (!memcmp(table + 2, BODY, sizeof(BODY)))
        for (int i = 0; i < 4; i++)
            if (!memcmp(table + 11, CLOTHES[i][0], sizeof(Shades))) return i;
    return -1;
}

static uint32_t addressOf(uint32_t offset) { return (uint32_t)game_extab + OURS + offset; }

static void otherSheet(const Gx &g, GxFront::Texture &t, bool mayMake) {
    const uint16_t *table = (const uint16_t *)g.memory(t.palette);
    const uint8_t *from = g.memory(t.address);
    if (!table || !from || !g.memory(t.address + SHEET / 2 - 1)) return;
    const int player = playerOf(table);
    if (player < 0) return;
    uint32_t which = SHEETS, oldest = 0;
    for (uint32_t i = 0; i < SHEETS && which == SHEETS; i++) {
        if (sheets[i] && sheets[i]->address == t.address && sheets[i]->player == player) which = i;
        else if (!sheets[i] || (sheets[oldest] && sheets[i]->lastUsed < sheets[oldest]->lastUsed)) oldest = sheets[oldest] ? i : oldest;
    }
    if (mayMake) { // The 3DS systems' picture comes after the TV's, with what that had
        const bool isNew = which == SHEETS;
        if (isNew) {
            which = oldest;
            if (!sheets[which]) sheets[which] = (Sheet *)calloc(1, sizeof(Sheet));
            if (!sheets[which]) return;
        }
        Sheet &s = *sheets[which];
        if (isNew) s.address = t.address, s.player = player;
        if (isNew || writtenSince(from, SHEET / 2, s.count) || memcmp(s.colors, table, 32)) {
            const uint32_t count = writeCount;
            if (isNew || memcmp(s.was, from, sizeof(s.was)) || memcmp(s.colors, table, 32)) {
                makeSheet(s, from, isNew);
                memcpy(s.colors, table, 32);
                memcpy(s.colors + 16, others->players[player].colors, 64);
                s.written = ++writeCount;
            }
            s.count = count;
        }
        s.lastUsed = drawnFrames;
    }
    else if (which == SHEETS) return;
    t.address = addressOf(which * STEP);
    t.palette = t.address + SHEET;
    t.format = 9;
}

static void otherFace(const Gx &g, GxFront::Texture &t, bool mayMake) {
    static const uint16_t FIRST[4] = { 0, 0x6000, 0x8000, 0x5000 };
    const uint16_t *table = (const uint16_t *)g.memory(t.palette);
    const uint8_t *from = g.memory(t.address);
    if (!table || !from || memcmp(table, FIRST, sizeof(FIRST))) return;
    const uint64_t name = nameOf(table);
    for (int i = 0; i < 4; i++) {
        if (name != CAPS[i].name) continue;
        Face &face = otherFaces[i];
        if (!face.made) {
            if (!mayMake) return;
            const auto &p = others->players[i];
            bool used[256] = {};
            for (int k = 0; k < FACE; k++)
                if (!p.faceDots[k]) used[from[k]] = true;
            memcpy(face.colors, table, 512);
            uint8_t place[129] = {};
            int next = 255;
            for (int k = 0; k < FACE; k++) {
                const uint8_t v = p.faceDots[k];
                if (v && !place[v]) { // A place that no dot of Link's own needs
                    while (next > 0 && used[next]) next--;
                    place[v] = next;
                    face.colors[next--] = p.faceColors[v - 1];
                }
                face.dots[k] = v ? place[v] : from[k];
            }
            face.made = true;
            face.written = ++writeCount;
        }
        t.address = addressOf((SHEETS + i) * STEP);
        t.palette = t.address + FACE;
        return;
    }
}

static Gx *tvs = nullptr;
static void onTexture(const Gx &g, GxFront::Texture &t) {
    if (t.format == 8 && t.w == 256 && t.h == 256) otherSheet(g, t, &g == tvs);
    else if (t.format == 9 && t.w == 32 && t.h == 32) otherFace(g, t, &g == tvs);
}

static const uint8_t *gbaBlock(int player, const uint32_t *rows) {
    const int found = findBlock(rows);
    return found < 0 ? nullptr : others->players[player].dots + found * BLOCK;
}

// --- The choice ---

void changeLaundry() {
    const bool wrong = choices.laundry == WRONG_BASKET && readOthers();
    GxFront::onTexture = wrong ? onTexture : nullptr;
    static const uint16_t *colors[4];
    if (wrong)
        for (int i = 0; i < 4; i++) colors[i] = others->players[i].gbaColors;
    gbaWear(choices.laundry == CLEAN ? nullptr : GBA_CLOTHES, wrong ? gbaBlock : nullptr, colors);
}

void startLaundry(Gx &g) {
    g.onPalette = onPalette;
    tvs = &g;
    changeLaundry();
}
