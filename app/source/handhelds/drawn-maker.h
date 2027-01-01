// Turns the commands of one of the game's pictures into what a 3DS needs to draw it (drawn.h). Nothing here needs a console
#pragma once
#include <array>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include "../graphics/hash.h"
#include "../../../handheld/tv.h"
#include "../../../handheld/drawn-texture.h"
#include "mixing.h"

class DrawnMaker {
public:
    enum Made { NOT, LOADING, DRAWING }; // Nothing to send, only things that it needs, or a drawing with everything that's missing yet
    enum Fate { ON_ITS_WAY, ARRIVED, LOST };
    const char *trouble = nullptr; // Why a picture couldn't be drawn
    std::map<const char *, uint32_t> troubles; // How often each
    uint32_t draws = 0, bytes = 0, meshes = 0, textures = 0, squeezed = 0, loading = 0; // Of the last picture: its draws and bytes. So far: new things, and their bytes
    // The game goes on while this looks at its last picture, and may change a texture for the next one already. So what changes is kept as it was drawn,
    // or with `copy` off it's only noted that it's in the memory from then on. From the game's thread, with the number of writes so far
    void changedTo(const uint8_t *from, uint32_t size, uint32_t when, bool copy = true) {
        std::lock_guard<std::mutex> guard(changing);
        auto &all = changes[from];
        if (!all.empty() && all.back().size == size && (all.back().when == when || (unchanged && unchanged(from, size, all.back().when)))) return; // The same with other colors
        if (all.size() >= 4) changeBytes -= all[0].is ? all[0].size : 0, all.erase(all.begin());
        all.push_back({ when, size, copy ? std::make_shared<std::vector<uint8_t>>(from, from + size) : nullptr });
        changeBytes += copy ? size : 0;
        while (changeBytes > 12 << 20 || changes.size() > 1000) { // Those that didn't change for the longest time go
            auto oldest = changes.begin();
            for (auto i = changes.begin(); i != changes.end(); ++i) if (i->second.back().when < oldest->second.back().when) oldest = i;
            for (const Change &c : oldest->second) changeBytes -= c.is ? c.size : 0;
            changes.erase(oldest);
        }
    }
    bool knowsWaves = true; // The app on each 3DS does, and rows of sprites
    bool (*unchanged)(const void *from, uint32_t size, uint32_t since) = nullptr; // Whether memory wasn't written since then. May be null
    uint32_t (*writes)() = nullptr;
    uint32_t drawnAt = 0; // How many writes there were when the game was done with the picture
    uint32_t overwrites = 0; // Textures that were changed since then
    // If there's one, it's told of each draw that can't be done, and the rest is looked at too. Else it ends with the first
    void (*found)(const char *why, Gx &g, int corners) = nullptr;
    uint32_t untight = 0; // How many bytes having fewer bits saved
    uint32_t puffsLeftOut = 0; // Of a thick mist
    uint32_t shimmers = 0; // Left out: what bends the picture behind it, as heat does

