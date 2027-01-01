"""What has to be added to files that someone has, to make another one of them. The setup page puts it together again (differences.js).

The differences are a list of steps: numbers of 4 bytes, where a first bit of 1 means "this many bytes of the files that are there, from
the place in the next number", and 0 "this many new bytes", which follow all in one piece after the steps.
"""
import struct

BLOCK, EVERY = 24, 4  # What has to be the same to be found, and at which places it's looked for


def differences(old, new):
    places = {}
    for i in range(0, len(old) - BLOCK + 1, EVERY):
        places.setdefault(old[i:i + BLOCK], i)
    steps, added, at, kept = [], bytearray(), 0, 0  # Kept: up to where the new file is done
    ahead = 0  # Where the old file goes on, if the difference didn't change the size
    while at + BLOCK <= len(new):
        piece = new[at:at + BLOCK]
        there = at + ahead if old[at + ahead:at + ahead + BLOCK] == piece and at + ahead >= 0 else places.get(piece)
        if there is None:
            at += 1
            continue
        while at > kept and there and new[at - 1] == old[there - 1]:
            at, there = at - 1, there - 1
        size = BLOCK
        while size + 4096 <= len(new) - at and new[at + size:at + size + 4096] == old[there + size:there + size + 4096]:
            size += 4096
        while at + size < len(new) and there + size < len(old) and new[at + size] == old[there + size]:
            size += 1
        if at > kept:
            steps.append((at - kept,))
            added += new[kept:at]
        steps.append((size | 1 << 31, there))
        ahead = there - at
        at = kept = at + size
    if kept < len(new):
        steps.append((len(new) - kept,))
        added += new[kept:]
    return b''.join(struct.pack(f'>{len(s)}I', *s) for s in steps), bytes(added)


def put_together(old, steps, added):
    out, at, numbers = bytearray(), 0, iter(struct.unpack(f'>{len(steps) // 4}I', steps))
    for n in numbers:
        if n >> 31:
            there = next(numbers)
            out += old[there:there + (n & 0x7FFFFFFF)]
        else:
            out += added[at:at + n]
            at += n
    return bytes(out)
