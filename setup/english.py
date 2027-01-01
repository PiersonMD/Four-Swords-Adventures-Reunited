#!/usr/bin/env python3
"""Navi Trackers in English: prepares what `make REGION=navi ENGLISH=1` and that app need, from the player's own Japanese disc.

    setup/english.py <Japanese ISO> <the translation's folder with DOL and tetora> <folder with game.elf> <output folder> [US or PAL ISO]...

The translation is https://gamebanana.com/mods/413831 by Venomalia, Darkshade, Stewmat and others (CC0). It writes
 - game.elf: the game's program with the translation's changes. Everything stays where it is, so what relink.py found out is still right;
 - english.bin: the changed files that Navi Trackers uses, which the app reads instead of the disc's (see disc.cpp). For each US or PAL
   ISO also english-us.bin or english-pal.bin, which have its menu's pictures with a third choice too.
These contain parts of the game, so they stay with the player.
 - english-us.json and english-pal.json: only what is different from both discs. The setup page makes the .bin file from them again.
"""
import base64, hashlib, json, pathlib, struct, sys, zlib

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from differences import differences, put_together
from elf import DATA, IN_MEMORY, RELOCATIONS, Elf

ISO_SHA1 = '520d86a7b82c45aaa26cb6dd29300ccfb671cd95'
PROGRAM = '/DOL/framework.dol'
# Corrections to the translation: file, place in it, what's there and what belongs there
CORRECTIONS = [
    ('/tetora/res/2d/record_stamp.arc', 13450, 8, 9),  # The medals' page has too little room for the 9 of "Course 9"
]
# The start of a game: "Use L to confirm" was on two lines, but the game puts the picture of the L where it goes if there's only one. A longer
# text than fits goes by, as the one before this does
MESSAGES = '/tetora/res/message/message.arc'
ON_TWO_LINES = b' to confirm\nyour starting '
WHOLE, LOW = 1, 4  # Kinds of addresses: all of it, or its lower half


def read_files(iso):
    """Every file on the disc: its path, its number in the disc's list, where it starts and its size."""
    iso.seek(0x424)
    start, size = struct.unpack('>2I', iso.read(8))
    iso.seek(start)
    table = iso.read(size)
    count, = struct.unpack_from('>I', table, 8)
    folders, files = [(count, '')], {}
    for i in range(1, count):
        name, at, length = struct.unpack_from('>3I', table, i * 12)
        while i >= folders[-1][0]:
            folders.pop()
        text = count * 12 + (name & 0xFFFFFF)
        path = folders[-1][1] + '/' + table[text:table.index(b'\0', text)].decode('shift-jis')
        if name >> 24:
            folders.append((length, path))
        else:
            files[path] = i, at, length
    return files


def translate_program(elf_path, old, new):
    """Changes the bytes of game.elf that differ between both programs."""
    if len(old) != len(new) or old[:256] != new[:256]:
        sys.exit("The translation's program has another layout")
    elf = Elf(elf_path)
    header = struct.unpack_from('>57I', old)
    parts = [(header[18 + i], header[i], header[36 + i]) for i in range(18) if header[36 + i]]  # Address, place in the file, size
    sections = [s for s in elf.sections if s.flags & IN_MEMORY and s.kind == DATA]
    result, changed = bytearray(elf.bytes), 0
    for address, start, size in parts:
        for i in range(size):
            if old[start + i] == new[start + i]:
                continue
            at = address + i
            s = next(s for s in sections if s.address <= at < s.address + s.size)
            place = s.start + at - s.address
            if result[place] != old[start + i]:
                sys.exit(f'game.elf is not from this disc, at {at:08X}')
            result[place] = new[start + i]
            changed += 1

    # Where it uses a text at another place, what the linker noted about that address has to follow
    def word(program, at):
        address, start, _ = next(p for p in parts if p[0] <= at < p[0] + p[2])
        return struct.unpack_from('>I', program, start + at - address)[0]

    for s in elf.sections:
        for i in range(s.start, s.start + s.size, 12) if s.kind == RELOCATIONS else ():
            at, info, extra = struct.unpack_from('>IIi', elf.bytes, i)
            if not any(a <= at < a + size for a, _, size in parts):
                continue
            before, after = word(old, at & ~3), word(new, at & ~3)
            if before == after:
                continue
            if info & 255 == WHOLE or (info & 255 == LOW and before >> 16 == after >> 16):
                struct.pack_into('>i', result, i + 8, extra + after - before)
            else:
                sys.exit(f"The translation changes an address in a way that isn't known here, at {at:08X}")
    return bytes(result), changed


