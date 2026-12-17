# Changelog

Versions follow [Semantic Versioning](https://semver.org): `0.x` while the port is in development.

## [Unreleased]

### Fixed
- The first line of `boot.log` names the version of the port (`Silent Hill Origins Vita 0.3.0`). Until now every release
  had the same internal number there, `02.20`.

## [0.3.0] - 2026-12-15

### Fixed
- **Animations really move at 60 frames a second.** The picture was shown 60 times a second, but every frame moved the
  characters by a slightly different amount of time, so motion looked jerky even with the counter at 60. The game's
  step now follows the screen. The game also no longer runs about 3% too fast.
- A frame could reach the screen late when the sound was being mixed at that moment.
- Travis's shadow is redrawn every frame (it was every second frame, every fourth in a fight).

### Added
- The builder takes the USA PS2 disc (SLUS-21731) as well as the European one. The models come out identical; the HD
  movies are smoother from it: 30 pictures a second, as on the PSP, instead of 25.
- The builder accepts modified USA images (ULUS10285), fan translations for example. Changed files and texts build as
  usual. If the game's code was changed, the builder warns first: such a build may not work. `boot.log` names a
  modified image. Experimental: of the translations, only the Russian one has been tested so far.

## [0.2.1] - 2026-12-03

### Fixed
- The game stopped at start on some consoles: the shader compiler `ur0:data/libshacccg.suprx` was refused to the
  app (error 80010002) though it was there. The app is now built as unsafe homebrew, as Beta 1 was. If the first
  path still fails, the game tries `ur0:data/external/libshacccg.suprx`.
- A crash when going from Town Central to Town Central Return: while a location changes, the textures of both stay
  in video memory for a moment, about 34 MB, and the texture pool had 32 MB. The pool now has 38 MB, and a texture
  that still does not fit goes into regular memory instead of failing.

### Changed
- `boot.log` of a release build now keeps the start of the game (graphics, the shader compiler and its path,
  threads, sound) and any memory the game was refused, so a failed start can be read from it.

## [0.2.0] - 2026-12-01 (Beta 2)

Everything since Beta 1 (0.1.0, 25 November).

### Added
- **Open source.** The whole port is on GitHub under MIT: the Vita app, the RenderWare driver, the recompiler runtime
  and the builder, as plain Python and C. Nothing precompiled or closed.
- **One-click build.** Download the repository as a ZIP, put your image next to `BUILD.bat` and run it. Nothing to
  install: the first run downloads Python, Zig and VitaSDK into the `tools` folder there, each checked against its
  SHA-256. VitaSDK is the exact snapshot the release is built with.
- **A window for the build.** It finds the images in the folder (or you choose them) and checks each at once: a
  patched or translated ULUS10285 is refused before anything runs. With the PS2 image you tick what to take from
  the PS2 version. The window lists what the build will contain and shows the build log.
- **Free third-person camera.** The right stick orbits with inertia; the camera eases back behind Travis half a
  second after he starts moving; L snaps it behind him; it stays out of walls and ceilings. Scripted cameras stay the
  game's own, and so do the crawl through the hole in the antique shop and Daddy's Room 500, which are too tight for
  an orbit.
- **Options in the game's own menus.** New Game and Extra Options get Camera (Classic / Free), Camera speed (five
  steps) and Noise filter (On / Off). Extra Options is open from the start; its original rows still unlock as in the
  original game.
- **More models from the PS2 version** (from your own PS2 copy, Europe SLES-55147). Beta 1 had only Travis; now
  three groups to choose from:
  - *Travis and weapons:* every costume, Travis carrying Alessa, the guns and the hand weapons;
  - *Monsters:* the nurses, Momma, the straight jackets, Flauros, Ariel, the Butcher, Caliban, Carrion Mother,
    Carrion, Two-Back, Sad Daddy and the Invisible Man;
  - *Cutscene characters:* Kaufman, Lisa, Alessa, Dahlia, Dr Grady and young Travis, with the PS2 version's fingers,
    facial animation and arm poses in the cutscenes.
- **PS2 movies in HD:** every story movie of your PS2 copy at 960×544, in sync with the PSP sound and subtitles. A
  box in the window; it downloads FFmpeg 9.1 (checked by SHA-256) for the conversion.
- **LiveArea pictures** from a separate archive (`livearea_art.zip` on the release page); without it the package
  gets placeholder pictures.
- `WHAT_IS_INSIDE.txt` in `FOR_VITA`: what this package holds, and which folders to delete on the Vita to go back
  to the PSP models or movies.

### Changed
- Building again with other PS2 choices does not compile the game again: the game, the PS2 models and the HD movies
  are made separately, each only when what it is made from has changed.
- The models of the PS2 pack are chosen per mesh by texture names of their own, so a model shared with another
  character (Dr Grady's glasses, a costume's torch) no longer puts the wrong model on.

### Fixed
- Free camera: part of a room was drawn black from some angles (the Sanitarium mezzanine). The game hides the
  parts of a level its own fixed cameras can't see; with the free camera everything in view is drawn.
- PS2 models: env-mapped textures were drawn see-through; some weapons were drawn with a wrong vertex layout.
- Kaufman's shoulders rose to his ears in his first cutscene with the PS2 model.
- Building from a fresh download of the repository stopped at a source check: git had changed the line ends of the
  files, so two sources no longer matched their SHA-256. Files are now stored byte for byte.

## [0.1.0] - 2026-11-25 (Beta 1)

The first public build: the game recompiled from your own PSP image, the native Vita renderer at 960×544 with 4×
MSAA and up to 60 FPS, hardware movie decoding, Vita system fonts, language and save data, and Travis from the PS2
version. Released as a closed builder, before this repository.
