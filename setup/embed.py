#!/usr/bin/env python3
"""Turns the game that relink.py linked into an object file that becomes a part of the Wii U app.

    setup/embed.py <us, pal, jpn or navi> <folder with game.elf> <object to write> <functions to replace>...

The console's loader may put the app anywhere, and a GameCube's fixed addresses don't exist there. So in the game's code:
 - addresses of the game's own code and data become references, which the linker and the loader fill in;
 - fixed addresses are moved: memory at 80000000 to game_ram, the chips' registers at CC000000 to game_hw, and the locked
   cache at E0000000 to game_lc. These start at the first multiple of 64 KB in game_ram_space and so on, since the loader
   can put the app at any multiple of 4 KB (and refuses one whose sections want more, with error 160-2203);
 - writes to the graphics chip's pipe go to a buffer in memory instead;
 - a few instructions get the numbers that the Wii U uses for the same registers;
 - each function to replace starts with a jump to ours, which is called game_<its name>.

Beside the object it writes its source (.s), a header for the app's code (.h), and a list of the fixed addresses it found (.txt).
"""
import pathlib, re, struct, subprocess, sys

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from elf import DATA as HAS_DATA, IN_MEMORY, Elf

ASSEMBLER = '/opt/devkitpro/devkitPPC/bin/powerpc-eabi-as'
# The game becomes three pieces: the code, the tables for C++ exceptions that lie within it, and the data
CODE, TABLES = 0x80003100, 0x80005600
TABLES_END, DATA = {'us': (0x80021840, 0x8045BD00), 'pal': (0x800219A0, 0x804764C0), 'jpn': (0x80021920, 0x8045C8A0),
                    'navi': (0x80006500, 0x801F0BE0)}[sys.argv[1]]
FUNCTION = 2  # A kind of symbol

# Kinds of relocations: a whole address, its lower or upper half (HA is one more if the lower half counts as negative), and
# those that stay right when everything moves together
WHOLE, LOW, HIGH, HIGH_ADJUSTED = 1, 4, 5, 6
RELATIVE = (0, 10, 11, 109)
# Plain numbers that fsa-decomp took for addresses: a sound filter, a bitmap, two fonts and a table of bits. In the PAL
# release also one in the sound chip's program, which fsa-decomp knows about in the US one, and in the Japanese one also a
# table of letters, but not the bitmap
NOT_ADDRESSES = {'us': (0x8045CE60, 0x8047A4A8, 0x80499220, 0x80499340, 0x8053B770),
                 'pal': (0x80477620, 0x804935A8, 0x804B6048, 0x804B6168, 0x80558AB0, 0x804B1184),
                 'jpn': (0x8045D980, 0x8045DA00, 0x804901A8, 0x804902C8, 0x80532480),
                 'navi': (0x801F9998, 0x801F99C8, 0x80204168, 0x80204208, 0x8027E7B8, 0x802908E0)}[sys.argv[1]]
AFTER_THE_GAME = ('_stack_end', '_stack_addr', '_db_stack_end', '_db_stack_addr', '__ArenaLo', '__ArenaHi')  # Stacks and free memory

# Instructions, by their first 6 bits
ORI, ADDI, ADDIS, BRANCH_IF, SYSTEM_REGISTER = 24, 14, 15, 18, 31
STORE_WORD, STORE_WORD_UPDATE, STORE_BYTE, STORE_HALF, STORE_FLOAT, STORE_PAIR = 36, 37, 38, 44, 52, 60
RETURN = 0x4E800020

