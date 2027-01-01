#!/usr/bin/env python3
"""Links the game's original code from the pieces that fsa-decomp splits the disc's program into.

    setup/relink.py <G4SE01, G4SP01, G4SJ01 or G4SJ01_NT> <fsa-decomp> <output folder> [address of the first section]

G4SJ01_NT is Navi Trackers, the other program on the Japanese disc.

The result, game.elf, is the same program as on the disc, but it also says where every address is used. That's what
embed.py needs for moving the game into a Wii U app. This compares the result with the disc's program, and fails if
anything is different. Another address than the GameCube's shows whether every address really follows.
"""
import json, pathlib, re, struct, subprocess, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from elf import DATA, Elf

LINKER = '/opt/devkitpro/devkitPPC/bin/powerpc-eabi-ld'
NAVI = 'G4SJ01_NT'
FIRST = 0x80003100  # The first section on a GameCube
SECTIONS = ['.init', 'extab', 'extabindex', '.text', '.ctors', '.dtors', '.rodata', '.data', '.sdata', '.sdata2']  # In memory's order


def round_up(value, to):
    return (value + to - 1) & -to


class Disc:
    """The disc's program: main.dol has a header with where each part is in the file and in memory."""

    def __init__(self, decomp, game):
        self.bytes = (decomp / ('orig/G4SJ01/files/DOL/framework.dol' if game == NAVI else f'orig/{game}/sys/main.dol')).read_bytes()
        h = struct.unpack_from('>57I', self.bytes, 0)
        parts = sorted((h[18 + i], h[36 + i], h[i]) for i in range(18) if h[36 + i])  # Address, size and place in the file
        if len(parts) != len(SECTIONS):
            sys.exit(f'expected {len(SECTIONS)} parts in main.dol, but there are {len(parts)}')
        self.place, self.size, self.start = ({n: p[i] for n, p in zip(SECTIONS, parts)} for i in range(3))
        self.place['.bss'], bss_size = h[54], h[55]  # Memory that starts empty, which isn't in the file
        self.place['.sbss'] = round_up(self.place['.sdata'] + self.size['.sdata'], 32)
        self.place['.sbss2'] = round_up(self.place['.sdata2'] + self.size['.sdata2'], 32)
        self.end = self.place['.bss'] + bss_size

    def words(self, section, address, size):
        return struct.unpack_from(f'>{size // 4}I', self.bytes, self.start[section] + address - self.place[section])


def find_objects(decomp, game, out):
    """The pieces, in the order of fsa-decomp's own link."""
    if game == NAVI:  # Not a part of that. Its tool can split it in a few seconds
        folder = out / 'split'
        subprocess.run([decomp / 'build/tools/dtk', 'dol', 'split', '--no-update', f'config/{game}/config.yml', folder], cwd=decomp, check=True,
                       capture_output=True)
        return [str(decomp / u['object']) for u in json.loads((folder / 'config.json').read_text())['units'] if u['object']]
    ninja = (decomp / 'build.ninja').read_text().replace('$\n', ' ')
    line = next((l for l in ninja.splitlines() if re.match(rf'build build/{game}/main\.elf\b', l)), None)
    if not line:
        sys.exit(f'fsa-decomp is set up for another release. Run "configure.py --version {game}" there')
    inputs = [w for w in line.split(':', 1)[1].split('|')[0].split() if w.endswith('.o')]
    objects = [decomp / f'build/{game}/obj' / re.sub(rf'^build/{game}/(src|obj|asm)/', '', w) for w in inputs]
    missing = [o for o in objects if not o.exists()]
    if missing:
        sys.exit(f"{len(missing)} pieces are missing, like {missing[0]}. Has fsa-decomp been built?")
    return [str(o) for o in objects]


def linker_tables(decomp, game, disc, shift):
    """Three tables that the original linker made itself, with the places of the sections. They're copied from the disc,
    with their addresses moved. Returns their places, the linker script's lines for them, and their words."""
    symbols = (decomp / f'config/{game}/symbols.txt').read_text()
    places, lines, expected = {}, {}, {}
    for name in ('_rom_copy_info', '_bss_init_info', '_eti_init_info'):
        found = re.search(rf'^{name} = (\S+):0x(\w+); // type:object size:0x(\w+)', symbols, re.M)
        section, address, size = found[1], int(found[2], 16), int(found[3], 16)
        words = [w + shift if FIRST <= w < disc.end else w for w in disc.words(section, address, size)]
        places[name] = address
        expected.update({address + i * 4: w for i, w in enumerate(words)})
        lines[section] = lines.get(section, '') + f' . = 0x{address - disc.place[section]:X};' + ''.join(f' LONG(0x{w:08X})' for w in words)
    return places, lines, expected


