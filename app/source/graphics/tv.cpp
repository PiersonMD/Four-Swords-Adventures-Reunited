#include "tv.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include <coreinit/time.h>
#include <gx2/display.h>
#include <gx2/event.h>
#include <gx2/mem.h>
#include <gx2/registers.h>
#include <gx2/state.h>
#include <gx2/swap.h>
#include <whb/gfx.h>
#include "draw.h"
#include "gba.h"
#include "second-pad.h"
#include "small-picture.h"
#include "system.h"
#include "test-script.h"
#include "textures.h"

// --- Where everything goes, in a TV picture of 1920 by 1080 ---

struct Place {
    float x, y, w, h;
};
static const float TV_WIDTH = 1920, TV_HEIGHT = 1080, GBA_SHAPE = 1.5f; // Width by height
static Place gamePlace = { 0, 0, 1440, 1080 }, gbaPlaces[4]; // Without a width it isn't shown

bool gamepadIsFirst = false, gamepadShowsGame = false;
int secondPadPlayer = -1, padOnTv = 0;
static float padGba[2]; // With the whole game on the GamePad: how far the GBA screen has grown over it, from 0 to 1
uint32_t playersThere = 15, playersOn3ds = 0;
static bool onPad(int i) { return (!i && gamepadIsFirst) || i == secondPadPlayer; } // Whoever plays with a GamePad has their screen there, not on the TV
static bool onTv(int i) { return !onPad(i) && !(playersOn3ds >> i & 1); }

static void moveTo(Place &p, const Place &goal) {
    if (!p.w) {
        p = goal;
        return;
    }
    float *now = &p.x;
    const float *want = &goal.x;
    bool near = true;
    for (int k = 0; k < 4; k++) near &= fabsf(want[k] - now[k]) < 4;
    for (int k = 0; k < 4; k++) now[k] = near ? want[k] : now[k] + (want[k] - now[k]) * 0.3f;
}

static void arrange() {
    // The game at the left and the GBA screens at the right. Screens in use are large, at the top, and the others wait in a
    // row below them. Places move there over a few pictures
    int inUse[4], waiting[4], using_ = 0, resting = 0;
    for (int i = 0; i < 4; i++) {
        if (!gbaPicture(i) || !onTv(i)) continue;
        if (gbaInUse(i)) inUse[using_++] = i;
        else if (playersThere >> i & 1) waiting[resting++] = i;
    }
    Place goals[4] = {}, game = { 0, 0, 1440, TV_HEIGHT };
    if (!using_ && !resting) game.x = 240; // Nothing beside it, so in the middle
    if (!using_) {
        const float h = resting > 3 ? 270 : 320, w = h * GBA_SHAPE;
        for (int k = 0; k < resting; k++) goals[waiting[k]] = { game.w + (TV_WIDTH - game.w - w) / 2, k * h, w, h };
    }
    else {
        const float h = std::min(480.0f, (TV_HEIGHT - (resting ? 120 : 0)) / using_), w = h * GBA_SHAPE;
        const float left = std::min(1440.0f, TV_WIDTH - w), column = TV_WIDTH - left;
        game = { 0, (TV_HEIGHT - left * 0.75f) / 2, left, left * 0.75f };
        for (int k = 0; k < using_; k++) goals[inUse[k]] = { left + (column - w) / 2, k * h, w, h };
        if (resting) {
            const float below = TV_HEIGHT - using_ * h, small = std::min({ column / resting / GBA_SHAPE, below, 160.0f });
            for (int k = 0; k < resting; k++) goals[waiting[k]] = { left + k * small * GBA_SHAPE, using_ * h, small * GBA_SHAPE, small };
        }
    }
    moveTo(gamePlace, game);
    for (int i = 0; i < 4; i++) {
        if (goals[i].w) moveTo(gbaPlaces[i], goals[i]);
        else gbaPlaces[i] = {};
    }
}

