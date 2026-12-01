# Third-party code and credits

This repository is MIT-licensed (see `LICENSE`), except for the parts listed here, which keep their own licences.
Nothing in this repository comes from the game: the game's code and data are read from the player's own image
at build time (see `README.md`).

| Part | Where | Licence | Origin |
|---|---|---|---|
| psprecomp runtime and recompiler (`allegrexrecomp`) | `repo/` | MIT (`repo/LICENSE`) | [sp00nznet/psprecomp](https://github.com/sp00nznet/psprecomp), via the Last Raven fork [Sifayne/psprecomp](https://github.com/Sifayne/psprecomp); see `repo/FORK-NOTES.md`. Changed for this port. |
| Older recompiler snapshot used for function seeds | `builder/seeds_v1/` | MIT (same as `repo/LICENSE`) | Earlier revision of the same psprecomp recompiler. |
| Graphics backend pieces from Last Raven | `gpu/` | MIT (`gpu/LICENSE.last-raven`) | [Sifayne/last-raven-recomp](https://github.com/Sifayne/last-raven-recomp); see `gpu/PROVENANCE.md`. |
| FFmpeg ATRAC3 / ATRAC3plus decoders | `vita_game/third_party/ffmpeg_atrac/` | **LGPL-2.1-or-later** (`COPYING.LGPLv2.1`) | [FFmpeg](https://ffmpeg.org) 7.1, `libavcodec/`, files unmodified; `sho_ffshim.*` and the small compatibility headers were written for this port. See `vita_game/third_party/ffmpeg_atrac/README.md`. |
| stb_image | `vita_game/third_party/stb_image.h` | MIT or public domain (`vita_game/third_party/LICENSE`) | [nothings/stb](https://github.com/nothings/stb) by Sean Barrett |
| zlib 1.2.3 (inflate only) | `vita_game/third_party/zlib123/` | zlib licence (header of `zlib.h`) | [zlib](https://zlib.net) by Jean-loup Gailly and Mark Adler |
| psp2-gpuprof headers | `third_party/psp2-gpuprof/` | MIT (`third_party/psp2-gpuprof/LICENSE`) | [shoui520/psp2-cex-gpues4-prof](https://github.com/shoui520/psp2-cex-gpues4-prof), commit recorded in `PROVENANCE.json` |

## LGPL note (FFmpeg)

The FFmpeg decoder files are compiled into the game's executable (`eboot.bin`). They are used by
`vita_game/atrac_track.c` (music, ATRAC3) and `vita_game/movie_at3p.c` (movie sound, ATRAC3plus), and also by
`vita_game/audio_atrac.c` and `vita_game/sound309.c`. Their source is in this repository, unchanged, under
LGPL-2.1-or-later, and the rest of the program's source is public too, so anyone can rebuild the executable
with a changed or newer FFmpeg decoder (replace the files and rebuild). The built package carries the licence text
as `licenses/ffmpeg-lgpl-2.1.txt`.

## Work we built on (no code copied)

- **Free camera**: based on the "modern controls" camera of
  [PS2 Cam Acolyte](https://github.com/moonlessformless/ps2_cam_acolyte) by **moonlessformless** (BSD-3-Clause).
  We took its design and numbers (turn speed, pitch limits, camera offsets) as the base and extended it:
  it is written again as native Vita code in the game's camera path, with a wall test, a re-centre and a switch
  in the New Game screen (`vita_game/frame_mc/cam3p.inc`).
  Its copyright notice and licence are kept in `licenses/ps2_cam_acolyte-BSD-3-Clause.txt`.
- **Shaders**: the precompiled shader programs (`vita_game/*bundle*.inc`, `vita_game/vrw_gxm/vrw_shader_bundle.inc`)
  are our own shaders, compiled on the console with its shader compiler `libshacccg.suprx`, installed with
  [ShaRKBR33D](https://github.com/Rinnegatamante/ShaRKBR33D) by Rinnegatamante (GPL-3.0; the tool is not part of
  this repository).
- **References used for documentation only** (no code taken): PPSSPP (hrydgard/ppsspp), PSPSDK (pspdev/pspsdk) and
  uOFW (uofw/uofw), cited in comments where a hardware or system detail was checked.

## External tools (not in this repository)

- [VitaSDK](https://vitasdk.org): compiler and libraries for the Vita build.
- [Zig](https://ziglang.org): C compiler used to build the recompiler on the PC.
- The Vita's own shader compiler `libshacccg.suprx` is needed on the console; it is not distributed here.