# Functions that write to the pipe with its address already in a register, so without 8000 as the lower half
PIPE_BY_POINTER = ('GXSetProjection', 'GXSetProjectionv', 'GXLoadPosMtxImm', 'GXLoadNrmMtxImm', 'GXLoadTexMtxImm')
NOT_THE_PIPE = {'us': 0x8005FDA0, 'pal': 0x80060908, 'jpn': 0x8005FE78, 'navi': 0x801DF208}[sys.argv[1]]  # The one such store there that goes elsewhere
# Functions that turn an address into the one the chips use, by adding 80000000. Here both are the same
PHYSICAL = ('DspBoot__FPFPv_v', 'GDSetArray', 'J3DGDSetTexImgPtr__F11_GXTexMapIDPv', 'J3DGDLoadTlut__FPvUl11_GXTlutSize')
# Navi Trackers' functions like those have no names, so their instructions are listed. In another one memory's start is used far ahead
PHYSICAL_AT = {'navi': (0x801594BC, 0x80190600, 0x801907F4)}.get(sys.argv[1], ())
MEMORY_AT = {'navi': (0x80124B64,)}.get(sys.argv[1], ())
# Its sound also makes sure that addresses begin with 8, by taking that away and comparing with 0. Here they begin with 1
CHECKED_AT = {'navi': (0x8005A764, 0x8005A860, 0x8005A8B8, 0x8005AAF8, 0x8005AC08, 0x8005AC88, 0x8005AD94, 0x8005B108, 0x8005B160,
                       0x8005B1C8, 0x8005B34C)}.get(sys.argv[1], ())
# and it writes past the cache by adding 40000000, where there is nothing here
UNCACHED_AT = {'navi': (0x80148040, 0x801484F0)}.get(sys.argv[1], ())


SYSTEM_LIBRARY = {'us': ((0x8003F000, 0x80061000), (0x80070600, 0x80070F00), (0x80071C00, 0x80077800)),
                  'pal': ((0x8003F160, 0x80061B68), (0x80071170, 0x80071A70), (0x80072770, 0x8007838C)),
                  'jpn': ((0x8003F0E0, 0x800610D8), (0x800706E0, 0x80070FE0), (0x80071CE0, 0x80077204)),
                  'navi': ((0x801BA958, 0x801E1290),)}[sys.argv[1]]


def in_system_library(a):
    return any(start <= a < end for start, end in SYSTEM_LIBRARY)


class Instruction:
    def __init__(self, word):
        self.word = word
        self.code, self.d, self.a, self.low = word >> 26, word >> 21 & 31, word >> 16 & 31, word & 0xFFFF


