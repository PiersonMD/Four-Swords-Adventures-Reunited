#!/usr/bin/env python3
"""Makes the setup page: one web page that turns someone's own copy of the game into the Wii U app.

    setup/make_setup_page.py <page to write> <us, pal or jpn>,<four-swords.rpx>,<main.dol>,<framework.dol>[,<english-us.json>]...

With the last one once for each release that the page is for. The app is one with both games (`make both`): framework.dol is Navi Trackers,
from the Japanese disc, and the .json has what is different in its English files (see english.py). It picks the right one from the disc that someone chooses.

The finished app contains the game's program, moved to other addresses. That program can't be shared, so everything in
the app that is the same as on the disc is taken out here, and the page puts it back from the disc of whoever uses it.

For each 4 bytes ("word") of the game's program, the page is told one of three things:
    0  use the disc's word
    1  use the app's own word: an address that moved, or a jump to one of our functions
    2  use the first half of the disc's word and the second half of the app's: an instruction with an address in it
"""
import base64, json, pathlib, struct, sys, zlib

HERE = pathlib.Path(__file__).resolve().parent
COMPRESSED, SYMBOLS = 0x08000000, 2

# Where the pieces of the game's program are on a GameCube, and what they're called in the app (see embed.py)
PIECES = {'us': [('game_code', 0x80003100, 0x8045BD00), ('game_extab', 0x80005600, 0x80021840), ('game_data', 0x8045BD00, 0x80544000)],
          'pal': [('game_code', 0x80003100, 0x804764C0), ('game_extab', 0x80005600, 0x800219A0), ('game_data', 0x804764C0, 0x80562000)],
          'jpn': [('game_code', 0x80003100, 0x8045C8A0), ('game_extab', 0x80005600, 0x80021920), ('game_data', 0x8045C8A0, 0x8053AC00)],
          'navi': [('game_code', 0x80003100, 0x801F0BE0), ('game_extab', 0x80005600, 0x80006500), ('game_data', 0x801F0BE0, 0x803023A0)]}
# The release of the game, the app's folder on the SD card, the movie that the pictures are from, and where the title is in it
GAMES = {'us': {'id': 'G4SE01', 'region': 'US', 'folder': 'four-swords-reunited', 'movie': '4swords_title_us.thp', 'title': [104, 56]},
         'pal': {'id': 'G4SP01', 'region': 'PAL', 'folder': 'four-swords-reunited-pal', 'movie': '4swords_title_pal.thp', 'title': [104, 56]},
         'jpn': {'id': 'G4SJ01', 'region': 'Japanese', 'folder': 'four-swords-reunited-jpn', 'movie': '4swords_title.thp', 'title': [118, 72]}}


class App:
    """The sections of an app as the Wii U loads it: an ELF file whose sections are compressed one by one."""
    def __init__(self, path):
        self.file = path.read_bytes()
        table, = struct.unpack_from('>I', self.file, 32)
        count, = struct.unpack_from('>H', self.file, 48)
        self.sections = [struct.unpack_from('>10I', self.file, table + 40 * i) for i in range(count)]

    def content(self, number):
        _, kind, flags, _, start, size, *_ = self.sections[number]
        if kind == 8 or not start:
            return b''
        data = self.file[start:start + size]
        return zlib.decompress(data[4:]) if flags & COMPRESSED else data

    def symbols(self, names):
        number = next(i for i, s in enumerate(self.sections) if s[1] == SYMBOLS)
        table, text = self.content(number), self.content(self.sections[number][6])
        found = {}
        for at in range(0, len(table), 16):
            name, address = struct.unpack_from('>2I', table, at)
            label = text[name:text.index(b'\0', name)].decode()
            if label in names:
                found.setdefault(label, []).append(address)
        return found


def package_layout(path):
    """The tables of a finished .wuhb package, whose names and structure stay the same whatever its files are."""
    file = path.read_bytes()
    places = struct.unpack_from('>9Q', file, 8)
    parts = [file[places[i]:places[i] + places[i + 1]] for i in range(0, 8, 2)]
    ini = file.index(b'[menu]')
    text = lambda data: base64.b64encode(data).decode()
    return {'folderHashes': text(parts[0]), 'folders': text(parts[1]), 'fileHashes': text(parts[2]), 'files': text(parts[3]),
            'names': file[ini:file.index(b'\n', file.index(b'author=', ini)) + 1].decode()}


