# Kingdom Hearts (USA, SLUS-20370 v1.01) recompilation: notes

## State (2026-12-29)

Plays from New Game through the opening movie and the Dive to the Heart (weapon choice, both fights, chest, crate,
barrel, door), the Destiny Islands dream and the fight on the fourth platform. Saving at the first save point and
loading that save in a fresh start work. All of it by script, none by hand. Open:

1. The boss and everything after it are not tested. 8 of the 12 overlays have no known name yet.
2. One small VU1 program (76684026bdb9bf23, runs once at boot) is interpreted.
3. `runtime/pad.c` still holds code of the older games (Tenchu intro skip, AUTOPILOT). It does nothing here.

Measured: real time, frames 1-7500: 0 of 7440 frames over 17 ms, 0 sound underruns.

## Things that were wrong once

- **Two cooperative schedulers** (`runtime/cothread.c`): the game switches tasks by loading sp and ra from a task block.
  Compiled C cannot follow that, so each task has a host fiber. Hooks: 2486d0, 248968, 1bdd38 (HOOKS in recomp_ee.py).
- **Overlay ends**: an overlay's last function can end in a tail call (`j` + `addiu sp`), not only `jr ra`.
- **GS read-back**: the last 1 to 7 quadwords come through the VIF1 FIFO without DMA (VIF1_STAT.FDR, `runtime/hw.c`).
  Without it the game hangs in 260840 (sceGsExecStoreImage), first seen after the first answer to Selphie.
- **Shadow maps at 2x**: the sampler stepped 1 sample out of the clamp region and read old data at its edge.
  It showed as a grey and striped patch on the floor. Fixed in `fetchl` (gs_gl.c, shaders/gs_draw.frag).
- **PDIVW** (MMI2 0x0d) was missing.

## Test runs

- `KH_NOMOVIE=1` cuts every movie to 60 pictures. The timeline is then the same in each run.
- `PAD_SCRIPT=@<file>` reads the script from a file. The game holds at the last entry until the file has a later one,
  so new input can be added while it waits. Button names: `circle`, not `o`. Commas: one between entries.
- Replays are exact: the same script gives the same pictures.
- VU programs: `tools/vuprogs.py` cuts them out of the ELF and the overlays, `VU_CHECK=1` compares compiled and
  interpreted runs. To frame 14900: 2,004,784 VU1 and 807,640 VU0 runs, 0 mismatches.
- Call history: `sed s#build/obj#build/objt#g build.sh` with `OPT="-O1 -DEE_TRACE" EXE=build/kh_trace.exe`.
- After a change of the draw shader: `tools/vk_shaders_from_gl.py`, then `tools/shaders.py build <glslang>`.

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