static void drawAt(const PartOf &part, const Place &p, float unit, bool smooth, bool over = false) {
    GX2SetViewport(p.x * unit, p.y * unit, p.w * unit, p.h * unit, 0, 1);
    drawPart(part.texture, part.x0, part.y0, part.x1, part.y1, smooth, over ? LAY_OVER : REPLACE);
}

// --- The GBA screens ---

uint32_t gbaShown[4], gbaRepeated[4], gbaMissed[4], gbaRefreshes = 0;

static void drawGba(int i, const Place &place, float unit) {
    static GX2Texture screens[4];
    uint32_t *picture = gbaPicture(i);
    if (!picture) return;
    GX2Texture &t = screens[i];
    if (!t.surface.width) {
        makeSurface(
            t.surface, 240, 160, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED, false);
        if (t.surface.pitch != 256) {
            problem("the GBA pictures' rows", t.surface.pitch);
            return;
        }
    }
    t.surface.image = picture;
    textureOf(t, t.surface);
    GX2Invalidate(GX2_INVALIDATE_MODE_TEXTURE, picture, t.surface.imageSize);
    // Each dot as a whole number of pixels stays sharp without smoothing, which is easier to read
    const float times = place.w * unit / 240;
    drawAt({ &t, 0, 0, 1, 1 }, place, unit, fabsf(times - roundf(times)) > 0.01f || times < 1);
}

static void countShown() {
    // How evenly the GBA screens in use are shown
    static uint32_t last[4];
    for (int i = 0; i < 4; i++) {
        const uint32_t n = gbaPorts && gbaInUse(i) ? gbaPictures(i) : 0;
        if (n && last[i]) {
            gbaShown[i]++;
            gbaRepeated[i] += n == last[i];
            gbaMissed[i] += n - last[i] > 1;
        }
        last[i] = n;
    }
}

static int playerOnPad(int pad) { return pad ? secondPadPlayer : 0; }
static float gbaOnPad(int pad) {
    // How much of the first GamePad player 1's GBA has, up to 1: always all of it, whatever they play with, unless the GamePad shows the whole game.
    // Then the game has it, but for when they play with the GamePad and need their GBA. The second GamePad is always played with
    const int player = playerOnPad(pad);
    if (!gbaPorts || player < 0 || !gbaPicture(player)) return 0;
    return !gamepadShowsGame ? 1 : pad || gamepadIsFirst ? padGba[pad] : 0;
}
static void drawPad(int pad, float width, float height, const PartOf &game) {
    const float grown = gbaOnPad(pad);
    if (grown < 1) {
        const float w = height * 4 / 3;
        drawAt(game, { (width - w) / 2, 0, w, height }, 1, true);
    }
    if (grown > 0) {
        const float times = std::max(1.0f, floorf(std::min(width / 240, height / 160))) * grown;
        drawGba(playerOnPad(pad), { (width - 240 * times) / 2, (height - 160 * times) / 2, 240 * times, 160 * times }, 1);
    }
}
static void growOnPad() {
    for (int pad = 0; pad < 2; pad++) {
        const int player = playerOnPad(pad);
        const float goal = gbaPorts && player >= 0 && gbaInUse(player) ? 1 : 0;
        float &now = padGba[pad];
        now = fabsf(goal - now) < 0.02f ? goal : now + (goal - now) * 0.3f;
    }
}

void saveGbaScreens(const char *path) {
    // The four under each other
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6 240 640 255\n");
    static uint8_t rows[640][240][3];
    memset(rows, 0, sizeof(rows));
    for (int i = 0; i < 4; i++)
        if (uint32_t *p = gbaPicture(i))
            for (int y = 0; y < 160; y++)
                for (int x = 0; x < 240; x++) memcpy(rows[i * 160 + y][x], p + y * 256 + x, 3);
    fwrite(rows, 1, sizeof(rows), f);
    fclose(f);
}

// --- Text ---