def unpack(data):
    """Yaz0, as the game's library packs files."""
    if data[:4] != b'Yaz0':
        return data
    size, out, i = struct.unpack_from('>I', data, 4)[0], bytearray(), 16
    while len(out) < size:
        kinds, i = data[i], i + 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if kinds >> bit & 1:
                out.append(data[i])
                i += 1
                continue
            back, length = ((data[i] & 15) << 8 | data[i + 1]) + 1, data[i] >> 4
            i += 2
            if length:
                length += 2
            else:
                length, i = data[i] + 18, i + 1
            for _ in range(length):
                out.append(out[-back])
    return bytes(out)


def opened(data):
    """A file as the differences are from it: unpacked, and after it everything in it that is packed itself."""
    data = unpack(data)
    return data + b''.join(unpack(data[i:]) for i in range(32, len(data), 32) if data[i:i + 4] == b'Yaz0')


class Archive:
    """The game's archives (RARC): folders with files."""
    def __init__(self, data):
        data = unpack(data)
        if data[:4] != b'RARC':
            sys.exit('not an archive')
        start = struct.unpack_from('>I', data, 12)[0] + 32
        folders, at_folders, files, at_files, _, at_names = struct.unpack_from('>6I', data, 32)
        self.end = data[56:64]  # How many numbers files have, and whether those are their places

        def name(offset):
            offset += at_names + 32
            return data[offset:data.index(b'\0', offset)]
        self.folders = []  # Kind, name, and its entries: number, kind, name, contents or the folder's number
        for i in range(folders):
            kind, named, _, count, first = struct.unpack_from('>4sIHHI', data, at_folders + 32 + i * 16)
            entries = []
            for j in range(first, first + count):
                number, _, what, at, size = struct.unpack_from('>HHIII', data, at_files + 32 + j * 20)
                entries.append([number, what >> 24, name(what & 0xFFFFFF), data[start + at:start + at + size] if what >> 24 & 1 else at])
            self.folders.append((kind, name(named), entries))

    def find(self, wanted):
        return next((e for _, _, entries in self.folders for e in entries if e[2] == wanted and e[1] & 1), None)

    def put(self, wanted, other):
        """Takes a file from another archive, in place of the one with its name or in the folder of the same kind."""
        theirs = other.find(wanted)
        if mine := self.find(wanted):
            mine[3] = theirs[3]
            return
        kind = next(k for k, _, entries in other.folders if theirs in entries)
        entries = next(entries for k, _, entries in self.folders if k == kind)
        entries.insert(next(i for i, e in enumerate(entries) if not e[1] & 1), list(theirs))

    def data(self):
        def sum_of(text):
            total = 0
            for c in text:
                total = total * 3 + c & 0xFFFF
            return total
        names, offsets = bytearray(b'.\0..\0'), {b'.': 0, b'..': 2}
        contents, folders, files, count = bytearray(), b'', b'', 0

        def offset(text):
            if text not in offsets:
                offsets[text] = len(names)
                names.extend(text + b'\0')
            return offsets[text]
        for kind, name, entries in self.folders:
            folders += struct.pack('>4sIHHI', kind, offset(name), sum_of(name), len(entries), count)
            for number, what, text, inside in entries:
                at, size = (len(contents), len(inside)) if what & 1 else (inside, 16)
                files += struct.pack('>HHIII4x', count if what & 1 else 0xFFFF, sum_of(text), what << 24 | offset(text), at, size)
                if what & 1:
                    contents += inside + bytes(-size % 32)
                count += 1
        names += bytes(-len(names) % 32)
        folders += bytes(-len(folders) % 32)
        files += bytes(-len(files) % 32)
        at_files = 32 + len(folders)
        at_names = at_files + len(files)
        inner = at_names + len(names)
        head = struct.pack('>4s7I', b'RARC', 32 + inner + len(contents), 32, inner, len(contents), len(contents), 0, 0)
        info = struct.pack('>6I', len(self.folders), 32, count, at_files, len(names), at_names) + struct.pack('>HB5x', count, self.end[2])
        return head + info + folders + files + names + contents


