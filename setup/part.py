#!/usr/bin/env python3
"""Seals all objects of an app into one, whose names can't clash with those of another game's app.

    setup/part.py <name of its description> <its function that plays> <object to write> <objects>...

Only the description can be seen from outside: the function, where its variables are, and what C++ has to set up. both.cpp uses it.
"""
import pathlib, subprocess, sys

TOOLS = '/opt/devkitpro/devkitPPC/bin/powerpc-eabi-'
description, play, out, *objects = sys.argv[1:]
out = pathlib.Path(out)
script, source, table, whole = (out.with_name('part' + ending) for ending in ('.ld', '-table.s', '-table.o', '-open.o'))

# What C++ sets up goes with the constants, so that only both.cpp runs it. What it would tidy up at the end is there too, and nobody runs that:
# a part that was put away has nothing left to tidy up
script.write_text('''SECTIONS {
  .syscall : { *(.syscall .syscall.*) }
  .text : { *(.text .text.*) }
  .rodata : { *(.rodata .rodata.* .sdata2 .sdata2.*) . = ALIGN(4); part_set_up = .; *(SORT(.ctors.*)) *(.ctors) *(.init_array .init_array.*) part_set_up_end = .;
    *(.dtors .dtors.* .fini_array .fini_array.*) }
  .gcc_except_table : { *(.gcc_except_table .gcc_except_table.*) }
  .eh_frame : { *(.eh_frame) }
  .data : { part_data = .; *(.data .data.* .sdata .sdata.*) . = ALIGN(32); part_data_end = .; }
  .bss : { part_bss = .; *(.bss .bss.* .sbss .sbss.* COMMON) . = ALIGN(32); part_bss_end = .; }
}
''')
source.write_text(f'''.section .rodata
.balign 4
.global {description}
{description}: .long {play}, part_data, part_data_end, part_bss, part_bss_end, part_set_up, part_set_up_end
''')


def run(tool, *arguments):
    subprocess.run([TOOLS + tool, *map(str, arguments)], check=True)


run('as', '-mgekko', source, '-o', table)
run('ld', '-r', '-d', '--force-group-allocation', '--wrap=GX2GetSystemDRCMode', '-T', script, '-o', whole, table, *objects)
# What it allocates is noted, so that both.cpp can give all of it back
others = {'__cxa_atexit': 'notAtExit', 'atexit': 'notAtExitEither', 'fopen': 'partOpen', 'fclose': 'partClose', 'OSCreateThread': 'partCreateThread', 'malloc': 'partMalloc', 'calloc': 'partCalloc', 'memalign': 'partMemalign',
          'MEMAllocFromDefaultHeapEx': 'partAllocate', '_Znwj': 'partNew', '_Znaj': 'partNewArray', '_ZnwjSt11align_val_t': 'partNewAligned'}
run('objcopy', f'--keep-global-symbol={description}', *(f'--redefine-sym={old}={new}' for old, new in others.items()), whole, out)
whole.unlink()
