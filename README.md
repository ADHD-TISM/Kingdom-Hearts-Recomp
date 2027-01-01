# Kingdom Hearts Recomp

> **Work in progress. No release yet.** The game plays from New Game through the
> opening movie, the Dive to the Heart and its boss, to the first free play on
> Destiny Islands. Later parts are not tested.

A native Windows build of **Kingdom Hearts** (PlayStation 2, 2002, USA,
SLUS-20370). The game's own program is translated to C and compiled for the PC.
It is not an emulator: the game code runs natively, and a small runtime stands in
for the PS2 hardware. Graphics run on your GPU through OpenGL or Vulkan.

**No game data is included.** You need your own copy of the game. The build reads
the code from your disc image and generates the C sources on your PC.

## State

| Part | State |
|---|---|
| Boot, logos, title screen, New Game menu | Works |
| Opening movie | Works |
| Dive to the Heart: weapon choice, fights, crate and door puzzle | Works |
| Destiny Islands dream, fourth platform | Works |
| First boss, scenes after it, start of Destiny Islands | Works |
| Everything after that | Not tested |
| Controllers | Xbox pads are read. Other pads need `SDL3.dll` next to `kh.exe`; not tested by hand |
| Sound | Runs without dropouts; not judged by ear |
| Saving and loading | Works at the first save point |

## Building

Tools: Git Bash, Python 3, and clang (llvm-mingw) on the PATH. The disc image must
be the USA version 1.01 (SLUS-20370), as an `.iso`.

    sh khrecomp/tools/setup.sh "<your image.iso>"
    sh khrecomp/build.sh
    khrecomp/build/kh.exe --image "<your image.iso>" disc

The first command extracts the boot files to `disc/` and writes the C code to
`khrecomp/gen/`. Do not share either folder: they hold the game's own code.

`khrecomp/NOTES.md` has the technical notes and the open items.

## Credits

The runtime started as a copy of the
[Primal Recomp](https://github.com/ADHD-TISM/Primal-Recomp) runtime. Third-party
code is listed in `khrecomp/THIRD_PARTY_LICENSES.txt`.

Kingdom Hearts is a trademark of its owners. This project is not affiliated with
or endorsed by Disney, Square Enix or Sony.

## License

MIT. See `LICENSE`. It covers only the code in this repository. It grants no rights to
Kingdom Hearts or any other game data, which is not included.
