# Silent Hill Origins for PS Vita

A native PS Vita port of *Silent Hill Origins* (PSP). The game's program is statically recompiled from MIPS to C and
built as a Vita application. The graphics are native: the game draws straight to the Vita GPU through our own
RenderWare driver, at 960×544 with 4× MSAA, at up to 60 FPS. Movies, music and movie sound are decoded by the Vita
itself. The game logic still runs as the game's own code, translated to C.

You need your own copy of the game: the USA PSP release (**ULUS10285**) as a `.iso` image. This repository holds only
our code. Everything that comes from the game is read from your image.

The port is made by **DoroSmasher**. The code was written with AI: **Claude Opus** (Anthropic) and **ChatGPT Sol**
(OpenAI), across the model versions that came out during development.

## Features

- **Native 960×544.** The scene is rendered at twice the PSP resolution, not upscaled. 4× MSAA on the main scene.
- **60 FPS.** Over a 222-point automated tour of the game the median frame is 16.68 ms, with 216 points at 55+ FPS.
  The opening truck scene runs at 60 FPS with the flashlight on, and fights hold 60.
- **The game's own look.** Flashlight, shadows, fog, film grain and brightness are matched to the original running
  on PSP hardware.
- **Free third-person camera.** Free orbits with the right stick with inertia, eases back behind Travis when he
  moves, L snaps it behind him, and it stays out of walls and ceilings. Scripted cameras (cutscenes, the peephole,
  grabs) stay the game's own.
- **Options in the game's own menus.** New Game and Extra Options get Camera (Classic / Free), Camera speed and Noise
  filter. Extra Options is open from the start; its original rows still unlock as in the original game.
- **Hardware movie decoding.** Story movies are decoded by the Vita's H.264 hardware decoder straight from the game's
  own movie files. Music and movie sound (ATRAC3 / ATRAC3plus) are decoded on the Vita.
- **PS2 extras** from your own PS2 copy (USA, SLUS-21731, or Europe, SLES-55147), each optional, ticked in the build window:
  - *Travis and weapons:* every costume, Travis carrying Alessa, the guns and the hand weapons, up to twice the
    triangles and 256×256 textures (Travis: 4442 triangles instead of 2133, with animated fingers and face);
  - *monsters:* the nurses, Momma, the straight jackets, Flauros, Ariel, the Butcher, Caliban, Carrion Mother,
    Carrion, Two-Back, Sad Daddy and the Invisible Man;
  - *cutscene characters:* Kaufman, Lisa, Alessa, Dahlia, Dr Grady and young Travis, with their fingers and faces;
  - *HD movies:* every story movie at 960×544, in sync with the PSP sound and subtitles.
- **One-click build on Windows.** `BUILD.bat` downloads its own tools and opens a window where you choose the images
  and the PS2 extras; nothing is installed on the PC.
- **System integration.** The Vita's system language, the Vita's system fonts (`ScePgf`), save data with thumbnails
  in the Vita's save system.

## Install

