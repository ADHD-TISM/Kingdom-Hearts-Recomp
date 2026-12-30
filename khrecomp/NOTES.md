# Kingdom Hearts (USA, SLUS-20370 v1.01) recompilation: notes

## State (2026-12-29)

Boots to the title. New Game menu answers the pad. Open:

1. The title's demo starts the movie overlay (0066621e, frame 4124 without input): call to address 0, ra 00f201e0.
2. New Game, "Proceed? Yes": what follows is not reached yet.
3. `sifcmd_23` (import of LIBSSL.IRX) is not implemented. Sound is not checked: no key-ons at the title.
4. VU programs run in the interpreter: `gen_vu/` is empty. The ELF has no `.vutext`; the code sits in
   `.DVP.overlay` sections and in VIF MPG packets of the main segment.
5. Saving and loading are not checked.

## Layout of the disc

- `KINGDOM.IDX` (LBA 2380, 57344 bytes): 16-byte entries: name hash, packed flag, LBA, size.
  Sector in the image = LBA + 278. The archive itself is not in the ISO directory.
- Name hash: `v = (2*v) ^ ((c << 16) % 69665)`.
- Packed files are written backwards: last byte = key, 24-bit size before it. After a key byte come a distance k and
  a length - 3: copy `o[p] = o[p + k]`, going down. `tools/khimg.c` unpacks them.
- 12 code overlays, all loaded at 0x00f20000, one at a time. Known names: 005f1996 dktitle.x, 0066621e dkmovie.x,
  014e1866 xl_limit.x, 0fe8bc12 xs_dh_break.x.

## Program

- ELF at 0x100000, code to 0x26d0f8 plus one function to 0x26d128. gp 0x48d3e0, bss to 0x66ce98.
- `regen.sh`: main program, 12 overlays, then the main program again with functions only an overlay points to.
- `runtime/main.c` `ov_current` tells which overlay is in memory by its first words (`gen/ovtab_*.c`).
- Interrupt enable: fn 26af98 restores EIE with mtc0 Status (kernel.c `cop0_write`).
- Pads: libpad2 / libdbc over DBCMAN (sids 80000900, 8000091b), done in `runtime/pad.c` `dbc_*`.
- Sound: LIBSSL.IRX (Square's driver, sid 0x11) is recompiled at IOP 0x40000; LIBSD is replaced by the runtime.

## Tools

- `python -I tools/eedis.py ../disc/SLUS_203.70 -f <addr>` shows a function, `--xref <addr>` its users.
- `python -I tools/irxdis.py ../disc/<module>.IRX` shows an IOP module.