def unpack_gba(data):
    """As a GBA packs data. Also returns how many bytes it took."""
    size, out, i = int.from_bytes(data[1:4], 'little'), bytearray(), 4
    while len(out) < size:
        kinds, i = data[i], i + 1
        for bit in range(7, -1, -1):
            if len(out) >= size:
                break
            if kinds >> bit & 1:
                back = data[i] << 8 | data[i + 1]
                i += 2
                for _ in range((back >> 12) + 3):
                    out.append(out[-(back & 4095) - 1])
            else:
                out.append(data[i])
                i += 1
    return bytes(out), i


def pack_gba(data):
    """The smallest way, with nothing copied from 1 byte back, as a GBA can't do that in its picture memory."""
    data = bytes(data)
    longest, latest = [(0, 0)] * len(data), {}
    for i in range(len(data)):
        best = (0, 0)
        for j in reversed(latest.get(data[i:i + 3], ())):
            if i - j > 4096:
                break
            size = 3
            while size < 18 and i + size < len(data) and data[j + size] == data[i + size]:
                size += 1
            if i - j >= 2 and size > best[0]:
                best = size, i - j
                if size == 18:
                    break
        longest[i] = best
        latest.setdefault(data[i:i + 3], []).append(i)
    cost, choice = [0] * (len(data) + 1), [1] * len(data)  # In bits, from each place to the end
    for i in range(len(data) - 1, -1, -1):
        cost[i] = cost[i + 1] + 9
        for size in range(3, min(longest[i][0], len(data) - i) + 1):
            if cost[i + size] + 17 < cost[i]:
                cost[i], choice[i] = cost[i + size] + 17, size
    out, i = bytearray(b'\x10' + len(data).to_bytes(3, 'little')), 0
    while i < len(data):
        at = len(out)
        out.append(0)
        for bit in range(7, -1, -1):
            if i >= len(data):
                break
            if choice[i] > 1:
                out[at] |= 1 << bit
                out += (choice[i] - 3 << 12 | longest[i][1] - 1).to_bytes(2, 'big')
            else:
                out.append(data[i])
            i += choice[i]
    return bytes(out)


# What the buttons do, on the page with the things a player has. A letter is two pictures of 8 by 8, one on top of the other
LETTERS = {' ': (0x1D1, 0x1D1), 'R': (0x00A, 0x024), 'H': (0x00D, 0x01D), 'J': (0x01B, 0x803)} | {
    c: (37 + i & 15 | 37 + i >> 4 << 5, 37 + i & 15 | 37 + i >> 4 << 5 | 16) for i, c in enumerate('abcdefghijklmnopqrstuvwxyz')}


def name_actions(packed):
    """In marvbin_4.bin of a course: the translation has the names on the page, but the game puts its own there, which were still the Japanese ones,
    with the small letters in place of theirs. They have four letters each, so what a longer word leaves beside them goes away too."""
    data = bytearray(unpack_gba(packed)[0])
    pictures = lambda text: struct.pack('<8H', *(0xB000 | LETTERS[c][half] for half in (0, 1) for c in text))
    japanese = bytes.fromhex('6eb060b08db0d1b1 7eb070b09db0d1b1 64b064b04cb0d1b1 74b074b05cb0d1b1 0fb12eb108b133b1 dab040b1f6b0f9b0')
    at = data.find(japanese)
    if at < 0 or data.find(japanese, at + 1) >= 0:
        sys.exit("The names of what the buttons do aren't where they should be")
    data[at:at + 48] = pictures('Run ') + pictures('Hit ') + pictures('Jump')
    for i in range(0, len(data), 4):
        if data[i:i + 4] != b'\x10\x00\x07\x00':
            continue
        page, room = unpack_gba(data[i:])
        page = bytearray(page)
        row = 11 * 64
        if page[row + 34:row + 36] != b'\x0A\xB0' or page[row + 54:row + 56] != b'\x64\xB0':  # The P and p of Pound and Jump
            continue
        for place in (row + 34, row + 98, row + 54, row + 118):
            page[place:place + 2] = b'\xD1\xB1'
        small = pack_gba(page)
        if len(small) > room:
            sys.exit('The page takes more room than before')
        data[i:i + room] = small.ljust(room, b'\0')
        result = pack_gba(data)
        assert unpack_gba(result)[0] == data
        return result
    sys.exit("The page with a player's things isn't where it should be")