class Game:
    def __init__(self, elf):
        self.elf = elf
        if sys.argv[1] == 'navi':  # Its library's functions, found by comparing their code with the main game's
            known = dict(line.split() for line in (pathlib.Path(__file__).resolve().parent / 'navi-names.txt').read_text().splitlines())
            elf.symbols = [s._replace(name=known.get(f'{s.address:08X}', s.name)) if s.kind == FUNCTION else s for s in elf.symbols]
        self.end = max(s.address + s.size for s in elf.sections if s.flags & IN_MEMORY and s.address)
        self.address = {s.name: s.address for s in elf.symbols if s.name}
        self.image = bytearray(self.end - CODE)
        for s in elf.sections:
            if s.kind == HAS_DATA and s.flags & IN_MEMORY:
                self.image[s.address - CODE:s.address - CODE + s.size] = elf.contents(s)
        # What replaces a word or half of the image, by address
        self.words, self.halves = {}, {}
        self.jumps = {}  # The first instruction of a replaced function
        self.pipe_writes = {}  # The instructions instead of a write to the graphics pipe
        self.fixed = []  # For the list

    def word(self, a):
        return struct.unpack_from('>I', self.image, a - CODE)[0]

    def instruction(self, a):
        return Instruction(self.word(a))

    def place(self, a):
        """An address as one of the pieces and an offset into it."""
        if not CODE <= a <= self.end:
            return None
        if TABLES <= a < TABLES_END:
            return f'game_extab+0x{a - TABLES:X}'
        return f'game_data+0x{a - DATA:X}' if a >= DATA else f'game_code+0x{a - CODE:X}'

    # --- Addresses of the game itself ---

    def find_addresses(self):
        for r in self.elf.relocations():
            if r.at in NOT_ADDRESSES or r.kind in RELATIVE:
                continue
            to = self.place(r.target)
            if not to or r.symbol.name in AFTER_THE_GAME:
                to = f'game_ram+0x{r.target - 0x80000000:X}'
            if r.kind == WHOLE:
                if to.startswith(('game_ram', 'game_hw', 'game_lc')):
                    sys.exit(f'a fixed address in data at {r.at:08X}')
                self.words[r.at] = to
            elif r.kind in (LOW, HIGH, HIGH_ADJUSTED):
                self.halves[r.at] = half(to, {LOW: '@l', HIGH: '@h', HIGH_ADJUSTED: '@ha'}[r.kind])
            else:
                sys.exit(f'relocation type {r.kind} at {r.at:08X}')
        # The tables that the original linker made have addresses without relocations
        for table, size in (('_rom_copy_info', 0x84), ('_bss_init_info', 0x20), ('_eti_init_info', 0x20)):
            for a in range(self.address[table], self.address[table] + size, 4):
                if CODE <= self.word(a) < self.end and a not in self.words:
                    self.words[a] = self.place(self.word(a))

    def replace(self, names):
        unknown = [n for n in names if n not in self.address]
        if unknown:
            sys.exit(f'the game has no such functions: {unknown}')
        for n in names:
            self.words.pop(self.address[n], None)
            self.jumps[self.address[n]] = f'game_{n}'

    # --- The GameCube's hardware ---

    def find_hardware(self):
        def is_function(s):
            return s.kind == FUNCTION and s.size and (CODE <= s.address < TABLES or TABLES_END <= s.address < DATA)
        for start, size, name in sorted((s.address, s.size, s.name) for s in self.elf.symbols if is_function(s)):
            if start in self.jumps:
                continue
            places = range(start, start + (size & ~3), 4)
            uses_pipe = any(self.word(a) & 0xFC00FFFF == 0x3C00CC01 for a in places)  # Loads CC01 as an upper half
            for a in places:
                i = self.instruction(a)
                if uses_pipe and writes_to_pipe(i, name, a):
                    self.move_pipe_write(a, i)
                    continue
                self.renumber_register(a, i)
                if i.code == ADDIS and a not in self.halves and a + 2 not in self.halves:
                    self.move_fixed(a, i, name, start + size)

    def move_pipe_write(self, a, i):
        """Stores to where the buffer ends instead, and moves that along. The end is kept in a variable of the debug port's
        code, which is replaced. The register for its address is saved below the stack, where nothing else is."""
        size = {STORE_WORD: 4, STORE_WORD_UPDATE: 4, STORE_BYTE: 1, STORE_HALF: 2, STORE_FLOAT: 4, STORE_PAIR: 8}[i.code]
        end = self.address['Enabled'] - self.address['_SDA_BASE_']
        if i.code in (STORE_FLOAT, STORE_PAIR):
            # The buffer's end can be at any byte, where a real console refuses to store floats (Cemu doesn't), so they go
            # through an aligned place below the stack and are copied as whole numbers
            if i.code == STORE_PAIR and i.word >> 12 & 15:
                sys.exit(f'a paired store with another format at {a:08X}')
            store = i.word & 0xFFE00000 | 1 << 16 | (0xFFF0 if i.code == STORE_FLOAT else 0x0FF0)  # To -16(1)
            copy = ''.join(f'lwz 12,{k - 16}(1)\nstw 12,{k}(11)\n' for k in range(0, size, 4))
            self.pipe_writes[a] = (f'.long 0x{store:X}\nstw 11,-8(1)\nstw 12,-20(1)\nlwz 11,{end}(13)\n{copy}'
                                   f'addi 11,11,{size}\nstw 11,{end}(13)\nlwz 12,-20(1)\nlwz 11,-8(1)')
            return
        t = 12 if i.d == 11 else 11  # Any register but the one that's stored
        plain = i.word & 0x03FFFFFF | STORE_WORD << 26 if i.code == STORE_WORD_UPDATE else i.word
        store = plain & 0xFFE00000 | t << 16  # The same, but to 0(t)
        self.pipe_writes[a] = (f'stw {t},-8(1)\nlwz {t},{end}(13)\n.long 0x{store:X}\naddi {t},{t},{size}\n'
                               f'stw {t},{end}(13)\nlwz {t},-8(1)')

    def renumber_register(self, a, i):
        """The registers for paired numbers' formats are 912 to 919 for the system, but 896 to 903 for programs."""
        if i.code != SYSTEM_REGISTER or i.word >> 1 & 1023 not in (339, 467):  # Reading or writing one
            return
        number = i.a | i.word >> 6 & 0x3E0
        if 912 <= number <= 919:
            number -= 16
            self.words.pop(a, None)
            struct.pack_into('>I', self.image, a - CODE, i.word & ~0x1FF800 | (number & 31) << 16 | number >> 5 << 11)

    def move_fixed(self, a, i, name, end):
        """An instruction that adds an upper half: is it that of a fixed address?"""
        to = None
        if i.low in (0xCC00, 0xCC01):
            to = f'game_hw+0x{i.low - 0xCC00 << 16:X}'
        elif i.low == 0x8070 or name == 'DVDGetCurrentDiskID' or (name, i.low) == ('initArena__7JKRHeapFPPcPUli', 0x8000):
            to = f'game_ram+0x{i.low - 0x8000 << 16:X}'
        elif i.low == 0xE000 and name == 'fn_8042B148':
            to = 'game_lc'
        elif i.low == 0x8000 and i.a and (name in PHYSICAL or a in PHYSICAL_AT):
            struct.pack_into('>H', self.image, a + 2 - CODE, 0)
            return
        elif a in UNCACHED_AT:
            struct.pack_into('>H', self.image, a + 2 - CODE, 0)
            return
        elif i.low == 0x8000 and a in CHECKED_AT:
            struct.pack_into('>H', self.image, a + 2 - CODE, 0xF000)
            return
        elif i.low == 0x8000 and not i.a and (a in MEMORY_AT or self.leads_to_memory(a, i.d, end)):
            to = 'game_ram'
        if to:
            self.halves[a + 2] = half(to, '@h')
            self.fixed.append(f'{a:08X} {name}: {to}')
        elif i.low in (0x8000, 0xE000, 0xC000, 0x8100, 0x8130):
            self.fixed.append(f'{a:08X} {name}: {i.low:04X} left alone')

    def leads_to_memory(self, a, register, end):
        """80000000 is the start of memory, but also just a number with one bit. What happens to it next tells which."""
        for b in range(a + 4, min(end, a + 240), 4):
            i = self.instruction(b)
            if 32 <= i.code <= 57 and i.a == register:  # Loads and stores
                return True
            if in_system_library(a) and i.low < 0x4000 and (i.code == ADDI and i.a == register or i.code == ORI and i.d == register):
                return True
            changed = i.a if i.code == ORI else i.d
            if i.code in (ADDI, ADDIS, ORI, 32, 34, 40, 46) and changed == register:
                return False
            if i.code == BRANCH_IF and not i.word & 1 or i.word == RETURN:
                return False
        return False

    # --- Writing it ---

    def piece(self, label, start, end, section):
        """A part of the image as assembler source."""
        lines, run = [f'.section {section}\n.balign 32\n.global {label}\n{label}:'], []

        def flush():
            lines.extend('.long ' + ','.join(run[i:i + 16]) for i in range(0, len(run), 16))
            run.clear()
        for a in range(start, end, 4):
            word = int.from_bytes(self.image[a - CODE:a - CODE + 4].ljust(4, b'\0'), 'big')
            if a in self.jumps:
                flush()
                lines.append(f'b {self.jumps[a]}')
            elif a in self.pipe_writes:
                flush()
                lines.append(f'b pipe_{a:X}\nback_{a:X}:')
            elif a in self.words:
                run.append(self.words[a])
            elif a in self.halves or a + 2 in self.halves:
                flush()
                lines.append(f'.short {self.halves.get(a, hex(word >> 16))},{self.halves.get(a + 2, hex(word & 0xFFFF))}')
            else:
                run.append(hex(word))
        flush()
        return lines

    def source(self):
        def small(name):
            return f'game_data+0x{self.address[name] - DATA:X}'
        lines = self.piece('game_extab', TABLES, TABLES_END, '.data')
        lines += self.piece('game_data', DATA, self.end + 3 & ~3, '.data')
        # The tables have a piece of their own, so their place in the code stays empty
        self.image[TABLES - CODE:TABLES_END - CODE] = bytes(TABLES_END - TABLES)
        for known in (self.words, self.halves):
            for a in [a for a in known if TABLES <= a < TABLES_END]:
                del known[a]
        lines += self.piece('game_code', CODE, DATA, '.text')
        lines.append(f'.global game_pipe\n.set game_pipe, {small("Enabled")}')
        lines += [f'pipe_{a:X}:\n{code}\nb back_{a:X}' for a, code in self.pipe_writes.items()]
        lines.append(f'.global game_sda, game_sda2\n.set game_sda, {small("_SDA_BASE_")}\n.set game_sda2, {small("_SDA2_BASE_")}')
        return '\n'.join(lines) + '\n'