static const int CHARACTERS = 101, ARROW_LEFT = 127, ARROW_RIGHT = 128; // From the space on. 129 to 132 are spade, heart, diamond and club
struct Font { // As setup/make_letters.py writes it
    uint32_t height;
    struct {
        uint32_t dots;
        int8_t left;
        uint8_t width, advance, unused;
    } letters[CHARACTERS];
};
extern "C" const uint8_t letterFile[]; // letters.bin
static const Font &LARGE = ((const Font *)letterFile)[0], &SMALL = ((const Font *)letterFile)[1];

static const uint32_t WHITE = 0xFFFFFFFF, YELLOW = 0xFFE25AFF, OUTLINE = 0x1E220CFF;
static const uint32_t BROWN = 0x4A2E16FF, LIGHT_BROWN = 0x6E4C28FF, FADED = 0x967A48FF, DARK = 0x2A1C0EE0;
struct Sheet {
    uint32_t color, edge;
};
static const Sheet PAPER = { 0xBEA064FF, 0x54361AFF }, SIGN = { 0x5C9630FF, 0x223C14FF }; // Like those of the game's own menus
static const uint32_t PLAYER_COLORS[4] = { 0x3CA848FF, 0xD84438FF, 0x4478E8FF, 0xA050C8FF }; // As the four Links

static int widthOf(const Font &font, const char *text) {
    int width = 0;
    for (; *text; text++) width += font.letters[uint8_t(*text) - ' '].advance;
    return width;
}

static float roughness(uint32_t seed, int x, int y) { // From 0 to 1, always the same for the same place
    uint32_t n = seed * 0x9E3779B1u ^ x * 0x85EBCA6Bu ^ y * 0xC2B2AE35u;
    n = (n ^ n >> 15) * 0x2C1B3C6Du;
    return (n >> 8 & 0xFFFF) / 65535.0f;
}

// Paper with text, in pixels of a TV picture of 1080 lines
class Board {
    GX2Texture textures[4] = {}; // In turns, as the chip may still be reading the last
    int current = 0;
    const int width, height;

