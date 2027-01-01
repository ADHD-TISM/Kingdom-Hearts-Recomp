# Kingdom Hearts (USA, SLUS-20370 v1.01) recompilation: notes

## State (2026-12-31)

Plays from New Game through the opening movie and the Dive to the Heart (weapon choice, both fights, chest, crate,
barrel, door), the Destiny Islands dream and the fight on the fourth platform. Saving at the first save point and
loading that save in a fresh start work. The boss, the scenes after it and the start of free play on Destiny Islands
work. Hand test passed (user, 2026-12-31, 36 minutes): boss, no freeze after it, stick, camera, Destiny Islands.
Open:

1. Nobody has played past Destiny Islands. By script (forced jumps, 2026-12-30): all 15 worlds load
   and draw, the world map, the gummi garage and all 6 summons work. Not reached: gummi flights, most scenes and bosses.
2. One small VU1 program (76684026bdb9bf23, runs once at boot) is interpreted.
3. `runtime/pad.c` still holds code of the older games (Tenchu intro skip, AUTOPILOT). It does nothing here.

Measured: real time, frames 1-7500: 0 of 7440 frames over 17 ms, 0 sound underruns. In the hand test
499 of 131821 frames were over 17 ms and 9 over 50 ms (worst 2.4 s at frame 7481, not explained), 8 underruns.

## Things that were wrong once

- **Freeze after the first boss**: the scene waits (sound command 48) for music that never starts. Command 47 asks for
  it 2 frames before the old music ends its fade-out, and LIBSSL then drops the request. Our disc reads take no time, so
  the command comes early; on a PS2 the fade is over by then. `music_next` in `runtime/iop.c` sends a lost request again.
- **Left stick slower than WASD**: the game cuts 60 of 127 off each stick axis (0x002c0060, fn 0011eed0) and ours cut a
  dead zone before that. A full diagonal only walked (2.0 a frame, keys 8.0) and 60% tilt did nothing. Now the dead zone
  is round and the value starts past the game's (`stick_dirs`, `AX` in pad.c). Sora's position: 0x002c08f0, 3 floats.
- **Right stick**: the game turns its camera with L2 and R2 only. The default map gives the right stick's left and right
  to L2 and R2 as well (`PAD_DEFAULTS`, config.c). SDL3.dll next to kh.exe adds PlayStation, Switch and other pads.
- **Two cooperative schedulers** (`runtime/cothread.c`): the game switches tasks by loading sp and ra from a task block.
  Compiled C cannot follow that, so each task has a host fiber. Hooks: 2486d0, 248968, 1bdd38 (HOOKS in recomp_ee.py).
- **Overlay ends**: an overlay's last function can end in a tail call (`j` + `addiu sp`), not only `jr ra`.
- **GS read-back**: the last 1 to 7 quadwords come through the VIF1 FIFO without DMA (VIF1_STAT.FDR, `runtime/hw.c`).
  Without it the game hangs in 260840 (sceGsExecStoreImage), first seen after the first answer to Selphie.
- **Shadow maps at 2x**: the sampler stepped 1 sample out of the clamp region and read old data at its edge.
  It showed as a grey and striped patch on the floor. Fixed in `fetchl` (gs_gl.c, shaders/gs_draw.frag).
- **PDIVW** (MMI2 0x0d) was missing.
- **Gummi garage stopped the game**: 8 functions stand after an endless loop (`b` to itself, no `jr ra`), where the sweep
  in recomp_ee.py does not look. They are in `extra_ee.txt` and `extra_ov_*.txt` (gb.x, wm.x, dkmovie.x). The interpreter
  also refused every switch jump inside an overlay; it now accepts any plausible code (`interp_plausible_loaded`).
- **Not faults** (forced story states): Disney Castle room 2 in state 0 and Deep Jungle room 10 in states 1 to 5 load no
  scene script, so an old one runs and stops the game. Traverse Town room 23 (tw24.ard) is an unused placeholder.
  A forced jump out of a running scene can also stop the game (Traverse Town, 200 frames a room; 500 is fine).

## Test runs

- Without arguments kh.exe uses its own folder or `../../disc`, and looks for the image there (`find_disc`, main.c).
- `KH_NOMOVIE=1` cuts every movie to 60 pictures. The timeline is then the same in each run.
- `PAD_SCRIPT=@<file>` reads the script from a file. The game holds at the last entry until the file has a later one,
  so new input can be added while it waits. Button names: `circle`, not `o`. Commas: one between entries.
- `KH_TOUR=<world>:<first>-<last>:<frames each>:<first frame>` visits the entrances of a world. With
  `KH_TOUR_ROOMS=<story state>` it visits the rooms. Start it in play (frame 3600 with `save1`).
- `KH_CALL=<frame>:<function>[:a0:a1:a2:a3][,...]` calls game functions: 112990 world map, 112a18 gummi garage,
  13ace8:2c08e0:<0-5> a summon (Dumbo, Bambi, Genie, Tinker Bell, Mushu, Simba). 2c08e0 is Sora's object.
- The first bad memory access prints the guest stack; after 40 lines the log stays quiet (hw.c `log_unmapped`).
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
- 12 code overlays, all loaded at 0x00f20000, one at a time: 005f1996 dktitle.x, 0066621e dkmovie.x,
  014e1866 xl_limit.x, 0fe8bc12 xs_dh_break.x, 000a239a wm.x (world map), 000728ea gb.x (gummi garage), and the summons
  01ec96da xs_dumbo.x, 01ed52a2 xs_bambi.x, 01d13cbe xs_genie.x, 00fe0c82 xs_tink.x, 01c1e3ca xs_mushu.x, 01fc61ae xs_simba.x.
- World numbers: 0 dh, 1 di, 2 dc, 3 tw, 4 aw, 5 tz, 6 po, 8 al, 9 lm, 10 nm, 11 he, 12 pi, 13 pp, 15 pc, 16 ew.

## Program

- ELF at 0x100000, code to 0x26d0f8 plus one function to 0x26d128. gp 0x48d3e0, bss to 0x66ce98.
- `regen.sh`: main program, 12 overlays, then the main program again with functions only an overlay points to.
- `runtime/main.c` `ov_current` tells which overlay is in memory by its first words (`gen/ovtab_*.c`).
- Now: world 0x2b6568, map 0x2b656c, room 0x2b6570, story state 0x2b6574, main state 0x2b6220 (3 = play).
- Scene scripts: syscall table 0x3d3070, room threads from 0x3869f0, summon threads from 0x3bd640 (848 bytes each).
- Interrupt enable: fn 26af98 restores EIE with mtc0 Status (kernel.c `cop0_write`).
- Pads: libpad2 / libdbc over DBCMAN (sids 80000900, 8000091b), done in `runtime/pad.c` `dbc_*`.
- Sound: LIBSSL.IRX (Square's driver, sid 0x11) is recompiled at IOP 0x40000; LIBSD is replaced by the runtime.

## Tools

- `python -I tools/eedis.py ../disc/SLUS_203.70 -f <addr>` shows a function, `--xref <addr>` its users.
- `python -I tools/irxdis.py ../disc/<module>.IRX` shows an IOP module.