    // `play` carries out the commands with this Gx. `fate` says what became of the packages before, by their numbers
    // onlyThings: no drawing yet, only what it would need. Then DRAWING says that all of that is there, or goes with one
    template <typename Play, typename Tell> Made make(Gx &g, Play play, Tell fate, Packed &to, bool onlyThings = false) {
        frame++;
        look(fate);
        trouble = nullptr;
        if (anewSent) return NOT; // Whatever came before it's forgotten there wouldn't stay
        now = this;
        states.clear(), stateBytes.clear(), body.clear(), needs.clear(), later.clear(), copied.clear();
        draws = 0, fresh = 0, spoiled = false, sprites.clear(), rowEnd = 0;
        for (Mist &m : mists) m.before.swap(m.puffs), m.puffs.clear(), m.next = 0;
        while (mists.size() > 16) mists.erase(mists.begin());
        uint32_t unsent = 0;
        for (auto &k : kept)
            if (!k->there() && frame - k->used < 4) for (size_t i = 0; i < k->sent.size(); i++) unsent += k->sent[i] ? 0 : k->sizeOf(i);
        ahead = unsent < 24000; // Enough for the next few packages is there already
        g.onDraw = [](Gx &g, int p, int f, int n, const uint8_t *d, int size) { if (now->fresh < AT_ONCE) now->draw(g, p, f, n, d, size); };
        g.onCopy = [](Gx &g) { now->copy(g); };
        g.onList = nullptr;
        g.onWhole = nullptr;
        clear = (g.bp[0x4F] & 255) << 24 | (g.bp[0x50] >> 8 & 255) << 16 | (g.bp[0x50] & 255) << 8 | (g.bp[0x4F] >> 8 & 255);
        failed = nullptr, groundOf = nullptr;
        play();
        if (failed) trouble = failed;
        // A new room has far more than goes into one package. The rest is made with the next pictures, so the first ones are on their way meanwhile:
        // all at once took a Wii U up to 0.2 s
        const bool enough = !failed && fresh >= AT_ONCE;
        if (enough) { // What it didn't get to is still in use, too
            for (auto &k : kept) if (k->used >= wholeFrame) k->used = frame;
        }
        else wholeFrame = frame;
        if (!trouble && !draws) trouble = "nothing to draw";
        if (trouble) return troubles[trouble]++, NOT;

        package.clear();
        Drawn::Out all = { package };
        if (onlyThings || enough) squeezedBody.clear();
        else drawing(fate);
        uint32_t size = HEADER + 16 + squeezedBody.size();
        std::vector<Chunk> chunks;
        for (Kept *k : needs)
            for (size_t i = 0; i < k->sent.size(); i++)
                if (k->sent[i] != THERE) chunks.push_back({ k, int(i) }), size += HEAD + k->sizeOf(i);
        // What has to be there goes with each drawing until it surely is. With much of that it's quicker to wait for it once
        const uint32_t things = size - HEADER - 16 - squeezedBody.size();
        if (onlyThings && !enough && things <= WITH_IT && !anew) return DRAWING;
        const bool whole = !onlyThings && !enough && size <= MOST && things <= WITH_IT && chunks.size() < 200;
        const auto addLater = [&](uint32_t most, bool one = false) {
            for (Kept *k : later)
                for (size_t i = 0; i < k->sent.size() && chunks.size() < 200; i++) {
                    const uint32_t more = HEAD + k->sizeOf(i);
                    if (k->sent[i] || size + more > most) continue;
                    size += more, chunks.push_back({ k, int(i) }), waited = 0;
                    if (one) return;
                }
        };
        // Where each drawing is large, as at a waterfall, nothing would ever fit and it would stay blurred. So one goes along every other time anyway
        waited++;
        if (whole) addLater(WITH_IT);
        if (whole && waited > 1) addLater(MOST, true);
        if (!whole) {
            // Too much at once: a part of it now, and nothing that's on its way already
            size = HEADER;
            std::vector<Chunk> some;
            for (const Chunk &c : chunks) {
                const uint32_t more = HEAD + c.of->sizeOf(c.part);
                if (c.of->sent[c.part] || size + more > AT_ONCE) continue;
                size += more, some.push_back(c);
            }
            if (some.empty() && !(anew && !anewSent)) return NOT; // All of it is on its way
            chunks.swap(some);
            loading++;
        }
        all.one(Drawn::FORM), all.one(whole), all.one(chunks.size()), all.one(anew);
        for (int i = 0; i < Drawn::IN_USE * 8; i += 8) {
            uint32_t used = 0;
            for (int k = 0; k < 8; k++) used |= uint32_t((i + k < Drawn::TEXTURES ? slots[i + k] : i + k < Drawn::TEXTURES + Drawn::MESHES ? meshSlots[i + k - Drawn::TEXTURES] : nullptr) != nullptr) << k;
            all.one(used);
        }
        for (const Chunk &c : chunks) {
            const Kept &k = *c.of;
            all.one((k.mesh ? Drawn::MESH_CHUNK : Drawn::TEXTURE_CHUNK) | (k.tight ? Drawn::TIGHT : 0)), all.one(k.slot), all.one(k.base), all.two(k.id), all.four(k.raw.size()), all.four(k.packed.size()), all.one(c.part);
            all.bytes(k.packed.data() + c.part * Drawn::CHUNK, k.sizeOf(c.part));
        }
        latest = whole ? newBody : 0;
        if (whole) all.four(body.size()), all.four(loose), all.four(squeezedBody.size()), all.two(newBody), all.two(baseBody), all.bytes(squeezedBody.data(), squeezedBody.size());
        if (whole) bytes = size;
        carried = chunks;
        // As a row of pieces, as if they were a picture's
        to.pieces = 0, to.quality = Drawn::DRAWN;
        for (int i = 0; i < PIECES; i++) {
            const size_t from = size_t(i) * MOST_IN_PIECE, n = package.size() > from ? std::min<size_t>(MOST_IN_PIECE, package.size() - from) : 0;
            to.sizes[i] = n;
            if (n) memcpy(to.data[i], package.data() + from, n), to.pieces |= 1u << i;
        }
        return whole ? DRAWING : LOADING;
    }
    void sent(uint32_t number) { // What make() gave last goes out under this number
        // What's already on its way keeps its number: with a newer one each time it would never count as there
        for (const Chunk &c : carried)
            if (!c.of->sent[c.part]) c.of->sent[c.part] = number;
        carried.clear();
        if (latest) bodies[latest % Drawn::BODIES].number = number;
        latest = 0;
        anewSent = anew ? number : 0;
    }
    void forget() { // The 3DS has nothing any more
        kept.clear(), byKey.clear(), byNumber.clear(), tables.clear(), byHash.clear(), carried.clear(), needs.clear();
        memset(slots, 0, sizeof(slots)), memset(meshSlots, 0, sizeof(meshSlots));
        for (Body &b : bodies) b = {};
        latest = 0, roomTaken = 0;
        anew = true, anewSent = 0;
    }
    DrawnMaker() { forget(); }

private:
    static const uint32_t THERE = ~0u, HEADER = 4 + Drawn::IN_USE, HEAD = 14, MOST = 40000, AT_ONCE = 40000, WITH_IT = 12000;
    static_assert(MOST < MOST_IN_PIECE * PIECES);
    struct Kept { // Something that a 3DS has or gets
        uint64_t hash;
        std::vector<uint8_t> raw, packed;
        std::vector<uint32_t> sent; // Of each chunk: the number of the package it went with, 0 for none, or THERE
        int slot = -1, base = 255, id = 0;
        uint64_t starts = 0, ends = 0; // A map's first and last few corners
        bool mesh = false, tight = false, soft = false; // Soft: only a small version, until the real one is there
        uint32_t used = 0, needed = 0, room = 0; // In which picture, also as one that isn't there yet, in which it's drawn, and what it takes on the 3DS
        bool there() const { return packed.empty(); }
        uint32_t sizeOf(size_t part) const { return std::min<uint32_t>(Drawn::CHUNK, packed.size() - part * Drawn::CHUNK); }
    };
    struct Chunk { Kept *of; int part; };
    struct Known { // What's at a place in the game's memory
        Kept *is;
        uint32_t looked, count;
        Kept *real, *next; // The last one that isn't soft, also if it's on its way yet, and what's for the next picture, if it was there too early
        Kept *arrived; // The last one that isn't soft and is there. What changes again and again is told as the difference to that
        std::array<uint8_t, 64> some; // A few of its bytes, to see whether only a little of it changed
    };
    struct Piece { int first, count; uint64_t hash; };
    struct Numbered { std::vector<Piece> pieces; uint32_t used = 0; }; // What's in the commands with a number, which stay as they are
    struct Tables { // What a map's corners point to
        struct { int which; uint32_t from, size; } parts[4]; // Not where they are, as that may change
        int count;
        uint64_t hash;
        uint32_t used;
    };
    std::map<uint64_t, Numbered> byNumber;
    std::map<uint64_t, Tables> tables;
    std::vector<std::unique_ptr<Kept>> kept;
    std::map<uint64_t, Known> byKey;
    std::map<uint64_t, Kept *> byHash;
    Kept *slots[Drawn::TEXTURES], *meshSlots[Drawn::MESHES];
    std::vector<Kept *> needs, later; // Later: the real ones of what's drawn with a soft one so far
    bool ahead = true; // Whether more of those are made in this picture
    Kept *inHand[4] = {}; // What texture() is about to use, so it mustn't make room for something else
    std::vector<Chunk> carried;
    std::vector<uint8_t> tighter, package, stateBytes, body, squeezedBody, drawBytes;
    std::map<uint64_t, int> states;
    std::vector<uint32_t> copied;
    struct Change { uint32_t when, size; std::shared_ptr<std::vector<uint8_t>> is; };
    std::mutex changing;
    uint32_t changeBytes = 0;
    std::map<const uint8_t *, std::vector<Change>> changes;
    bool noted(const uint8_t *from) { // Then each change of it is known, so without one it's as it was
        std::lock_guard<std::mutex> guard(changing);
        return changes.count(from);
    }
    std::shared_ptr<std::vector<uint8_t>> asIt(const uint8_t *from, uint32_t size, uint32_t &when) { // As this picture has it, if that isn't what's in the memory
        std::lock_guard<std::mutex> guard(changing);
        const auto i = changes.find(from);
        if (i == changes.end()) return nullptr;
        for (size_t k = i->second.size(); k--;) {
            const Change &c = i->second[k];
            if (int32_t(c.when - drawnAt) > 0) continue;
            if (c.size != size || !c.is || !unchanged || unchanged(from, size, c.when)) return nullptr;
            return when = c.when, c.is;
        }
        return nullptr;
    }
    std::vector<GxVertex> corners;
    GxFront::Reader readers[8];
    Mixing mixing;
    uint32_t frame = 0, clear = 0, anewSent = 0;
    int ids = 0;
    uint32_t roomTaken = 0;
    uint32_t fresh = 0, wholeFrame = 0; // Bytes that this picture added, and the last picture that was looked at to its end
    struct Body { std::vector<uint8_t> is; int id = 0; uint32_t number = 0; Drawn::Sprites sprites; } bodies[Drawn::BODIES]; // The last drawings, and the packages they went with
    int newBody = 0, baseBody = 0, latest = 0;
    uint32_t loose = 0, waited = 0; // How many pictures ago something for later went along
    bool anew = true; // It has to forget everything first
    static inline DrawnMaker *now = nullptr;

    const char *failed = nullptr;
    void fail(const char *why) { if (!trouble) trouble = why; }

    template <typename Tell> void look(Tell fate) {
        if (anewSent) {
            const Fate f = fate(anewSent);
            if (f == ARRIVED) anew = false;
            if (f != ON_ITS_WAY) anewSent = 0;
        }
        for (auto &k : kept) {
            if (k->there()) continue;
            bool all = true;
            for (uint32_t &s : k->sent) {
                if (s && s != THERE) {
                    const Fate f = fate(s);
                    if (f == ARRIVED) s = THERE;
                    else if (f == LOST) s = 0;
                }
                all &= s == THERE;
            }
            if (all) std::vector<uint8_t>().swap(k->packed);
        }
        if (frame % 64) return;
        for (size_t i = 0; i < kept.size();) // The real ones are there by now
            if (kept[i]->soft && frame - kept[i]->used > 60) remove(kept[i].get());
            else i++;
        // What wasn't used for long goes, but only from here: the 3DS keeps it until its place is needed
        for (auto i = byKey.begin(); i != byKey.end();) i = frame - i->second.looked > 2000 ? byKey.erase(i) : std::next(i);
        std::erase_if(byNumber, [&](const auto &n) { return frame - n.second.used > 200; });
        std::erase_if(tables, [&](const auto &t) { return frame - t.second.used > 2000; });
    }