    void blend(int x, int y, uint32_t color, uint32_t cover) { // Cover is from 0 to 255
        if (x < 0 || y < 0 || x >= width || y >= height) return;
        const GX2Surface &s = textures[current].surface;
        uint32_t &to = ((uint32_t *)s.image)[y * s.pitch + x];
        const uint32_t alpha = (color & 255) * cover / 255;
        if (alpha == 255) {
            to = color;
            return;
        }
        // Colors are kept multiplied by their alpha, which is how drawPart lays them over a picture
        uint32_t sum = 0;
        for (int shift = 0; shift < 32; shift += 8)
            sum |= ((shift ? color >> shift & 255 : 255) * alpha + (to >> shift & 255) * (255 - alpha)) / 255 << shift;
        to = sum;
    }

public:
    Board(int width, int height) : width(width), height(height) {}
    bool clear() {
        GX2Texture &t = textures[current = (current + 1) % 4];
        if (!t.surface.image) {
            GX2Surface s = {};
            if (!makeSurface(s, width, height, GX2_SURFACE_FORMAT_UNORM_R8_G8_B8_A8, GX2_SURFACE_USE_TEXTURE, GX2_TILE_MODE_LINEAR_ALIGNED))
                return false;
            textureOf(t, s);
        }
        std::fill_n((uint32_t *)t.surface.image, t.surface.imageSize / 4, 0);
        return true;
    }
    void write(const Font &font, const char *text, int x, int y, uint32_t color) {
        for (; *text; text++) {
            const auto &l = font.letters[uint8_t(*text) - ' '];
            const uint8_t *dots = letterFile + l.dots;
            for (int row = 0; row < int(font.height); row++)
                for (int k = 0; k < l.width; k++, dots++)
                    if (*dots) blend(x + l.left + k, y + row, color, *dots);
            x += l.advance;
        }
    }
    void fill(int left, int top, int w, int h, int radius, uint32_t color) { // With round corners
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const float dx = radius - 0.5f - std::min(x, w - 1 - x), dy = radius - 0.5f - std::min(y, h - 1 - y);
                const float cover = dx > 0 && dy > 0 ? std::clamp(radius + 0.5f - sqrtf(dx * dx + dy * dy), 0.0f, 1.0f) : 1;
                blend(left + x, top + y, color, cover * 255);
            }
    }
    void outlined(const Font &font, const char *text, int x, int y, uint32_t color) {
        static const int8_t around[12][2] = { { 3, 0 }, { -3, 0 }, { 0, 3 }, { 0, -3 }, { 2, 2 }, { -2, 2 }, { 2, -2 }, { -2, -2 }, { 1, 3 },
            { -1, 3 }, { 1, -3 }, { -1, -3 } };
        for (auto &a : around) write(font, text, x + a[0], y + a[1], OUTLINE);
        write(font, text, x, y, color);
    }
    void sheet(int left, int top, int w, int h, const Sheet &sheet, int torn, bool shadow) {
        // Torn along its sides: each side has a point every 14 pixels, up to so far inside, and goes straight between them
        const auto side = [&](int which, int along) {
            const int k = along / 14;
            const float part = along % 14 / 14.0f;
            return torn * (roughness(w + which, k, 0) * (1 - part) + roughness(w + which, k + 1, 0) * part);
        };
        static const int GRAIN_WIDTH = 6, GRAIN_HEIGHT = 3, SHADOW = 12;
        for (int y = 0; y < h + (shadow ? SHADOW : 0); y++) {
            const float fromLeft = side(0, y), fromRight = side(1, y);
            for (int x = 0; x < w; x++) {
                const float up = y - side(2, x), down = h - 1 - y - side(3, x);
                const float across = std::min(x - fromLeft, w - 1 - x - fromRight), inside = std::min({ across, up, down });
                if (shadow && inside < 1) {
                    const float soft = std::min({ across, up - 8, down + SHADOW }) / SHADOW;
                    if (soft > 0) blend(left + x, top + y, 0x00000070, std::min(1.0f, soft) * 255);
                }
                if (inside <= 0) continue;
                if (inside < 4) {
                    blend(left + x, top + y, sheet.edge, std::min(1.0f, inside) * 255);
                    continue;
                }
                const int gx = x / GRAIN_WIDTH, gy = y / GRAIN_HEIGHT;
                const float px = x % GRAIN_WIDTH / float(GRAIN_WIDTH), py = y % GRAIN_HEIGHT / float(GRAIN_HEIGHT);
                const float grain = (roughness(7, gx, gy) * (1 - px) + roughness(7, gx + 1, gy) * px) * (1 - py)
                    + (roughness(7, gx, gy + 1) * (1 - px) + roughness(7, gx + 1, gy + 1) * px) * py;
                const int change = (grain - 0.5f) * 34;
                uint32_t color = 255;
                for (int shift = 8; shift < 32; shift += 8) color |= std::clamp(int(sheet.color >> shift & 255) + change, 0, 255) << shift;
                blend(left + x, top + y, color, 255);
            }
        }
    }
    void keep(std::vector<uint32_t> &copy) const {
        const GX2Surface &s = textures[current].surface;
        copy.assign((uint32_t *)s.image, (uint32_t *)s.image + s.imageSize / 4);
    }
    void putBack(const std::vector<uint32_t> &copy) { std::copy(copy.begin(), copy.end(), (uint32_t *)textures[current].surface.image); }
    void finish() {
        const GX2Surface &s = textures[current].surface;
        GX2Invalidate(GX2_INVALIDATE_MODE_CPU_TEXTURE, s.image, s.imageSize);
    }
    void draw(float x, float y, int w, int h, float scale, float unit, int without = 0) const {
        // Its first w by h pixels, or those without so many at each side
        if (!textures[current].surface.image) return;
        const float far = without;
        const PartOf part = { &textures[current], far / width, far / height, (w - far) / width, (h - far) / height };
        drawAt(part, { floorf(x) + far * scale, floorf(y) + far * scale, (w - 2 * far) * scale, (h - 2 * far) * scale }, unit, true, true);
    }
};