class Disc:
    """The game's program file, main.dol: up to 18 pieces, each with its place in memory."""
    def __init__(self, path):
        self.file = path.read_bytes()
        header = struct.unpack_from('>54I', self.file)
        self.pieces = [(header[18 + i], header[36 + i], header[i]) for i in range(18) if header[36 + i]]

    def word(self, address):
        for start, size, at in self.pieces:
            if start <= address and address + 4 <= start + size:
                return struct.unpack_from('>I', self.file, at + address - start)[0]


def take_out_game(app, contents, disc, pieces, which):
    """Which: the app has these names once for the main game (0), and then for Navi Trackers (1)."""
    places = {name: found[which] for name, found in app.symbols([name for name, _, _ in pieces]).items()}
    recipes, counts = [], [0, 0, 0]
    for name, first, end in pieces:
        number = next(i for i, s in enumerate(app.sections) if s[2] & 2 and s[1] == 1 and s[3] <= places[name] < s[3] + len(contents[i]))
        data, start = contents[number], places[name] - app.sections[number][3]
        kinds = bytearray()
        for address in range(first, end, 4):
            at = start + address - first
            if at + 4 > len(data):
                break
            ours, = struct.unpack_from('>I', data, at)
            theirs = disc.word(address)
            if theirs is None:
                kind = 1  # Not on the disc, so it's empty or ours
            elif ours == theirs:
                kind, ours = 0, 0
            elif ours >> 16 == theirs >> 16:
                kind, ours = 2, ours & 0xFFFF
            else:
                kind = 1
            struct.pack_into('>I', data, at, ours)
            kinds.append(kind)
            counts[kind] += 1
        # Runs of the same kind: its number, and how many words
        runs = []
        for kind in kinds:
            if runs and runs[-1][0] == kind:
                runs[-1][1] += 1
            else:
                runs.append([kind, 1])
        packed = b''.join(struct.pack('>I', kind << 30 | length) for kind, length in runs)
        recipes.append({'section': number, 'start': start, 'address': first, 'runs': base64.b64encode(zlib.compress(packed, 9)).decode()})
    print(f'{counts[0]} words left to the disc, {counts[2]} halves of words, {counts[1]} of our own')
    return recipes


def make_package(release, rpx, program, navi, english=None):
    app = App(rpx)
    contents = {i: bytearray(app.content(i)) for i in range(len(app.sections))}
    whole = {i: bytes(c) for i, c in contents.items()}
    programs = []
    for which, path, pieces in (1, navi, PIECES['navi']), (0, program, PIECES[release]):
        disc = Disc(pathlib.Path(path))
        recipes = take_out_game(app, contents, disc, pieces, which)
        programs.insert(0, {'size': len(disc.file), 'crc': zlib.crc32(disc.file), 'recipes': recipes})
        if which:
            without = {i: zlib.crc32(c) for i, c in contents.items() if c != whole[i]}
    table, = struct.unpack_from('>I', app.file, 32)
    return {
        'game': GAMES[release],
        'header': base64.b64encode(app.file[:table]).decode(),
        'sections': [{'header': list(s), 'content': base64.b64encode(zlib.compress(bytes(contents[i]), 9)).decode() if contents[i] else ''}
                     for i, s in enumerate(app.sections)],
        'package': package_layout(rpx.with_suffix('.wuhb')),
        'programs': programs,
        'checksWithoutNavi': without,
        'english': json.loads(pathlib.Path(english).read_text()) if english else None,
    }


def main():
    out, given = pathlib.Path(sys.argv[1]), sys.argv[2:]
    packages = []
    for release, rpx, *others in (g.split(',') for g in given):
        packages.append(make_package(release, pathlib.Path(rpx), *others))
    page = (HERE / 'page/setup.html').read_text()
    for name in ('style.css', 'disc.js', 'differences.js', 'app.js', 'pictures.js', 'files.js', 'page.js'):
        page = page.replace(f'/* {name} */', (HERE / 'page' / name).read_text())
    regions = [p['game']['region'] for p in packages]
    regions = ' or '.join([', '.join(regions[:-1])] * (len(regions) > 1) + regions[-1:]) # A, B or C
    page = page.replace('{RELEASES}', regions).replace('"PACKAGES"', json.dumps(packages))
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(page)
    print(f'{out}: {len(page) / 1e6:.1f} MB, for {regions}')


if __name__ == '__main__':
    main()