    void remove(Kept *old) { // Each package says what's still in use, and the 3DS gives the rest back
        (old->mesh ? meshSlots : slots)[old->slot] = nullptr;
        roomTaken -= old->room;
        byHash.erase(old->hash);
        for (auto i = byKey.begin(); i != byKey.end();) {
            if (i->second.real == old) i->second.real = nullptr;
            if (i->second.next == old) i->second.next = nullptr;
            if (i->second.arrived == old) i->second.arrived = nullptr;
            i = i->second.is == old ? byKey.erase(i) : std::next(i);
        }
        for (auto &k : kept)
            if (k.get() == old) {
                k.swap(kept.back()), kept.pop_back();
                break;
            }
    }
    Kept *add(uint64_t hash, std::vector<uint8_t> &raw, bool mesh, const Kept *before, bool soft = false) {
        Kept **const all = mesh ? meshSlots : slots;
        const int most = mesh ? Drawn::MESHES : Drawn::TEXTURES;
        // What was used the longest ago goes. Not the last pictures', as one that's on its way may need those, nor what something under way is made from
        const auto oldest = [&](bool both) {
            Kept *is = nullptr;
            for (auto &k : kept) {
                if ((!both && k->mesh != mesh) || k.get() == before || std::find(inHand, inHand + 4, k.get()) != inHand + 4 || frame - k->used <= 8 || (is && is->used <= k->used)) continue;
                bool leans = false;
                for (auto &o : kept) leans |= !o->there() && o->mesh == k->mesh && o->base == k->slot;
                if (!leans) is = k.get();
            }
            return is;
        };
        const uint32_t takes = mesh ? (raw.size() - Drawn::MESH_HEAD) / 18 * sizeof(Drawn::Dot) + 256 : Drawn::roomFor(raw.data(), raw.size());
        while (roomTaken + takes > Drawn::MEMORY) {
            Kept *const old = oldest(true);
            if (!old) return fail("too much for its memory"), nullptr;
            remove(old);
        }
        int at = 0;
        while (at < most && all[at]) at++;
        if (at == most) {
            Kept *const old = oldest(false);
            if (!old) return fail("too many things"), nullptr;
            at = old->slot;
            remove(old);
        }
        kept.push_back(std::make_unique<Kept>());
        Kept &k = *kept.back();
        k.hash = hash, k.raw.swap(raw), k.slot = at, k.mesh = mesh, k.soft = soft, k.used = frame, k.id = ids = (ids + 1) & 0xFFFF;
        const bool helps = before && before->there();
        if (helps) k.base = before->slot;
        Squeeze::squeeze(helps ? before->raw.data() : nullptr, helps ? before->raw.size() : 0, k.raw.data(), k.raw.size(), k.packed);
        if (Squeeze::tighten(k.packed, tighter) && tighter.size() + 4 < k.packed.size() - k.packed.size() / 32) { // Else it isn't worth the 3DS's time
            const uint32_t n = k.packed.size();
            untight += n - tighter.size() - 4;
            k.packed.clear(), k.tight = true;
            Drawn::Out o = { k.packed };
            o.four(n), o.bytes(tighter.data(), tighter.size());
        }
        if (k.packed.size() > Drawn::CHUNK * 32) return kept.pop_back(), fail("something too large"), nullptr;
        k.sent.resize((k.packed.size() + Drawn::CHUNK - 1) / Drawn::CHUNK);
        squeezed += k.packed.size(), fresh += k.packed.size(), (mesh ? meshes : textures)++;
        roomTaken += k.room = takes;
        byHash[hash] = &k;
        return all[at] = &k;
    }
    Kept *use(Kept *k) {
        if (!k) return nullptr;
        if (k->needed != frame) needs.push_back(k), k->needed = frame;
        k->used = frame;
        return k;
    }

    // --- Textures ---