bool showSpeed = false;
static void drawSpeed(float unit, bool pad = false) { // First on the TV, and then on the GamePad
    // Pictures in the last half second, and the game's own speed, which counts the pictures that were left out too
    static const int WIDTH = 216, HEIGHT = 46;
    static Board board(WIDTH, HEIGHT);
    static uint32_t pictures = 0, stepsThen = 0;
    static OSTime then = 0;
    if (pad) return board.draw(8, 8, WIDTH, HEIGHT, 0.6f, 1);
    pictures++;
    const OSTime now = OSGetTime();
    if (now - then > (OSTime)OSMillisecondsToTicks(500)) {
        const float time = OSTicksToMilliseconds(now - then);
        const int speed = then ? std::min(99, int(pictures * 1000 / time + 0.5f)) : 0;
        const int percent = then ? std::min(999, int((graphicsFrames - stepsThen) * 1000 / 60.0f * 100 / time + 0.5f)) : 0;
        then = now;
        pictures = 0;
        stepsThen = graphicsFrames;
        if (!board.clear()) return;
        const uint32_t color = percent >= 95 ? 0x70F080FF : percent >= 75 ? 0xFFE040FF : 0xFF7060FF; // Green, yellow or red
        char text[20];
        board.fill(0, 0, WIDTH, HEIGHT, 14, DARK);
        snprintf(text, sizeof(text), "%d FPS", speed);
        board.write(SMALL, text, 16, 8, color);
        snprintf(text, sizeof(text), "%d%%", percent);
        board.write(SMALL, text, WIDTH - 16 - widthOf(SMALL, text), 8, color);
        board.finish();
    }
    board.draw(16, 16, WIDTH, HEIGHT, 1, unit);
}

static char message[2][64];
static int messagePlayer = -1;
static OSTime messageStart = 0, messageEnd = 0;
static bool messageNew = false;
void showMessage(const char *first, const char *second, int seconds, int player) {
    snprintf(message[0], sizeof(message[0]), "%s", first);
    snprintf(message[1], sizeof(message[1]), "%s", second);
    messagePlayer = player;
    messageStart = OSGetTime();
    messageEnd = messageStart + (OSTime)OSSecondsToTicks(seconds);
    messageNew = true;
}
static void drawMessage(float unit, float padWidth = 0, float padHeight = 0) {
    // Two lines near the bottom of the game's picture, with the player's number in their color if it's about one
    static const int MOST = 1300, HEIGHT = 136, PAPER_HEIGHT = 124, BADGE = 68;
    static Board board(MOST, HEIGHT);
    static int width = 0;
    const OSTime now = OSGetTime();
    if (now >= messageEnd) return;
    if (messageNew) {
        if (!board.clear()) return;
        const int left = messagePlayer >= 0 ? 28 + BADGE + 22 : 38;
        width = std::min(MOST, left + std::max(widthOf(LARGE, message[0]), widthOf(SMALL, message[1])) + 40);
        board.sheet(0, 0, width, PAPER_HEIGHT, PAPER, 9, true);
        if (messagePlayer >= 0) {
            const char number[2] = { char('1' + messagePlayer), 0 };
            board.fill(28, (PAPER_HEIGHT - BADGE) / 2, BADGE, BADGE, BADGE / 2, PLAYER_COLORS[messagePlayer]);
            board.outlined(LARGE, number, 28 + (BADGE - widthOf(LARGE, number)) / 2, (PAPER_HEIGHT - int(LARGE.height)) / 2, WHITE);
        }
        board.write(LARGE, message[0], left, 21, BROWN);
        board.write(SMALL, message[1], left, 68, LIGHT_BROWN);
        board.finish();
        messageNew = false;
    }
    // It slides in from below, and out again
    const float time = std::min(OSTicksToMilliseconds(now - messageStart), OSTicksToMilliseconds(messageEnd - now)) / 250.0f;
    const float away = 1 - std::min(1.0f, time), top = TV_HEIGHT - HEIGHT - 32;
    if (padWidth) {
        static const float SCALE = 0.62f; // Larger than on the TV, or it couldn't be read
        const float high = padHeight - HEIGHT * SCALE - 10;
        board.draw((padWidth - width * SCALE) / 2, high + (padHeight - high) * away * away, width, HEIGHT, SCALE, 1);
        return;
    }
    board.draw(gamePlace.x + (gamePlace.w - width) / 2, top + (TV_HEIGHT - top) * away * away, width, HEIGHT, 1, unit);
}