1. Put the console's shader compiler at `ur0:data/libshacccg.suprx`.
   [ShaRKBR33D](https://github.com/Rinnegatamante/ShaRKBR33D) installs it in one step.
   Every shader the game uses ships precompiled inside the package, so in normal play the compiler never runs. It is
   the safety net: if a shader is ever missing from the package or fails its integrity check, the game builds it on
   the spot instead of crashing.
2. Build the package from your image (below).
3. Install `work/FOR_VITA/SilentHillOrigins.vpk` with VitaShell.
4. Copy the folder `work/FOR_VITA/ux0/data/sho_native` to `ux0:data/` on the Vita. It holds your image as
   `game.iso` and, if you chose them, the PS2 models and HD movies.

## Build

The easy way (Windows 10 or 11, internet, about 1 GB for the tools and a few GB for the build):

1. On this page: **Code → Download ZIP**. Unpack it to a folder with a short path, for example `C:\SHO`.
2. Put your image of the game (PSP, USA, ULUS10285, `.iso`) into that folder, next to `BUILD.bat`.
   A translated or patched image of this version can be used too, with no guarantee that it works.
   Optional: the PS2 image (USA, SLUS-21731, or Europe, SLES-55147, `.iso`), and `livearea_art.zip` from the
   [release page](../../releases) for the LiveArea pictures.
3. Double-click `BUILD.bat`. A window opens: it finds the images in the folder (or choose them), and with the PS2
   image you tick what to take from the PS2 version: Travis and weapons, monsters, cutscene characters, HD movies.
   It shows what the build will contain. Press **Build**.

The first run downloads Python, Zig and VitaSDK into the `tools` folder there (portable: nothing is installed, each
download is checked against its SHA-256); the HD movies also download FFmpeg. The result is in `work\FOR_VITA`, with
`WHAT_IS_INSIDE.txt` and `HOW_TO_INSTALL.txt`. Building again with other PS2 choices does not compile the game again.

### Manual build

Requirements: Windows, Python 3.11+, [VitaSDK](https://vitasdk.org) (`VITASDK` set, or `--sdk`),
[Zig](https://ziglang.org).

```
python builder/sho_builder.py --iso "<ULUS10285>.iso" --work <empty folder> --zig <path to zig.exe>
```

The builder:

1. checks the image: the disc ID, and whether the game's program is the original one (changed code needs
   `--allow-modified`);
2. recompiles the game's program into C (`builder/make_game_code.py`);
3. reads the movie table from the image (`builder/make_movie_table.py`);
4. reads the debug menu's zone tables from the image (`extract_debug_zones.py`);
5. builds the Vita executable and package (`vita_game/build.py`);
6. puts the result in `<work>/FOR_VITA`.

A build takes about 10 minutes. Add `--ps2-iso <SLUS-21731 or SLES-55147 image>` to also build the PS2 models
(`ux0:data/sho_native/ps2/ps2pack.bin`, standard library only).

The LiveArea pictures come as a separate archive, `livearea_art.zip`, on the release page. Put it in the repository
folder (or pass `--art <path>`) and the builder puts the pictures into the package; without it the package gets
placeholder pictures.

The PS2 movies (the window's "PS2 movies in HD" box) are made by their own tool (Python and
[FFmpeg](https://ffmpeg.org) with libx264):

```
python builder/make_ps2_movies.py --ps2-iso "<SLUS-21731 or SLES-55147>.iso" --psp-iso "<ULUS10285>.iso" --out <folder> [--plan]
```

It prints its plan, checks both images, converts every story movie to the PSP movie's exact picture count and
writes `MANIFEST.txt` with each source, command and hash. Copy `<folder>/ux0/data/sho_native/movies_hd/` to the Vita
(about 206 MB). A movie with a file there plays in HD, the rest play as on the PSP.

## How it works

### Recompiled game code

[psprecomp](https://github.com/sp00nznet/psprecomp) translates every MIPS instruction of the game's program into C,
which is compiled for the Vita's Cortex-A9. The game's memory is a host block with the PSP's address layout. Firmware
calls are dispatched by NID to C handlers (I/O, threads, display, audio, save data). Disc reads come from your image.

### Native code on top

The recompiled program is the base. Replaced with Vita code are the graphics driver (VRW, below; it also skins the
characters on the GPU), movie decoding on the Vita's H.264 hardware, music and movie sound decoding, and the free
camera. Each replacement is checked against the original's behaviour on the device and switched in piece by piece.

The rest of the game (its logic, physics, animation, the player) is still the game's own code: recompiled, or
rewritten in C that works directly on the game's data in its memory. Such C rewrites are faster, but they are the
game's code in another language, not native Vita subsystems.

### VRW: a Vita RenderWare driver

The game is built on RenderWare. Instead of emulating the PSP's graphics chip, VRW replaces RenderWare's platform
driver, the way RenderWare games were moved between consoles:

| Layer | Job |
|---|---|
| Game and RenderWare | Gameplay, scene traversal, animation, render requests (recompiled original code). |
| Game adapter (`vita_game/vrw_game.c`) | Reads the game's RenderWare objects (camera, rasters, materials, geometry, bone palettes) and hands plain values to the driver. |
| Core (`vita_game/vrw/`) | Textures, meshes, render state, caching and a frame description in the driver's own types. No PSP code, no Vita API. |
| Vita backend (`vita_game/vrw_gxm/`) | GPU memory, textures, shaders, passes and presentation through GXM. |

Models and textures live in GPU memory (CDRAM) from load time. Shaders are our own Cg programs, shipped precompiled.

### Threads

Applications get three of the Vita's four cores. CPU0 and CPU2 run the game's threads, CPU1 builds and submits each
frame to the GPU, and the movie decoder and helper work share CPU2.

## State of the code

The port works, but much of the code still needs refactoring before it is pleasant to read or change:

- Native code reads and writes the game's data by raw addresses and field offsets, not through named structures.
- Comments often refer to internal build labels (`vrw210`, `fab44`, `P78`) and to notes that are not in this
  repository.
- Many experiments are still in the tree behind build switches that are off, and the old renderer (ngx/ngu) is still
  compiled although the VRW driver replaced it.
- Parts of the native code are attached to the generated game code by text patches (`vita_game/prepare_*.py`) instead
  of plain C files.

The cleanup goes step by step; each step is checked to compile to the same machine code.

## Repository layout

| Path | Contents |
|---|---|
| `BUILD.bat` | The one-click build: fetches the tools and opens the build window (`builder/window.ps1`). |
| `builder/` | The PC builder and its steps (`easy_build.py` behind the window, `sho_builder.py` the game build). |
| `vita_game/` | The Vita application: native subsystems, HLE, build script. |
| `vita_game/vrw/`, `vita_game/vrw_gxm/` | The RenderWare driver (core and GXM backend). |
| `vita_game/frame_mc/` | Camera, including the free camera (`cam3p.inc`). |
| `vita_gxm/` | GXM support code. |
| `gpu/` | Graphics backend code from last-raven-recomp. |
| `repo/` | The psprecomp recompiler and runtime. |
| `third_party/` | GPU profiler headers. |
| `licenses/` | Licence texts of third-party work. |

The full story of the port, with measurements, mistakes and what worked, is in [PORT_JOURNEY.md](PORT_JOURNEY.md).
What changed in each version: [CHANGELOG.md](CHANGELOG.md).

## Licence

MIT, see [LICENSE](LICENSE). Third-party parts keep their own licences (the FFmpeg ATRAC decoders are LGPL-2.1), see
[THIRD_PARTY.md](THIRD_PARTY.md). *Silent Hill* is a trademark of Konami; this is a fan project.

## Credits

- **DoroSmasher**: the port, its direction, testing on real hardware, and the LiveArea icon.
- **Claude Opus** (Anthropic) and **ChatGPT Sol** (OpenAI): code, research and analysis, working with DoroSmasher.
- **Sam Barlow and the Climax team** for *Silent Hill Origins*: a good Silent Hill made for a handheld, on a short
  schedule.
- **morluto**: [REA](https://github.com/morluto/rea), the reverse-engineering toolkit nearly all of our native work
  started from. Its decompilation of the game's program showed us what each function does before we rewrote it.
- **Kotcrab**: [ghidra-allegrex](https://github.com/kotcrab/ghidra-allegrex), the PSP CPU module for
  [Ghidra](https://github.com/NationalSecurityAgency/ghidra) behind that decompilation.
- **The PPSSPP team** (Henrik Rydgård and contributors): [PPSSPP](https://github.com/hrydgard/ppsspp), the reference
  for how the PSP behaves, and the investigation of this game's rendering in
  [Silent Hill Origins – graphics investigation](https://github.com/hrydgard/ppsspp/issues/16126), which mapped out
  its flashlight, shadow and depth tricks.
- **sp00nznet**: [psprecomp](https://github.com/sp00nznet/psprecomp), the PSP recompiler and runtime this port is
  built on.
- **Sifayne**: the Last Raven fork of psprecomp ([Sifayne/psprecomp](https://github.com/Sifayne/psprecomp)) and
  [last-raven-recomp](https://github.com/Sifayne/last-raven-recomp), whose runtime work and graphics backend we
  took.
- **moonlessformless**: [PS2 Cam Acolyte](https://github.com/moonlessformless/ps2_cam_acolyte). Our free camera
  takes its "Modern Controls" camera for Silent Hill Origins as the base and extends it. BSD-3-Clause, notice in
  [licenses/ps2_cam_acolyte-BSD-3-Clause.txt](licenses/ps2_cam_acolyte-BSD-3-Clause.txt).
- **Rinnegatamante**: [ShaRKBR33D](https://github.com/Rinnegatamante/ShaRKBR33D), which installs the console's
  shader compiler our shaders are compiled with.
- **shoui520**: [psp2-cex-gpues4-prof](https://github.com/shoui520/psp2-cex-gpues4-prof), the GPU profiling headers.
- **FFmpeg** developers: [FFmpeg](https://ffmpeg.org) ATRAC3 / ATRAC3plus decoders.
- **aap**: [librw](https://github.com/aap/librw), the reference for the PS2 RenderWare geometry format.
- **Psycrow101**: [Blender-3D-RW-Anm-plugin](https://github.com/Psycrow101/Blender-3D-RW-Anm-plugin), the reference
  for the PS2 animation format.
- **Sean Barrett**: [stb](https://github.com/nothings/stb).
- **Jean-loup Gailly and Mark Adler**: [zlib](https://zlib.net).
- **VitaSDK** team: [VitaSDK](https://vitasdk.org).
