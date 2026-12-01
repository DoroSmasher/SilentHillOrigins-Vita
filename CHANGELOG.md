# Changelog

Versions follow [Semantic Versioning](https://semver.org): `0.x` while the port is in development.

## [0.3.0] - 2026-12-01 (Beta 3)

### Added
- **One-click build.** Download the repository as a ZIP, put your image next to `BUILD.bat` and run it. Nothing to
  install: the first run downloads Python, Zig and VitaSDK into the `tools` folder there, each checked against its
  SHA-256. VitaSDK is the exact snapshot the release is built with.
- **A window for the build.** It finds the images in the folder (or you choose them) and checks each at once: a
  patched or translated ULUS10285 is refused before anything runs. With the PS2 image you tick what to take from
  the PS2 version: Travis and weapons, monsters, cutscene characters, HD movies. The window lists what the build
  will contain and shows the build log.
- **PS2 movies in HD from the window.** The box downloads FFmpeg 9.1 (checked by SHA-256) and converts the movies;
  no separate tool to run.
- `WHAT_IS_INSIDE.txt` in `FOR_VITA`: what this package holds, and which folders to delete on the Vita to go back
  to the PSP models or movies.

### Changed
- Building again with other PS2 choices does not compile the game again: the game, the PS2 models and the HD movies
  are made separately, each only when what it is made from has changed.

### Fixed
- Free camera: part of a room was drawn black from some angles (the Sanitarium mezzanine). The game hides the
  parts of a level its own fixed cameras can't see; with the free camera everything in view is drawn.
- Building from a fresh download of the repository stopped at a source check: git had changed the line ends of the
  files, so two sources no longer matched their SHA-256. Files are now stored byte for byte.

## [0.2.0] - 2026-12-01 (Beta 2)

### Added
- **Free third-person camera.** The right stick orbits with inertia; the camera eases back behind Travis half a
  second after he starts moving; L snaps it behind him; it stays out of walls and ceilings. Scripted cameras stay the
  game's own, and so do the crawl through the hole in the antique shop and Daddy's Room 500, which are too tight for
  an orbit.
- **Options in the game's own menus.** New Game and Extra Options get Camera (Classic / Free), Camera speed (five
  steps) and Noise filter (On / Off). Extra Options is open from the start; its original rows still unlock as in the
  original game.
- **More models from the PS2 version** (from your own PS2 copy, Europe SLES-55147), in three groups the builder can
  pick (`--ps2 travis,monsters,cutscene`):
  - *Travis and weapons:* every costume, Travis carrying Alessa, the guns and the hand weapons;
  - *Monsters:* the nurses, Momma, the straight jackets, Flauros, Ariel, the Butcher, Caliban, Carrion Mother,
    Carrion, Two-Back, Sad Daddy and the Invisible Man;
  - *Cutscene characters:* Kaufman, Lisa, Alessa, Dahlia, Dr Grady and young Travis, with the PS2 version's fingers,
    facial animation and arm poses in the cutscenes.
- **PS2 movies in HD:** `builder/make_ps2_movies.py` converts every story movie of your PS2 copy to 960×544, in sync
  with the PSP sound and subtitles.
- **LiveArea pictures** from a separate archive (`livearea_art.zip` on the release page, `--art`); without it the
  package gets placeholder pictures.

### Changed
- **The builder is fully open source**: plain Python and our C sources, nothing precompiled or closed.
- The models of the PS2 pack are chosen per mesh by texture names of their own, so a model shared with another
  character (Dr Grady's glasses, a costume's torch) no longer puts the wrong model on.

### Fixed
- The CLASSIC value of our Camera row in the New Game menu was drawn almost black.
- PS2 models: env-mapped textures were drawn see-through; some weapons were drawn with a wrong vertex layout.
- Kaufman's shoulders rose to his ears in his first cutscene with the PS2 model.

## [0.1.0] - 2026-11-25 (Beta 1)

The first public build: the game recompiled from your own PSP image, the native Vita renderer at 960×544 with 4×
MSAA and up to 60 FPS, hardware movie decoding, Vita system fonts, language and save data, and Travis from the PS2
version. Released as a closed builder, before this repository.