// The paper has some room around it on the board, for the sign at its top and its shadow
static const int MENU_WIDTH = 900, MENU_PAPER = 26, MENU_ROW = 60, MENU_TOP = 104, MENU_BOTTOM = 92, MENU_EDGE = 30;
static bool menuShown = false;
static int menuHeight = 0;
static Board menuBoard(MENU_WIDTH, MENU_TOP + MENU_LINES * MENU_ROW + MENU_BOTTOM);
void showMenu(const MenuLine *lines, int count, int chosen) {
    static const int NAMES = 64, VALUES = 460, VALUES_END = MENU_WIDTH - 80, SIGN_WIDTH = 330;
    static std::vector<uint32_t> empty; // The paper with only the sign, as drawing that takes a while
    menuHeight = MENU_TOP + count * MENU_ROW + MENU_BOTTOM;
    if (!menuBoard.clear()) return;
    const auto middle = [](const Font &font, const char *text, int from, int to) { return (from + to - widthOf(font, text)) / 2; };
    if (empty.empty()) {
        static const char *const title = "Options", *const help = "A or 2: Change      B or 1: Close";
        menuBoard.sheet(0, MENU_PAPER, MENU_WIDTH, menuHeight - MENU_PAPER - 12, PAPER, 14, true);
        menuBoard.sheet((MENU_WIDTH - SIGN_WIDTH) / 2, 0, SIGN_WIDTH, 78, SIGN, 9, false);
        menuBoard.outlined(LARGE, title, middle(LARGE, title, 0, MENU_WIDTH), (78 - int(LARGE.height)) / 2, YELLOW);
        menuBoard.write(SMALL, help, middle(SMALL, help, 0, MENU_WIDTH), menuHeight - 78, LIGHT_BROWN);
        menuBoard.keep(empty);
    }
    else menuBoard.putBack(empty);
    for (int i = 0; i < count; i++) {
        const int y = MENU_TOP + i * MENU_ROW, textTop = y + (MENU_ROW - int(LARGE.height)) / 2;
        const auto text = [&](const char *words, int x) {
            if (i == chosen) menuBoard.outlined(LARGE, words, x, textTop, YELLOW);
            else menuBoard.write(LARGE, words, x, textTop, BROWN);
        };
        if (i == chosen) {
            menuBoard.sheet(34, y + 1, MENU_WIDTH - 68, MENU_ROW - 2, SIGN, 7, false);
            const char left[2] = { char(ARROW_LEFT), 0 }, right[2] = { char(ARROW_RIGHT), 0 };
            text(left, VALUES - 20);
            text(right, VALUES_END + 20 - widthOf(LARGE, right));
        }
        text(lines[i].name, NAMES);
        if (lines[i].value) text(lines[i].value, middle(LARGE, lines[i].value, VALUES, VALUES_END));
        else
            for (int k = 0; k < lines[i].most; k++) {
                const int step = (VALUES_END - VALUES - 40) / lines[i].most, x = VALUES + 23 + k * step;
                const bool on = k < lines[i].level;
                if (i == chosen) menuBoard.fill(x - 2, y + 15, step - 2, MENU_ROW - 30, 7, OUTLINE);
                menuBoard.fill(x, y + 17, step - 6, MENU_ROW - 34, 5, i == chosen ? on ? YELLOW : SIGN.edge : on ? BROWN : FADED);
            }
    }
    menuBoard.finish();
    menuShown = true;
}
void hideMenu() { menuShown = false; }
static void drawMenu(bool onTv, float width, float height, float unit, bool again = false) {
    // On the TV at the bottom of the game's picture, which shows how another choice looks. Drawn again over itself, its shadow
    // would get darker, so the edge is left out then
    const float scale = onTv ? 1 : std::min(width * 0.75f / MENU_WIDTH, height * 0.9f / menuHeight);
    const float w = MENU_WIDTH * scale, h = menuHeight * scale;
    const float x = onTv ? gamePlace.x + (gamePlace.w - w) / 2 : (width - w) / 2, y = onTv ? height - h - 20 : (height - h) / 2;
    menuBoard.draw(x, y, MENU_WIDTH, menuHeight, scale, unit, again ? MENU_EDGE : 0);
}