def writes_to_pipe(i, function, a):
    if i.code in (STORE_WORD, STORE_WORD_UPDATE, STORE_BYTE, STORE_HALF, STORE_FLOAT) and i.low == 0x8000:  # CC008000
        return True
    if i.low:
        return False
    return function in PIPE_BY_POINTER and i.code in (STORE_FLOAT, STORE_PAIR) and a != NOT_THE_PIPE or \
        function == 'GXLoadLightObjImm' and i.code in (STORE_WORD, STORE_PAIR)


def half(to, kind):
    """Half of an address. A fixed one's lower half is known, and its upper half comes from the rounded up start of its space."""
    fixed = re.fullmatch(r'(game_ram|game_hw|game_lc)(?:\+0x([0-9A-F]+))?', to)
    if not fixed:
        return to + kind
    offset = int(fixed[2] or '0', 16)
    if kind == '@l':
        return hex(offset & 0xFFFF)
    if kind == '@ha':
        offset += 0x8000
    return f'{fixed[1]}_space+0x{(offset & ~0xFFFF) + 0xFFFF:X}@h'


HEADER = f'''// Where the game's functions and variables are, made by embed.py
#pragma once
#include <cstdint>
extern "C" uint8_t game_code[], game_data[], game_extab[];
inline void *gameAddress(uint32_t a) {{
    // An address on a GameCube, as where it is now
    if (a >= 0x{DATA:X}) return game_data + (a - 0x{DATA:X});
    if (a >= 0x{TABLES:X} && a < 0x{TABLES_END:X}) return game_extab + (a - 0x{TABLES:X});
    return game_code + (a - 0x{CODE:X});
}}
'''


def main():
    folder, out, names = pathlib.Path(sys.argv[2]), pathlib.Path(sys.argv[3]), sys.argv[4:]
    game = Game(Elf(folder / 'game.elf'))
    game.find_addresses()
    game.replace(names)
    game.find_hardware()
    out.with_suffix('.s').write_text(game.source())
    out.with_suffix('.h').write_text(HEADER)
    out.with_suffix('.txt').write_text('\n'.join(game.fixed) + '\n')
    subprocess.run([ASSEMBLER, '-mgekko', '-mregnames', str(out.with_suffix('.s')), '-o', str(out)], check=True)
    print(f'{len(names)} functions replaced, {len(game.pipe_writes)} writes to the graphics pipe')


main()