def linker_script(game, disc, shift, table_places, table_lines):
    script = 'ENTRY(__start)\nSECTIONS\n{\n'
    for section, address in sorted(disc.place.items(), key=lambda x: x[1]):
        # The C++ exception setup has to run before everything else
        first = f'*__init_cpp_exceptions.o({section}) ' if section in ('.ctors', '.dtors') else ''
        common = ' COMMON' if section == '.bss' else ''
        script += f'    {section} 0x{address + shift:08X} : {{ {first}*({section}{common}){table_lines.get(section, "")} }} =0\n'
    script += '    /DISCARD/ : { *(.comment) *(.note*) *(.mwcats*) }\n'
    # Registers 13 and 2 point into the small variables, as the original linker does it
    script += f'    _SDA_BASE_ = 0x{disc.place[".sdata"] + 0x8000 + shift:08X};\n'
    script += f'    _SDA2_BASE_ = 0x{disc.place[".sdata2"] + 0x8000 + shift:08X};\n'
    # The stacks and free memory follow the last section, as in fsa-decomp's ldscript.lcf
    stack = round_up(disc.end + (0x10000 if game == NAVI else 0x10004), 8)
    values = {'_stack_end': disc.end, '_stack_addr': stack, '_db_stack_end': stack, '_db_stack_addr': stack + 0x2000,
              '__ArenaLo': round_up(stack + 0x2000, 32), '__ArenaHi': 0x81700000, **table_places,
              '_ctors': disc.place['.ctors'], '_dtors': disc.place['.dtors']}
    return script + ''.join(f'    {name} = 0x{value + shift:08X};\n' for name, value in values.items()) + '}\n'


def link(out, script, objects):
    (out / 'game.ld').write_text(script)
    (out / 'objects.rsp').write_text('\n'.join(objects))
    result = subprocess.run([LINKER, '-T', str(out / 'game.ld'), '--emit-relocs', '--no-check-sections', '--allow-multiple-definition',
                             '-Map', str(out / 'game.map'), '-o', str(out / 'game.elf'), '@' + str(out / 'objects.rsp')],
                            capture_output=True, text=True)
    errors = [l for l in result.stderr.splitlines() if 'warning' not in l]
    if errors:
        print('\n'.join(errors[:25]))
    if result.returncode:
        sys.exit("The game couldn't be linked")


def compare(disc, elf, shift, expected):
    """Every word has to be the disc's, except for addresses if the game was moved."""
    relocated = {r.at & ~3 for r in elf.relocations()}
    made = {s.name: s for s in elf.sections if s.name in disc.place and s.kind == DATA}
    total = moved = 0
    wrong, stale = [], []
    for name in SECTIONS:
        ours, theirs = elf.contents(made[name]), disc.bytes[disc.start[name]:][:disc.size[name]]
        if ours[len(theirs):].strip(b'\0') or theirs[len(ours):].strip(b'\0'):
            print(f'{name} has {len(ours):#x} bytes instead of {len(theirs):#x}')
        for i in range(0, min(len(ours), len(theirs)) & ~3, 4):
            total += 1
            word, original = (int.from_bytes(b[i:i + 4], 'big') for b in (ours, theirs))
            address = made[name].address + i - shift
            if word != original:
                if shift and (address + shift in relocated or expected.get(address) == word):
                    moved += 1
                else:
                    wrong.append(f'{name} {address:08X}: {word:08X}, on the disc {original:08X}')
            if shift and FIRST <= word < disc.end and name not in ('.init', '.text'):
                stale.append(f'{name} {address:08X}: {word:08X}')
    print(f'{total} words, {moved} of them moved addresses, {len(wrong)} wrong')
    print('\n'.join(wrong[:12]))
    if stale:
        print(len(stale), 'data words still look like addresses on a GameCube, like', stale[:12])
    return not wrong


def main():
    game, decomp, out = sys.argv[1], pathlib.Path(sys.argv[2]).resolve(), pathlib.Path(sys.argv[3]).resolve()
    shift = (int(sys.argv[4], 0) if len(sys.argv) > 4 else FIRST) - FIRST
    out.mkdir(parents=True, exist_ok=True)
    disc = Disc(decomp, game)
    places, lines, expected = linker_tables(decomp, game, disc, shift)
    link(out, linker_script(game, disc, shift, places, lines), find_objects(decomp, game, out))
    sys.exit(not compare(disc, Elf(out / 'game.elf'), shift, expected))


main()