def places(layout):
    """Where a menu's layout has each picture and text: name -> offset. Size, scale, turn and place are 32 to 68 after it."""
    found, at = {}, 32
    while at + 8 <= len(layout):
        kind, size = struct.unpack_from('>4sI', layout, at)
        if size < 8:
            break
        start = at if kind == b'PAN2' else layout.find(b'pan2', at, at + size) if kind in (b'PIC2', b'WIN2', b'TBX2') else -1
        if start >= 0:
            found.setdefault(layout[start + 16:start + 24], start)
        at += size
    return found


def with_own_places(layout, own):
    """The translation's layout, but what this disc's menu has too is as large as it was, texts too. Shadow Battle was narrower there. The heights are
    the translation's, as three choices are closer together than two, except for the GBA (Pogb): it has "Only" below it, but not in Europe."""
    layout, theirs, ours = bytearray(layout), places(layout), places(own)
    for name in theirs.keys() & ours.keys():
        end = 72 if b'Pogb' in name else 64
        layout[theirs[name] + 32:theirs[name] + end] = own[ours[name] + 32:ours[name] + end]
        text = theirs[name] - 8, ours[name] - 8
        if layout[text[0]:text[0] + 4] == own[text[1]:text[1] + 4] == b'TBX2':  # How large the letters are, and how far apart the lines
            layout[text[0] + 86:text[0] + 94] = own[text[1] + 86:text[1] + 94]
    return bytes(layout)


def menu_for_three(own, translated):
    """The menu's pictures of a US or PAL disc, with the third choice of the Japanese one in English."""
    menu, other = Archive(own), Archive(translated)
    for name in b'gamemode.blo', b'gamemode_movie.blo', b'kk_modenav_01.bti', b'kk_tetra_01.bti', b'kk_tetraall_01.bti':
        old = menu.find(name)
        old = old and old[3]
        menu.put(name, other)
        if name == b'gamemode.blo':  # The other one is the paper behind it, which is larger for three choices
            menu.find(name)[3] = with_own_places(menu.find(name)[3], old)
    return menu.data()


MENUS = {b'G4SE01': (0xFFFF0001, '/GC4Sword_usa/gamemode.arc', 'us'), b'G4SP01': (0xFFFF0002, '/GC4Sword_pal/gamemode.arc', 'pal')}
JAPANESE_MENU = '/GC4Sword/gamemode.arc'


def pack_files(files):
    """All in one, as disc.cpp reads it. Each has its number in the disc's list, and its contents."""
    entries, data = [], bytearray()
    start = (12 + len(files) * 12 + 31) & ~31
    for number, content in files:
        entries.append(struct.pack('>3I', number, start + len(data), len(content)))
        data += content + bytes(-len(content) % 32)  # The game reads whole pieces of 32
    return (struct.pack('>4s2I', b'FSAE', len(files), start) + b''.join(entries)).ljust(start, b'\0') + data


def packed_for_gba(data):
    """Where a file for the GBA has packed pieces: the place, the size there, what's in it, and how it was packed: the bits that say what's
    a copy, and the copies. Together with the content that gives exactly the same piece again, without anything of the content in it."""
    found, at = [], 0
    while at + 4 < len(data):
        size = int.from_bytes(data[at + 1:at + 4], 'little')
        if data[at] == 0x10 and 64 <= size <= 0x40000:
            content, kinds, copies, i = bytearray(), bytearray(), bytearray(), at + 4
            try:
                while len(content) < size:
                    kinds.append(data[i])
                    i += 1
                    for bit in range(7, -1, -1):
                        if len(content) >= size:
                            break
                        if kinds[-1] >> bit & 1:
                            copy = data[i] << 8 | data[i + 1]
                            copies += data[i:i + 2]
                            i += 2
                            if (copy & 4095) >= len(content):
                                raise ValueError
                            for _ in range((copy >> 12) + 3):
                                content.append(content[-(copy & 4095) - 1])
                        else:
                            content.append(data[i])
                            i += 1
            except (IndexError, ValueError):
                size = -1
            if len(content) == size and i - at > 32:
                found.append((at, i - at, bytes(content), bytes(kinds), bytes(copies)))
                at = i + 3 & ~3
                continue
        at += 4
    return found