    // Large ones, like the map of the world, come in half their size: the 3DS shows them smaller than that anyway
    static bool halved(const GxFront::Texture &t) { return t.w > 512 || t.h > 512; }
    std::vector<uint32_t> dots;
    std::vector<uint8_t> smaller; // As the game has its 16-bit colors, in blocks of 4 by 4
    bool shrink(const Gx &g, const GxFront::Texture &t, int byX, int byY, bool quick = false, const uint8_t *from = nullptr, const uint8_t *palette = nullptr) { // Quick: of only four dots each, for what's soon replaced
        const int w = (t.w + byX - 1) / byX, h = (t.h + byY - 1) / byY, across = (w + 3) / 4, all = byX * byY;
        quick &= t.format == 8 || t.format == 9;
        if (!from) from = g.memory(t.address);
        if (!palette && quick) palette = g.memory(t.palette);
        const int blocks = (t.w + 7) / 8;
        uint32_t colors[256];
        if (quick) {
            if (!from || !palette) return false;
            for (int i = 0; i < (t.format == 8 ? 16 : 256); i++) colors[i] = GxFront::fade(palette[i * 2] << 8 | palette[i * 2 + 1], t.paletteFormat);
        }
        else {
            dots.resize(t.w * t.h);
            if (!GxFront::decode(g, t, dots.data(), t.w)) return false;
        }
        const auto dot = [&](int x, int y) {
            if (t.format == 9) return colors[from[((y / 4 * blocks) + x / 8) * 32 + y % 4 * 8 + x % 8]];
            const uint8_t two = from[((y / 8 * blocks) + x / 8) * 32 + y % 8 * 4 + x % 8 / 2];
            return colors[x & 1 ? two & 15 : two >> 4];
        };
        smaller.assign(across * ((h + 3) / 4) * 32, 0);
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint32_t sum[4] = {}, clear = 0; // Colors count as much as they're seen
                static const uint8_t PLACES[4] = { 0, 2, 1, 3 };
                for (int i = 0; i < (quick ? 4 : all); i++) {
                    const uint32_t c = quick ? dot(x * byX + PLACES[i] * byX / 4, y * byY + i * byY / 4) : dots[std::min(y * byY + i / byX, t.h - 1) * t.w + std::min(x * byX + i % byX, t.w - 1)], a = c & 255;
                    for (int k = 0; k < 3; k++) sum[k] += (c >> (24 - k * 8) & 255) * a;
                    clear += a;
                }
                for (int k = 0; k < 3 && clear; k++) sum[k] /= clear;
                const uint32_t a = clear / (quick ? 4 : all), v = a >= 240 ? 0x8000 | (sum[0] >> 3) << 10 | (sum[1] >> 3) << 5 | sum[2] >> 3 : (a >> 5) << 12 | (sum[0] >> 4) << 8 | (sum[1] >> 4) << 4 | sum[2] >> 4;
                uint8_t *const to = &smaller[(y / 4 * across + x / 4) * 32 + (y % 4 * 4 + x % 4) * 2];
                to[0] = v >> 8, to[1] = v;
            }
        dots = {};
        return true;
    }
    // A room's large textures take a second or more to send, and the 3DS can't draw without them. So first it gets each a quarter as wide and high, which
    // is about half as sharp as what it shows, and draws with those until the real ones are there. Null if it's no use
    static int softer(int size) { return size % 4 == 0 && size >= 32 ? 4 : size % 2 == 0 && size >= 16 ? 2 : 1; }
    Kept *soft(const Gx &g, const GxFront::Texture &t, int how, uint32_t order, uint64_t hash, const uint8_t *from, const uint8_t *palette) {
        const auto found = byHash.find(hash);
        if (found != byHash.end()) return found->second;
        const int half = halved(t) ? 2 : 1, w = (t.w + half - 1) / half, h = (t.h + half - 1) / half, byX = softer(w), byY = softer(h);
        if (byX * byY < 8 || (half > 1 && (t.w % 2 || t.h % 2)) || !shrink(g, t, byX * half, byY * half, true, from, palette)) return nullptr;
        std::vector<uint8_t> raw;
        Drawn::Out o = { raw };
        o.one(5), o.one(0), o.one(how), o.one(order), o.two(w / byX), o.two(h / byY), o.two(0), o.two(0);
        o.bytes(smaller.data(), smaller.size());
        fresh += t.w * t.h / 16; // It took about as long as so much of the real ones
        return add(hash, raw, false, nullptr, true);
    }
    Kept *texture(const Gx &g, int map, int swap) {
        const GxFront::Texture t = GxFront::texture(g, map);
        for (uint32_t c : copied) if (c == t.address) return fail("a copied picture"), nullptr;
        if (t.w > 1024 || t.h > 1024) return fail("a large texture"), nullptr;
        if (t.format == 10 || (t.format > 6 && t.format != 8 && t.format != 9 && t.format != 14)) return fail("another kind of texture"), nullptr;
        const uint32_t order = (g.bp[0xF6 + swap * 2] & 15) | (g.bp[0xF7 + swap * 2] & 15) << 4, size = GxFront::textureBytes(t.w, t.h, t.format);
        const uint32_t colors = t.format == 8 ? 32 : t.format == 9 ? 512 : 0;
        const uint8_t *from = g.memory(t.address), *palette = colors ? g.memory(t.palette) : nullptr;
        const uint8_t *const last = g.memory(t.address + size - 1);
        if (!from || last != from + size - 1 || (colors && (!palette || !g.memory(t.palette + colors - 1)))) return fail("a texture that isn't there"), nullptr;
        const uint32_t key[6] = { t.address, uint32_t(t.w | t.h << 16), uint32_t(t.format | t.paletteFormat << 8 | t.wrapS << 16 | t.wrapT << 20 | t.smooth << 24), t.palette, order, 0 };
        Known &k = byKey[hashOf(key, sizeof(key), 3)]; // May go when something else is added
        const bool same = k.is && !k.is->soft && (k.looked == frame || (frame - k.looked < 8 && unchanged && unchanged(from, size, k.count) && (!colors || unchanged(palette, colors, k.count))));
        if (same) return use(k.is);
        uint32_t count = writes ? writes() : 0;
        const bool newer = drawnAt && unchanged && (!unchanged(from, size, drawnAt) || (colors && !unchanged(palette, colors, drawnAt)));
        // The game goes on while this looks at its last picture, and may have changed the texture for the next one already: a gate that opened showed
        // wrong tiles for a moment. So it's taken as it was drawn, if that's known
        const auto dotsThen = asIt(from, size, count), colorsThen = colors ? asIt(palette, colors, count) : nullptr;
        const bool late = newer && ((!dotsThen && !unchanged(from, size, drawnAt)) || (colors && !colorsThen && !unchanged(palette, colors, drawnAt)));
        const bool known = noted(from) || (colors && noted(palette));
        if (dotsThen) from = dotsThen->data();
        if (colorsThen) palette = colorsThen->data();
        overwrites += newer;
        // Only what makes it what it is, so the same at another place isn't sent twice
        const uint32_t about[4] = { key[1], key[2], order, 1 };
        uint64_t hash = hashAll(from, size, hashOf(about, sizeof(about), 5));
        if (colors) hash = hashOf(palette, colors, hash);
        // If not, this picture gets what was there before, and what's there now is kept for the next
        Kept *then = nullptr;
        if (late) {
            if (k.next && frame - k.looked <= 4 && !known) then = k.next;
            else if (k.is && !k.is->soft && frame - k.looked <= 60) then = k.is;
        }
        const auto found = byHash.find(hash);
        Kept *is = found == byHash.end() ? nullptr : found->second;
        if (k.real && k.real->there()) k.arrived = k.real;
        Kept *const before = k.arrived ? k.arrived : k.real, *const arrived = k.arrived;
        const int how = t.wrapS | t.wrapT << 2 | t.smooth << 4;
        const uint64_t softHash = hash ^ 0x5BD1E995C6A4A793;
        const bool large = size > 4000 && !(before && before->there()); // Else most of it is what the 3DS has already
        Kept *instead = nullptr;
        // Often one tile of many changes, as water does, in a texture that's there with a dozen palettes. While the real ones are on their way the
        // soft ones that are there will do, or there would be new ones all the time and no drawing
        std::array<uint8_t, 64> some;
        int same64 = 0;
        for (uint32_t i = 0; i < 64; i++) some[i] = from[i * (size - 1) / 63], same64 += some[i] == k.some[i];
        const bool alike = k.is && frame - k.looked < 60 && same64 >= 48;
        Kept *const softBefore = alike && k.is->soft ? k.is : nullptr;
        if (softBefore) some = k.some;
        const uint64_t arrivedHash = arrived ? arrived->hash : 0;
        inHand[0] = is, inHand[1] = then, inHand[2] = before, inHand[3] = softBefore;
        const auto softOne = [&] { return softBefore ? softBefore : soft(g, t, how, order, softHash, from, palette); };
        // One that moves changes again before all of it has arrived. The first has to come through, as the next ones are small with that
        Kept *const first = !is && large && !then && before && alike ? before : nullptr;
        if (!is && large && !then && (first || !ahead || fresh > WITH_IT)) instead = softOne();
        if (!is && !instead && (!then || then->there())) {
            std::vector<uint8_t> raw;
            Drawn::Out o = { raw };
            const auto head = [&](int format, int paletteFormat, int w, int h, int colors) { o.one(format), o.one(paletteFormat), o.one(how), o.one(order), o.two(w), o.two(h), o.two(colors), o.two(0); };
            if (halved(t)) {
                if (!shrink(g, t, 2, 2)) return fail("a large texture"), nullptr;
                head(5, 0, (t.w + 1) / 2, (t.h + 1) / 2, 0), o.bytes(smaller.data(), smaller.size());
            }
            else {
                head(t.format, t.paletteFormat, t.w, t.h, colors), o.bytes(palette, colors), o.bytes(from, size);
                // If it changed in between, it's what was copied that counts
                hash = hashAll(raw.data() + 12 + colors, size, hashOf(about, sizeof(about), 5));
                if (colors) hash = hashOf(raw.data() + 12, colors, hash);
            }
            const auto again = byHash.find(hash);
            is = again == byHash.end() ? add(hash, raw, false, before) : again->second;
        }
        Kept *const next = then ? is : nullptr;
        if (next) next->used = frame;
        if (then) is = then;
        if (is && !is->there() && is->packed.size() > 3000) instead = softOne();
        if (instead) {
            Kept *const real = is ? is : first;
            if (real && std::find(later.begin(), later.end(), real) == later.end()) later.push_back(real), real->used = frame;
            is = instead;
        }
        Kept *const real = !is || is->soft ? (byHash.count(hash) ? byHash[hash] : first ? first : before) : is;
        byKey[hashOf(key, sizeof(key), 3)] = { is, frame, then ? drawnAt : count, then ? is : real, next, arrived && byHash.count(arrivedHash) ? arrived : nullptr, some }; // The entry may have gone meanwhile
        return use(is);
    }

    // --- Draws ---

    void copy(Gx &g) {
        if (g.bp[0x52] & 0x4000) return; // To the TV
        copied.push_back((g.bp[0x4B] & 0xFFFFFF) << 5);
    }
    int over(const Gx &g, int count) { // How much of 255 a copy of the picture adds to it. -1 if it's something else
        if ((g.bp[0] >> 10 & 15) || (g.bp[0] >> 16 & 7) || !(g.bp[0x28] & 64) || (g.bp[0xC0] & 0xFFFFFF) != 0x08F8CF || (g.bp[0xC1] & 0xFFFFFF) != 0x08F0F0) return -1;
        const uint32_t from = GxFront::texture(g, g.bp[0x28] & 7).address, blend = g.bp[0x41];
        bool there = false;
        for (uint32_t c : copied) there |= c == from;
        if (!there || (blend & 0x80B) != 9 || (blend >> 5 & 7) != 1 || (blend >> 8 & 7) != 4 || (g.bp[0x40] & 15) == 1) return -1;
        for (int i = 0; i < count; i++) {
            const float *p = corners[i].pos, *t = corners[i].tex[g.bp[0x28] >> 3 & 7];
            if (fabsf(t[0] - (p[0] + 1) / 2) > 0.01f || fabsf(t[1] - (1 - p[1]) / 2) > 0.01f) return -1; // At another place
        }
        return std::min(255, std::max(0, int(g.colors[1][3])));
    }
    struct Units { int count = 0, maps[3], coords[3], swaps[3], of[16] = {}; float sizes[3][2]; };
    bool findUnits(const Gx &g, Units &u) {
        const int stages = (g.bp[0] >> 10 & 15) + 1;
        uint32_t used = ~0u;
        if (stages > 1) { // Which ones matter, with any place for them
            Drawn::State some;
            if (!mixing.make(g, nullptr, some)) return fail(mixing.trouble), false;
            used = mixing.used;
        }
        return findUnits(g, u, stages, used);
    }
    bool findUnits(const Gx &g, Units &u, int stages, uint32_t used) {
        static float all[GxShader::UNIFORMS][4];
        GxShader::uniforms(g, all);
        for (int s = 0; s < stages; s++) {
            const uint32_t order = g.bp[0x28 + s / 2] >> (s & 1 ? 12 : 0) & 0x3FF;
            if (!(order & 64) || !(used >> s & 1)) continue;
            const int map = order & 7, coord = order >> 3 & 7, swap = g.bp[0xC1 + s * 2] >> 2 & 3;
            int i = 0;
            while (i < u.count && (u.maps[i] != map || u.coords[i] != coord || u.swaps[i] != swap)) i++;
            if (i == 3) return fail("more than three textures"), false;
            if (i == u.count) u.maps[i] = map, u.coords[i] = coord, u.swaps[i] = swap, u.sizes[i][0] = all[GxShader::SCALES + s][0], u.sizes[i][1] = all[GxShader::SCALES + s][1], u.count++;
            u.of[s] = i;
        }
        return true;
    }
    void draw(Gx &g, int primitive, int f, int count, const uint8_t *data, int size) {
        if (found && trouble) trouble = nullptr;
        struct Say { // After this draw, whichever way it ends
            DrawnMaker &m;
            Gx &g;
            int count;
            ~Say() {
                if (m.found && m.trouble) m.found(m.trouble, g, count), m.failed = m.trouble;
            }
        } say = { *this, g, count };
        if (trouble) return;
        if ((g.bp[0xF5] >> 2 & 3)) { // Its depth comes from a texture. The game begins with one that clears it, which the 3DS does itself
            if (draws) fail("depth from a texture");
            return;
        }
        if (g.bp[0xF1] >> 21 & 7) return fail("fog");
        if ((g.bp[0] >> 14 & 3) == 3) return; // Nothing of it is seen
        if (primitive > 4) return fail("lines or points");
        const uint32_t *const vp = g.xf + 0x101A;
        const auto R = GxFront::real;
        const float halfW = Drawn::WIDTH / 2, halfH = Drawn::HEIGHT / 2, offX = (g.bp[0x59] & 0x3FF) * 2, offY = (g.bp[0x59] >> 10 & 0x3FF) * 2;
        const float view[6] = { R(vp[0]) / halfW, (R(vp[3]) - offX) / halfW - 1, R(vp[1]) / halfH, (R(vp[4]) - offY) / halfH - 1, R(vp[2]) / 16777216, R(vp[5]) / 16777216 - 1 };
        GxFront::Reader &r = GxFront::Reader::of(g, f, size, view, readers);
        // The maps hang on a net of points that the game writes anew for each picture. Mostly it's flat, so that's what the 3DS gets, and what moves it apart
        struct Back { // The reader is used again, and has to read the game's own then
            GxFront::Reader &r;
            const uint8_t *corners = r.pos.array, *colors = r.color[0].array;
            ~Back() { r.pos.array = corners, r.color[0].array = colors; }
        } back = { r };
        onNet = false;
        const bool bent = !r.general && !r.each && bends(r);
        const bool large = g.stable || count >= 256 || onNet; // All on the net goes the same way, or what lies on each other would come apart in a wave
        if (trouble || failed) return;
        const uint32_t tl = g.bp[0x20], br = g.bp[0x21];
        const int window[4] = { std::max(0, int(tl >> 12 & 0x7FF) - int(offX)), std::max(0, int(tl & 0x7FF) - int(offY)), std::min(Drawn::WIDTH, int(br >> 12 & 0x7FF) - int(offX) + 1),
            std::min(Drawn::HEIGHT, int(br & 0x7FF) - int(offY) + 1) };
        if (window[0] >= window[2] || window[1] >= window[3]) return;
        const bool cut = window[0] || window[1] || window[2] < Drawn::WIDTH || window[3] < Drawn::HEIGHT;

        if (!large || r.general || r.each) {
            if (count > 2048) return fail("a large shape that changes");
            if (int(corners.size()) < count) corners.resize(count);
            int beyond = 15;
            for (int i = 0; i < count; i++) {
                GxVertex &c = corners[i];
                const uint8_t *const p = data + i * size;
                const int b = r.position(p, c);
                r.rest(p, c);
                const float w = c.pos[3];
                beyond &= r.general ? (c.pos[0] < -w) | (c.pos[0] > w) << 1 | (c.pos[1] < -w) << 2 | (c.pos[1] > w) << 3 : b;
                if (fabsf(w - 1) > 1e-3f) return fail("a shape in perspective");
            }
            if (beyond) return;
        }
        int thin = 1;
        if (!large && primitive < 2 && count == 4 && !cut && !(thin = puff(g))) return void(puffsLeftOut++);
        Mixing::Layer layer[4];
        int layers = 0;
        if (g.bp[0x10] & 0xFFFFFF && g.bp[0] >> 16 & 7 && g.bp[0x28] & 64) {
            // Heat bends the picture behind it, which a 3DS can't do here. It's drawn over that, so nothing else is missing without it
            const uint32_t from = GxFront::texture(g, g.bp[0x28] & 7).address;
            for (uint32_t c : copied)
                if (c == from && g.bp[0x41] & 1 && !(layers = large ? 0 : mixing.tints(g, layer))) return void(shimmers++);
        }
        // The picture once more over itself, as in the desert, only makes it brighter: a 3DS can do that without a copy
        const int brighter = large || layers ? -1 : over(g, count);
        if (!brighter) return;
        if (!layers && !large && brighter <= 0) layers = mixing.layers(g, layer);
        Units units;
        if (!layers && brighter < 0 && !findUnits(g, units)) return;
        Kept *textures[3] = {};
        float scale[3][2];
        const auto load = [&] {
            for (int i = 0; i < units.count; i++) {
                if (!(textures[i] = texture(g, units.maps[i], units.swaps[i]))) return fail("no place for a texture"), false;
                const GxFront::Texture t = GxFront::texture(g, units.maps[i]);
                // The 3DS's textures have sizes of 8, 16, 32 and so on, with the rest left empty
                const float sizes[2] = { halved(t) ? t.w / 2.0f : t.w, halved(t) ? t.h / 2.0f : t.h };
                for (int k = 0; k < 2; k++) {
                    int whole = 8;
                    while (whole < sizes[k]) whole *= 2;
                    if (whole != sizes[k] && sizes[k] >= 8 && (k ? t.wrapT : t.wrapS)) return fail("a repeated texture of an odd size"), false;
                    scale[i][k] = units.sizes[i][k] * (sizes[k] < 8 ? 1 : sizes[k] / whole);
                }
            }
            return true;
        };
        if (!layers && !load()) return;
        Drawn::State state;
        if (brighter > 0) {
            Drawn::Step &s = state.step[0];
            state = { 1, 1, 1, 1, 4, 1, 1, 0, {} }; // The picture's color times the draw's, and the picture itself
            s.sources[0] = s.sources[1] = 0xFFE, s.color = brighter * 0x1010101u;
        }
        else if (!layers && (mixing.mayTint = !large, !mixing.make(g, units.of, state))) return fail(mixing.trouble);
        const bool tinted = !layers && brighter <= 0 && mixing.tinted;
        if (tinted && thin > 1) mixing.tint[3] = std::min(255, int(mixing.tint[3] * sqrtf(thin))); // Also for those that are left out
        // It isn't seen at all
        if (tinted && !mixing.tint[3] && state.blends && state.from == 6 && (state.to == 7 || state.to == 1) && state.writes == 1) return;
        if (tinted)
            for (int i = 0; i < count; i++) for (int k = 0; k < 4; k++) corners[i].color[0][k] = mixing.tint[k] / 255.f;
        // Thin water is put together in the picture's alpha. That's no trouble unless something needs it later, and hasn't filled the picture with its own before
        if (layers && mixing.spoils) spoiled = true;
        else if (spoiled && !layers && state.blends && (state.from >= 8 || state.to >= 8)) return fail("the alpha beneath thin water");
        int number = 0; // Each kind of state once
        const auto keep = [&](const Drawn::State &state) {
            drawBytes.clear();
            Drawn::Out s = { drawBytes };
            for (uint8_t b : { state.steps, state.depth, state.writes, state.blends, state.from, state.to, state.alpha, state.limit }) s.one(b);
            for (int i = 0; i < state.steps; i++) {
                const Drawn::Step &t = state.step[i];
                for (int k = 0; k < 2; k++) s.two(t.sources[k]), s.two(t.functions[k]), s.two(t.scales[k]);
                s.four(t.operands), s.four(t.color);
            }
            const auto known = states.insert({ hashAll(drawBytes.data(), drawBytes.size(), 9), int(states.size()) });
            if (known.second) stateBytes.insert(stateBytes.end(), drawBytes.begin(), drawBytes.end());
            number = known.first->second;
        };
        if (!layers) keep(state);

        Drawn::Out o = { body };
        const auto begin = [&](int flags) {
            o.one(flags | (units.count > 0 ? Drawn::FIRST : 0) | (units.count > 1 ? Drawn::SECOND : 0) | (cut ? Drawn::WINDOW : 0)), o.two(number);
            if (units.count > 1) o.one(units.count > 2);
            for (int i = 0; i < units.count; i++) o.one(textures[i]->slot);
            if (cut) for (int w : window) o.two(w);
        };
        draws++;
        if (tinted && knowsWaves && primitive < 2 && count == 4 && units.count == 1 && !cut && !(g.bp[0] >> 14 & 3) && row(units, scale, begin, o, number, textures[0]->slot)) {
            if (!misty(g)) mists.push_back({ kindOf(g) }), puff(g);
            return;
        }
        if (large && !r.general && !r.each) {
            if (!g.stable) return mesh(g, r, primitive, f, count, data, size, units, scale, begin, o, hashAll(data, count * size, 11), bent);
            const uint32_t which[4] = { g.stable, uint32_t(uintptr_t(data)), uint32_t(count), uint32_t(size) };
            Numbered &n = byNumber[hashOf(which, sizeof(which), primitive)];
            if (n.pieces.empty()) split(n, primitive, count, data, size);
            n.used = frame;
            draws += n.pieces.size() - 1;
            for (const Piece &p : n.pieces) mesh(g, r, primitive, f, p.count, data + p.first * size, size, units, scale, begin, o, p.hash, bent);
            return;
        }
        order.clear();
        if (primitive > 1) GxFront::order(primitive, count, [&](int a, int b, int c) { order.push_back(a), order.push_back(b), order.push_back(c); });
        else for (int i = 0; i < (count & ~3); i++) order.push_back(i);
        if (const int sides = g.bp[0] >> 14 & 3) { // One side isn't seen
            const int each = primitive > 1 ? 3 : 4;
            size_t to = 0;
            for (size_t i = 0; i + each <= order.size(); i += each) {
                const float *a = corners[order[i]].pos, *b = corners[order[i + 1]].pos, *c = corners[order[i + 2]].pos;
                const float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
                if (sides == 1 ? area > 0 : area < 0) continue;
                for (int k = 0; k < each; k++) order[to++] = order[i + k];
            }
            order.resize(to);
        }
        if (!layers) return small(units, scale, primitive > 1, begin, o);
        draws += layers - 1;
        for (int i = 0; i < layers && !trouble; i++) {
            units = {};
            if (!findUnits(g, units, 5, layer[i].stages) || !load()) return;
            keep(layer[i].state);
            small(units, scale, primitive > 1, begin, o);
        }
    }
    // A waterfall's mist is over 800 puffs, more than a 3DS and the wireless manage 60 times a second. Of a kind that's there that often, only some are
    // drawn. That's decided when one appears and stays so until it's gone, so nothing flickers
    struct Puff { float x, y; int thin; }; // One stands for so many. 0: it's left out
    struct Mist { std::array<uint32_t, 6> kind; std::vector<Puff> puffs, before; int next = 0, born = 0; };
    std::vector<Mist> mists;
    static std::array<uint32_t, 6> kindOf(const Gx &g) { return { GxFront::texture(g, g.bp[0x28] & 7).address, g.bp[0x28], g.bp[0x40], g.bp[0x41], g.bp[0xC0], g.bp[0xC1] }; }
    Mist *misty(const Gx &g) {
        const auto kind = kindOf(g);
        for (Mist &m : mists) if (m.kind == kind) return &m;
        return nullptr;
    }
    int puff(const Gx &g) {
        static const int MANY = 80, MOST_THIN = 5, REACH = 24;
        Mist *const m = misty(g);
        if (!m) return 1;
        const float x = (corners[0].pos[0] + corners[2].pos[0]) / 2, y = (corners[0].pos[1] + corners[2].pos[1]) / 2;
        int best = -1;
        float least = 0.08f; // Else it's another one
        const auto look = [&](int k) {
            if (k < 0 || k >= int(m->before.size())) return;
            const float o = fabsf(m->before[k].x - x) + fabsf(m->before[k].y - y);
            if (o < least) least = o, best = k;
        };
        look(m->next);
        for (int k = 1; k <= REACH && least > 0.01f; k++) look(m->next + k), look(m->next - k);
        int thin;
        if (best >= 0) thin = m->before[best].thin, m->next = best + 1;
        else {
            thin = std::min(MOST_THIN, 1 + int(std::max(m->before.size(), m->puffs.size())) / MANY);
            if (m->born++ % thin) thin = 0;
        }
        m->puffs.push_back({ x, y, thin });
        return thin;
    }
    // One more of the same kind in a row (drawn-rows.h). False if it's of another shape
    template <typename Begin> bool row(const Units &units, const float (*scale)[2], Begin begin, Drawn::Out &o, int number, int slot) {
        if (sprites.size() >= Drawn::MOST_SPRITES) return false;
        int at[4][2], places[4][2];
        for (int i = 0; i < 4; i++) {
            const GxVertex &c = corners[i];
            const float *const t = c.tex[units.coords[0]];
            if (fabsf(c.pos[0]) >= 7.9f || fabsf(c.pos[1]) >= 7.9f || fabsf(t[2] - 1) > 1e-3f || fabsf(c.pos[2] - corners[0].pos[2]) > 1e-6f) return false;
            const float uv[2] = { t[0] * scale[0][0], 1 - t[1] * scale[0][1] };
            for (int k = 0; k < 2; k++) {
                if (fabsf(uv[k]) >= 7.99f) return false;
                at[i][k] = lrintf(uv[k] * 4096), places[i][k] = lrintf(c.pos[k] * Drawn::Sprite::FINE);
            }
        }
        for (int k = 0; k < 2; k++) if (abs(places[0][k] + places[2][k] - places[1][k] - places[3][k]) > 1) return false;
        const float depth = std::min(65535.f, std::max(0.f, (corners[0].pos[2] + 1) * 65536));
        const int *const p = places[0];
        const Drawn::Sprite s = { { p[0], p[1], places[1][0] - p[0], places[1][1] - p[1], places[2][0] - p[0], places[2][1] - p[1], int(depth), mixing.tint[3] } };
        const int kind[13] = { number, slot, at[0][0], at[0][1], at[1][0], at[1][1], at[2][0], at[2][1], at[3][0], at[3][1], mixing.tint[0], mixing.tint[1], mixing.tint[2] };
        if (rowEnd && rowEnd == body.size() && !memcmp(kind, rowKind, sizeof(kind))) {
            sprites.push_back(s), rowCount++, draws--;
            body[rowEnd - 2] = rowCount >> 8, body[rowEnd - 1] = rowCount;
            return true;
        }
        memcpy(rowKind, kind, sizeof(kind));
        begin(Drawn::ROW);
        for (const auto &t : at) o.two(t[0]), o.two(t[1]);
        for (int k = 0; k < 3; k++) o.one(mixing.tint[k]);
        o.two(rowCount = 1);
        rowEnd = body.size(), sprites.push_back(s);
        return true;
    }
    Drawn::Sprites sprites; // All of the picture's rows
    int rowKind[13], rowCount = 0;
    size_t rowEnd = 0; // Where the last row's end is in body. Another draw after it makes that longer
    std::vector<uint16_t> order;

    template <typename Begin> void small(const Units &units, const float (*scale)[2], bool triangles, Begin begin, Drawn::Out &o) {
        const int n = order.size();
        if (!n) return void(draws--);
        const auto at = [&](int i) -> const GxVertex & { return corners[order[i]]; };
        bool wide = false, oneColor = true, oneDepth = true;
        coords.resize(n * 6);
        const auto byteOf = [](float c) { return uint32_t(std::min(255.f, std::max(0.f, c * 255 + 0.5f))); };
        const auto colorOf = [&](int i) { const float *c = at(i).color[0]; return byteOf(c[0]) << 24 | byteOf(c[1]) << 16 | byteOf(c[2]) << 8 | byteOf(c[3]); };
        const auto depthOf = [&](int i) { return uint32_t(std::min(16777215.f, std::max(0.f, (at(i).pos[2] + 1) * 16777216))); };
        const uint32_t color = colorOf(0), depth = depthOf(0);
        for (int i = 0; i < n; i++) {
            const GxVertex &c = at(i);
            wide |= fabsf(c.pos[0]) >= 3.99f || fabsf(c.pos[1]) >= 3.99f;
            oneColor &= colorOf(i) == color, oneDepth &= depthOf(i) == depth;
            for (int k = 0; k < units.count; k++) {
                const float *t = c.tex[units.coords[k]];
                if (fabsf(t[2] - 1) > 1e-3f) return fail("a texture in perspective");
                // The 3DS counts from a texture's lower edge
                coords[k * n * 2 + i * 2] = t[0] * scale[k][0], coords[k * n * 2 + i * 2 + 1] = 1 - t[1] * scale[k][1];
            }
        }
        for (int i = 0; i < units.count * n * 2 && !wide; i++) wide = fabsf(coords[i]) >= 7.99f;
        begin((triangles ? Drawn::TRIANGLES : 0) | (oneColor ? Drawn::ONE_COLOR : 0) | (oneDepth ? Drawn::ONE_DEPTH : 0) | (wide ? Drawn::WIDE : 0));
        o.two(n);
        const auto pairs = [&](auto number, float by) { // As the difference to the first of the same shape, and that to the first of the one before: most only move together
            int first[2] = {};
            for (int i = 0; i < n; i++)
                for (int k = 0; k < 2; k++) {
                    if (wide) {
                        o.real(number(i, k));
                        continue;
                    }
                    const int v = lrintf(number(i, k) * by);
                    o.two(uint16_t(v - first[k]));
                    if (i % (triangles ? 3 : 4) == 0) first[k] = v;
                }
        };
        pairs([&](int i, int k) { return at(i).pos[k]; }, 8192);
        for (int i = 0; i < (oneDepth ? 1 : n); i++) o.one(depthOf(i) >> 16), o.two(depthOf(i));
        for (int u = 0; u < units.count; u++) pairs([&](int i, int k) { return coords[(u * n + i) * 2 + k]; }, 4096);
        for (int i = 0; i < (oneColor ? 1 : n); i++) o.four(colorOf(i));
    }
    std::vector<float> coords;
    Squeeze::Room squeezeRoom;

    // Large shapes that stay the same for long, like the ground, are kept on the 3DS as the game has them. Then only their place is sent
    // Cutting grass gives all of the ground a new number, but nearly all of it is as before. So it's in pieces, each known by what's in it, and only the one
    // with the grass is made and sent again. They end where the corners themselves say so: if some are gone, the other pieces are still the same
    void split(Numbered &n, int primitive, int count, const uint8_t *data, int size) {
        static const int LEAST = 768 * 4;
        int first = 0;
        const auto end = [&](int at) { n.pieces.push_back({ first, at - first, hashAll(data + first * size, (at - first) * size, 11) }), first = at; };
        if (primitive < 2)
            for (int i = LEAST; i + LEAST / 2 < count; i += 4)
                if (i - first >= LEAST && hashAll(data + i * size, size * 4, 5) * 0x9E3779B97F4A7C15 >> 56 == 0) end(i);
        end(count);
    }
    template <typename Begin> void mesh(const Gx &g, GxFront::Reader &r, int primitive, int f, int count, const uint8_t *data, int size, const Units &units, const float (*scale)[2], Begin begin, Drawn::Out &o, uint64_t content, bool bent) {
        if (r.m[3][0] || r.m[3][1] || r.m[3][2] || r.m[3][3] != 1) return fail("a map in perspective");
        for (int i = 0; i < units.count; i++) {
            const int k = units.coords[i];
            if (k >= r.coords) return fail("a map without coordinates");
            const auto &c = r.out[k];
            if (c.input < 0 || (!c.copy && !c.flat)) return fail("a map with other coordinates");
        }
        if (units.count > 2) return fail("a map with three textures");
        const bool colored = r.vertexColor[0], clearer = r.vertexAlpha[0];
        uint32_t about[16] = { uint32_t(primitive | f << 4 | colored << 8 | clearer << 9 | units.count << 10), uint32_t(count), uint32_t(g.vcd >> 32), uint32_t(g.vcd), g.vat[f][0], g.vat[f][1], g.vat[f][2] };
        for (int i = 0; i < units.count; i++) about[7 + i] = r.out[units.coords[i]].input;
        for (int i = 0; i < 6; i++) about[9 + i] = g.base[i < 1 ? 0 : i + 1];
        const uint64_t key = hashOf(about, sizeof(about), content);
        Known &k = byKey[key];
        Kept *is = k.is;
        // What it points to may have changed, so that's looked at now and then
        Tables &t = tables[key];
        t.used = frame;
        if (is && frame - k.looked >= 40 && t.hash == hashTables(t, r)) k.looked = frame - (uint32_t(key) & 7);
        if (!is || frame - k.looked >= 40) {
            std::vector<uint8_t> raw;
            findTables(t, r, units, count, data, size);
            if (!meshBytes(r, primitive, count, data, size, units, colored, clearer, raw)) return fail("a map that's too large");
            const uint64_t hash = hashAll(raw.data(), raw.size(), 13);
            const auto found = byHash.find(hash);
            const int few = std::min(count, 8);
            const uint64_t starts = hashOf(data, few * size, 1), ends = hashOf(data + (count - few) * size, few * size, 2);
            const Kept *before = is ? is : lastMesh(raw.size(), starts, ends);
            is = found == byHash.end() ? add(hash, raw, true, before) : found->second;
            if (is) is->starts = starts, is->ends = ends;
            byKey[key] = { is, frame - (uint32_t(key) & 7) };
            if (!is) return;
        }
        use(is);
        begin(Drawn::MESH | (bent ? Drawn::BENT : 0));
        o.one(is->slot);
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) o.real(r.m[i][j]);
        for (int i = 0; i < 2; i++) {
            float m[2][7] = {};
            if (i < units.count) {
                const auto &c = r.out[units.coords[i]];
                for (int row = 0; row < 2; row++) {
                    float from[4] = {};
                    if (c.copy) from[row] = 1;
                    else memcpy(from, c.m[row], sizeof(from));
                    const float by = row ? -scale[i][1] : scale[i][0];
                    // From a position there are three numbers and one more, else two and one more
                    if (c.input) m[row][0] = from[0] * by, m[row][1] = from[1] * by;
                    else m[row][3] = from[0] * by, m[row][4] = from[1] * by, m[row][5] = from[2] * by;
                    m[row][2] = (from[3] + (c.input ? from[2] : 0)) * by + row;
                }
            }
            for (auto &row : m) for (float v : row) o.real(v);
        }
        for (int i = 0; i < 4; i++) o.real((i < 3 ? colored : clearer) ? 1 : r.fixed[0][i]);
    }
    // Whether this draw's ground isn't flat. The reader gets a flat one for all that hangs on the net, and `ground` how it really is
    bool bends(GxFront::Reader &r) {
        static const uint32_t CORNERS = Drawn::Ground::POINTS * 12, COLORS = Drawn::Ground::POINTS * 4;
        const uint8_t *const from = r.pos.array, *const light = r.color[0].array;
        if (r.pos.mode < 2 || r.color[0].mode < 2 || !from || !light || r.pos.stride != 12 || r.color[0].stride != 4) return false;
        std::shared_ptr<std::vector<uint8_t>> places, colors; // As maps.cpp told, with nothing for a flat one
        if (!told(from, CORNERS, places) || !told(light, COLORS, colors)) return false;
        static std::vector<uint8_t> flat, grey;
        if (flat.empty()) {
            Drawn::Out o = { flat };
            for (int i = 0; i < Drawn::Ground::POINTS; i++) o.real(i % Drawn::Ground::ACROSS * 8), o.real(i / Drawn::Ground::ACROSS * 8), o.real(0);
            grey.assign(COLORS, 128);
        }
        r.pos.array = flat.data(), r.color[0].array = grey.data(), onNet = true;
        if (!places || !colors) return false;
        if (groundOf == from) return ground.wide;
        if (groundOf) return fail("two waves"), false;
        groundOf = from;
        ground.clear();
        int least[2] = { 999, 999 }, most[2] = { -1, -1 };
        for (int i = 0; i < Drawn::Ground::POINTS; i++) {
            const uint8_t *const p = places->data() + i * 12;
            const int across = i % Drawn::Ground::ACROSS, down = i / Drawn::Ground::ACROSS;
            bool moved = false;
            for (int k = 0; k < 3; k++) {
                const float d = (GxFront::real(Gx::get(p + k * 4, 4)) - (k == 0 ? across * 8 : k == 1 ? down * 8 : 0)) * 8;
                if (!(fabsf(d) < 2000)) return ground.clear(), fail("a very high wave"), false;
                const int v = lrintf(d);
                ground.moved[k][i] = v, ground.most[k] = std::max(ground.most[k], abs(v)), moved |= v != 0;
            }
            ground.light[i] = (*colors)[i * 4] - 128, moved |= ground.light[i] != 0;
            if (moved) least[0] = std::min(least[0], across), most[0] = std::max(most[0], across), least[1] = std::min(least[1], down), most[1] = std::max(most[1], down);
        }
        if (most[0] >= 0) ground.left = least[0], ground.top = least[1], ground.wide = most[0] - least[0] + 1, ground.high = most[1] - least[1] + 1;
        if (ground.wide && !knowsWaves) return fail("a wave, for an older app on the 3DS"), false;
        return ground.wide;
    }
    bool told(const uint8_t *from, uint32_t size, std::shared_ptr<std::vector<uint8_t>> &is) {
        std::lock_guard<std::mutex> guard(changing);
        const auto i = changes.find(from);
        if (i == changes.end() || i->second.back().size != size) return false;
        for (size_t k = i->second.size(); k--;)
            if (int32_t(i->second[k].when - drawnAt) <= 0) return is = i->second[k].is, true;
        return true;
    }
    Drawn::Ground ground;
    bool spoiled = false; // This picture has thin water in it (Mixing::layers)
    bool onNet = false; // This draw's map is on it
    const uint8_t *groundOf = nullptr; // In this picture
    // The parts of the game's tables that a map's corners point to
    static void findTables(Tables &t, const GxFront::Reader &r, const Units &units, int count, const uint8_t *data, int size) {
        t.count = 0;
        const auto add = [&](int which) { // As tableOf has them
            const auto &in = tableOf(r, which);
            if (in.mode < 2 || !in.array) return;
            uint32_t least = ~0u, most = 0;
            for (int i = 0; i < count; i++) {
                const uint8_t *const p = data + i * size + in.offset;
                const uint32_t n = in.mode == 2 ? p[0] : p[0] << 8 | p[1];
                least = std::min(least, n), most = std::max(most, n);
            }
            t.parts[t.count++] = { which, least * in.stride, (most - least) * in.stride + in.bytes * in.parts };
        };
        add(0), add(1);
        for (int i = 0; i < units.count; i++)
            if (const int input = r.out[units.coords[i]].input) add(input + 1);
        t.hash = hashTables(t, r);
    }
    static const GxFront::Reader::Input &tableOf(const GxFront::Reader &r, int which) { return which < 1 ? r.pos : which < 2 ? r.color[0] : r.tex[which - 2]; }
    static uint64_t hashTables(const Tables &t, const GxFront::Reader &r) {
        uint64_t h = 17;
        for (int i = 0; i < t.count; i++) h = hashAll(tableOf(r, t.parts[i].which).array + t.parts[i].from, t.parts[i].size, h);
        return h;
    }
    const Kept *lastMesh(size_t size, uint64_t starts, uint64_t ends) const { // One that's most likely nearly the same
        const Kept *best = nullptr;
        const auto off = [&](const Kept *k) { return std::abs(int64_t(k->raw.size()) - int64_t(size)) + (k->starts == starts || k->ends == ends ? 0 : 1 << 24); };
        for (const Kept *k : meshSlots)
            if (k && k->there() && (!best || off(k) < off(best))) best = k;
        return best;
    }
    bool meshBytes(GxFront::Reader &r, int primitive, int count, const uint8_t *data, int size, const Units &units, bool colored, bool clearer, std::vector<uint8_t> &raw) {
        order.clear();
        const bool triangles = primitive > 1;
        if (triangles) GxFront::order(primitive, count, [&](int a, int b, int c) { order.push_back(a), order.push_back(b), order.push_back(c); });
        else for (int i = 0; i < (count & ~3); i++) order.push_back(i);
        const int n = order.size();
        if (!n || n > 40000) return false;
        std::vector<float> all(count * 7);
        std::vector<uint32_t> tints(count);
        float most[7] = {};
        for (int i = 0; i < count; i++) {
            const uint8_t *const p = data + i * size;
            float *const v = &all[i * 7];
            r.numbers(r.pos, r.find(r.pos, p), v);
            for (int k = 0; k < units.count; k++) {
                const int input = r.out[units.coords[k]].input;
                if (input && r.tex[input - 1].mode) r.numbers(r.tex[input - 1], r.find(r.tex[input - 1], p), v + 3 + k * 2);
            }
            for (int k = 0; k < 7; k++) most[k] = std::max(most[k], fabsf(v[k]));
            if (!(most[0] < 1e6f && most[1] < 1e6f && most[2] < 1e6f)) return false;
            const uint32_t c = r.color[0].mode && (colored || clearer) ? GxFront::color(r.find(r.color[0], p), r.color[0].type) : ~0u;
            tints[i] = c | (colored ? 0 : 0xFFFFFF00) | (clearer ? 0 : 255);
        }
        Drawn::Out o = { raw };
        o.one(triangles), o.one(0), o.one(n >> 16), o.two(n);
        if (onNet) for (int k = 0; k < 3; k++) most[k] = std::max(most[k], k < 2 ? 512.f : 255.f); // Room for waves
        float by[7];
        for (int k = 0; k < 7; k++) { // As fine as fits. Steps of a power of two keep even distances even, which squeezes better
            int shift = 14;
            while (shift > -14 && most[k] * ldexpf(1, shift) > 32767) shift--;
            by[k] = ldexpf(1, shift);
            o.one(shift);
        }
        const int before = triangles ? 3 : 4;
        const size_t start = raw.size();
        raw.resize(start + n * 18);
        uint8_t *p = &raw[start];
        std::vector<int> whole(count);
        for (int k = 0; k < 7; k++, p += n * 2) {
            if (!most[k]) {
                memset(p, 0, n * 2);
                continue;
            }
            for (int i = 0; i < count; i++) whole[i] = lrintf(all[i * 7 + k] * by[k]);
            for (int i = 0; i < n; i++) {
                const int v = whole[order[i]] - (i >= before ? whole[order[i - before]] : 0);
                p[i] = v >> 8, p[n + i] = v;
            }
        }
        for (int k = 0; k < 4; k++, p += n)
            for (int i = 0; i < n; i++) p[i] = (tints[order[i]] >> (24 - k * 8)) - (i >= before ? tints[order[i - before]] >> (24 - k * 8) : 0);
        return true;
    }

    template <typename Tell> void drawing(Tell fate) { // All draws of the picture as one: what's different from the newest one that's surely there
        std::vector<uint8_t> whole;
        Drawn::Out o = { whole };
        o.two(states.size()), o.two(draws), o.four(clear);
        o.bytes(stateBytes.data(), stateBytes.size());
        o.bytes(body.data(), body.size());
        if (groundOf && ground.wide) ground.write(o);
        body.swap(whole);
        newBody = newBody == 0xFFFF ? Drawn::BODIES : newBody + 1;
        const Body *base = nullptr;
        for (const Body &b : bodies) {
            const int age = newBody - b.id;
            if (b.id && b.number && age > 0 && age < Drawn::BODIES && (!base || b.id > base->id) && fate(b.number) == ARRIVED) base = &b;
        }
        baseBody = base ? base->id : 0;
        static const std::vector<uint8_t> none;
        squeezedBody.clear();
        const bool far = knowsWaves && base && base->is.size() > Squeeze::LARGE;
        Squeeze::differ(base ? base->is : none, body, squeezedBody, squeezeRoom, far);
        if (sprites.size()) {
            static const Drawn::Sprites noSprites;
            const uint32_t from = squeezedBody.size();
            Drawn::writeSprites(base ? base->sprites : noSprites, sprites, squeezedBody);
            const uint32_t rows = squeezedBody.size() - from;
            Drawn::Out{ squeezedBody }.four(rows);
        }
        loose = squeezedBody.size() | (far ? Drawn::FAR_BACK : 0) | (sprites.size() ? Drawn::WITH_ROWS : 0);
        std::vector<uint8_t> tight;
        if (Squeeze::tighten(squeezedBody, tight)) squeezedBody.swap(tight);
        Body &b = bodies[newBody % Drawn::BODIES];
        b.is = body, b.id = newBody, b.number = 0, b.sprites = sprites;
    }
};