bool menuIsShown() { return menuShown; }
void drawMenuInto(int width, int height) {
    const float scale = std::min(width * 0.97f / MENU_WIDTH, height * 0.97f / menuHeight);
    menuBoard.draw((width - MENU_WIDTH * scale) / 2, (height - menuHeight * scale) / 2, MENU_WIDTH, menuHeight, scale, 1);
}

// --- Showing it all ---

static OSTime lastSent = 0; // For tests

static uint32_t screensWaiting() { // That were sent, but aren't shown yet
    if (test.chipTakes && OSGetTime() - lastSent < (OSTime)OSMillisecondsToTicks(test.chipTakes)) return 2;
    uint32_t sent, shown;
    OSTime lastShown, lastSync;
    GX2GetSwapStatus(&sent, &shown, &lastShown, &lastSync);
    return sent - shown;
}

bool roomOnScreens() { return screensWaiting() < 2; }

static void waitForRoom() {
    // Of the three buffers one shows and one may be next, so there's room unless both others wait
    const OSTime from = OSGetTime();
    for (int tries = 0; tries < 10 && int(screensWaiting()) >= 2; tries++) GX2WaitForVsync();
    drawStats.waitMicroseconds += OSTicksToMicroseconds(OSGetTime() - from);
}

bool waitForScreens() {
    for (int tries = 0; tries < 12 && int(screensWaiting()) > 0; tries++) GX2WaitForVsync();
    return int(screensWaiting()) <= 0;
}

static void finishScreens() {
    // As WHBGfxFinishRender does, but without waiting until everything is drawn. The vertex buffers have their own time stamps
    GX2SwapScanBuffers();
    GX2Flush();
    lastSent = OSGetTime();
}

static int nextPad() {
    // With two GamePads each can show 30 pictures a second at most, and one that gets more makes everything wait. So they take turns, also while the
    // second isn't there, and then that gets only one now and then, to have something when it connects. Never both at once if pictures take
    // long: they'd go on taking long because of that. Returns -1 for neither
    static int turn = 1, left = 0;
    if (!twoPads) return 0;
    turn ^= 1;
    if (!turn || secondPadThere) return turn;
    if (left-- > 0) return -1;
    left = 30;
    return 1;
}

static void sendPad(int pad) { // They share a picture to draw in, as the chip copies it before it draws the next
    GX2CopyColorBufferToScanBuffer(WHBGfxGetDRCColourBuffer(), !twoPads ? GX2_SCAN_TARGET_DRC : pad ? GX2_SCAN_TARGET_DRC1 : GX2_SCAN_TARGET_DRC0);
}

static void drawPadWhole(int pad, float width, float height, const PartOf &game) {
    drawPad(pad, width, height, game);
    const bool alone = !pad && gamepadIsFirst && gamepadShowsGame; // Then nobody may be looking at the TV
    if (alone && showSpeed) drawSpeed(1, true);
    if (menuShown) drawMenu(false, width, height, 1);
    else if (alone) drawMessage(1, width, height);
}