def without_pieces(data, pieces):
    """The file without its packed pieces, and after it what's in them."""
    rest, done = bytearray(), 0
    for at, size, *_ in pieces:
        rest += data[done:at]
        done = at + size
    return bytes(rest + data[done:]) + b''.join(piece[2] for piece in pieces)


def describe(files, sources):
    """The differences for the setup page. Sources: for each file which discs' files it's made from, and what's in them. The translators
    packed the GBA's files again, so for those it's the unpacked content that's compared."""
    described = []
    for (number, content), given in zip(files, sources):
        old = b''.join(opened(data) for _, _, data in given)
        inside, pieces = [], []
        if '/Gba/' in given[0][1]:
            inside, pieces = packed_for_gba(old), packed_for_gba(content)
            old += b''.join(piece[2] for piece in inside)
            content = without_pieces(content, pieces)
        steps, added = differences(old, content)
        assert put_together(old, steps, added) == content
        text = lambda data: base64.b64encode(zlib.compress(data, 9)).decode()
        described.append({'number': number, 'from': [[disc, path] for disc, path, _ in given], 'steps': text(steps), 'new': text(added)})
        if pieces:  # Where packed pieces are on the disc, and for each new one its place, its content's size, and how many bytes of bits it has
            described[-1] |= {'inside': [piece[0] for piece in inside], 'pieces': [[at, len(data), len(kinds)] for at, _, data, kinds, _ in pieces],
                              'packed': text(b''.join(kinds + copies for *_, kinds, copies in pieces))}
    return {'files': described, 'crc': zlib.crc32(pack_files(files))}


def main():
    iso_path, mod, elf_folder, out, *others = map(pathlib.Path, sys.argv[1:])
    with open(iso_path, 'rb') as iso:
        if hashlib.file_digest(iso, 'sha1').hexdigest() != ISO_SHA1:
            sys.exit("This isn't the Japanese disc that the translation is made for")
        files = read_files(iso)

        def original(path):
            iso.seek(files[path][1])
            return iso.read(files[path][2])

        translated, sources = [], []
        for path in sorted((mod / 'tetora').rglob('*')):
            if not path.is_file():
                continue
            name, new = '/' + path.relative_to(mod).as_posix(), path.read_bytes()
            if name not in files:
                sys.exit(f"The disc has no {name}")
            if new == original(name):
                continue
            new = bytearray(new)
            for file, at, wrong, right in CORRECTIONS:
                if file == name and new[at] == wrong:
                    new[at] = right
            if name.endswith('/marvbin_4.bin'):
                new = name_actions(bytes(new))
            new = unpack(bytes(new))
            if name == MESSAGES:
                if new.count(ON_TWO_LINES) != 1:
                    sys.exit("The text with the L isn't there")
                new = new.replace(ON_TWO_LINES, ON_TWO_LINES.replace(b'\n', b' '))
            translated.append((files[name][0], new))
            sources.append([('navi', name, original(name))])
        program, changed = translate_program(elf_folder / 'game.elf', original(PROGRAM), (mod / PROGRAM[1:]).read_bytes())
        japanese_menu = original(JAPANESE_MENU)
    out.mkdir(parents=True, exist_ok=True)
    (out / 'english.bin').write_bytes(pack_files(translated))
    (out / 'game.elf').write_bytes(program)
    print(f'{len(translated)} files with {sum(len(new) for _, new in translated)} bytes, and {changed} bytes of the program')
    for path in others:
        with open(path, 'rb') as iso:
            number, name, release = MENUS[iso.read(6)]
            _, at, size = read_files(iso)[name]
            iso.seek(at)
            own = iso.read(size)
        whole = translated + [(number, menu_for_three(own, (mod / JAPANESE_MENU[1:]).read_bytes()))]
        found = json.dumps(describe(whole, sources + [[('own', name, own), ('navi', JAPANESE_MENU, japanese_menu)]]))
        (out / f'english-{release}.bin').write_bytes(pack_files(whole))
        (out / f'english-{release}.json').write_text(found)
        print(f'{release}: {len(found)} bytes of differences')

main()
