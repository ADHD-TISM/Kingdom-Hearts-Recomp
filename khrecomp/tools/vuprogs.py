#!/usr/bin/env python3
"""Every VU program in the ELF -> gen_vu/vu<unit>_<hash>.bin and .pcs, without playing to the places that use them.

    python -I tools/vuprogs.py ../disc/SLUS_203.70 gen_vu
    python -I tools/mkvurecipe.py gen_vu vu_recipe.json ../disc/SLUS_203.70

.vutext holds the programs as MPG uploads; one that starts at address 0 begins a new program. The hash covers the
program only, not what an earlier program left behind it (runtime/vu.c compares the same way). Entry points: 0, the
pair after each E bit, unconditional branch and JR (jump table slots, MSCNT, returns), and a branch to itself (a VU0
program waits there for the EE and is resumed). A program without XGKICK runs on VU0.
Replaces every .bin and .pcs in the output folder: save recordings of your own (VU_RECORD) first.
"""
import glob, os, struct, sys

d = open(sys.argv[1], 'rb').read()
out = sys.argv[2]
shoff, = struct.unpack_from('<I', d, 0x20)
shn, shx = struct.unpack_from('<HH', d, 0x30)
secs = [struct.unpack_from('<10I', d, shoff + 40 * i) for i in range(shn)]
name = lambda s: d[secs[shx][4] + s[0]:].split(b'\0', 1)[0]
off, size = next((s[4], s[5]) for s in secs if name(s) == b'.vutext')
progs, o = [], off
while o < off + size:
    v, = struct.unpack_from('<I', d, o)
    if v >> 24 & 0x7f == 0x4a and o % 8 == 4:      # MPG: the code after it is 8-byte aligned
        n, at = (v >> 16 & 255 or 256) * 8, (v & 0xffff) * 8
        if at == 0: progs.append(bytearray())
        assert at == len(progs[-1]), 'MPG at %x does not continue the program' % o
        progs[-1] += d[o + 4:o + 4 + n]
        o += n
    o += 4
for f in glob.glob(os.path.join(out, 'vu[01]_*.bin')) + glob.glob(os.path.join(out, 'vu[01]_*.pcs')): os.remove(f)
for c in progs:
    while not any(c[-8:]): del c[-8:]
    pairs = [struct.unpack_from('<II', c, p) for p in range(0, len(c), 8)]
    low = lambda w: not w[1] & 0x80000000          # I bit: the lower word is a constant
    unit = int(any(low(w) and w[0] >> 25 == 0x40 and w[0] & 0x7ff == 0x6fc for w in pairs))
    pcs = {0}
    for k, w in enumerate(pairs):
        op = w[0] >> 25
        if w[1] & 0x40000000 or low(w) and op in (0x20, 0x21, 0x24, 0x25): pcs.add(k * 8 + 16)
        if low(w) and (op == 0x20 or 0x28 <= op <= 0x2f) and w[0] & 0x7ff == 0x7ff: pcs.add(k * 8)
        # a constant loaded for a later JR (iaddiu vi, vi0, address): a spare entry is harmless
        if low(w) and op == 8 and not w[0] >> 11 & 31: pcs.add(((w[0] & 0x7ff) | (w[0] >> 21 & 15) << 11) * 8)
    h = 0xcbf29ce484222325
    for lo, hi in pairs: h = (h ^ (hi << 32 | lo)) * 0x100000001b3 & (1 << 64) - 1
    mem = 0x4000 if unit else 0x1000
    assert len(c) <= mem
    base = os.path.join(out, 'vu%d_%016x' % (unit, h))
    open(base + '.bin', 'wb').write(c + bytes(mem - len(c)))
    open(base + '.pcs', 'w', newline='\n').write(''.join('%04x\n' % p for p in sorted(pcs) if p < len(c)))
    print('vu%d %016x: %d pairs, %d entry points' % (unit, h, len(pairs), sum(p < len(c) for p in pcs)))