void showOnScreens(const PartOf &game) {
    waitForRoom();
    WHBGfxBeginRenderTV();
    WHBGfxClearColor(0, 0, 0, 1);
    const float unit = WHBGfxGetTVColourBuffer()->surface.height / TV_HEIGHT;
    if (gbaPorts) arrange();
    growOnPad();
    gbaFirst = gamepadIsFirst ? 0 : -1;
    countShown();
    drawAt(game, gamePlace, unit, true);
    if (gbaPorts)
        for (int i = 0; i < 4; i++)
            if (gbaPlaces[i].w) drawGba(i, gbaPlaces[i], unit);
    if (showSpeed) drawSpeed(unit);
    if (menuShown) drawMenu(true, TV_WIDTH, TV_HEIGHT, unit);
    else drawMessage(unit);
    if (padOnTv) drawPadWhole(padOnTv - 1, 854, 480, game);
    WHBGfxFinishRenderTV();

    if (const int pad = nextPad(); pad >= 0) {
        WHBGfxBeginRenderDRC();
        WHBGfxClearColor(0, 0, 0, 1);
        const GX2Surface &to = WHBGfxGetDRCColourBuffer()->surface;
        drawPadWhole(pad, to.width, to.height, game);
        sendPad(pad);
    }
    finishScreens();
    GX2SetTVEnable(TRUE);
    GX2SetDRCEnable(TRUE);
}

void refreshGbas() {
    // For steps whose picture is skipped: show the GBA screens in use anyway, over the last picture. Only if nothing waits for it
    static uint32_t *last[4];
    bool any = false;
    for (int i = 0; i < 4; i++) any |= gbaPorts && (onTv(i) || (!i && gbaOnPad(0) == 1) || (i == secondPadPlayer && gbaOnPad(1) == 1)) && gbaInUse(i) && gbaPicture(i) && gbaPicture(i) != last[i];
    if (!any || screensWaiting() || !beginExtraPicture()) return;
    WHBGfxBeginRenderTV();
    const float unit = WHBGfxGetTVColourBuffer()->surface.height / TV_HEIGHT;
    for (int i = 0; i < 4; i++) {
        if (!gbaInUse(i)) continue;
        last[i] = gbaPicture(i);
        if (gbaPlaces[i].w && onTv(i)) drawGba(i, gbaPlaces[i], unit);
    }
    WHBGfxFinishRenderTV();
    const int pad = nextPad(), player = pad < 0 ? -1 : playerOnPad(pad);
    const bool draws = player >= 0 && gbaInUse(player) && gbaOnPad(pad) == 1; // While it grows, the game is behind it, which isn't here
    if (draws || !twoPads) { // With two, the last picture may be the other's
        WHBGfxBeginRenderDRC();
        if (twoPads) WHBGfxClearColor(0, 0, 0, 1);
        const GX2Surface &to = WHBGfxGetDRCColourBuffer()->surface;
        if (draws) drawPad(pad, to.width, to.height, {});
        sendPad(pad);
    }
    finishScreens();
    gbaRefreshes++;
    endPicture();
}

void refreshMenu() {
    if (screensWaiting() || !beginExtraPicture()) return;
    drawSmallAgain();
    WHBGfxBeginRenderTV();
    drawMenu(true, TV_WIDTH, TV_HEIGHT, WHBGfxGetTVColourBuffer()->surface.height / TV_HEIGHT, true);
    WHBGfxFinishRenderTV();
    if (const int pad = nextPad(); pad >= 0) { // Two have the same picture behind it for as long as it's open
        WHBGfxBeginRenderDRC();
        const GX2Surface &to = WHBGfxGetDRCColourBuffer()->surface;
        drawMenu(false, to.width, to.height, 1, true);
        sendPad(pad);
    }
    finishScreens();
    endPicture();
    smallIsSent();
}
