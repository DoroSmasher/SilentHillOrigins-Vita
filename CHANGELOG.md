# Changelog

Versions follow [Semantic Versioning](https://semver.org): `0.x` while the port is in development.

## [Unreleased]

### Fixed
- Free camera: part of a room was drawn black from some angles (the Sanitarium mezzanine). The game hides the
  parts of a level its own fixed cameras can't see; with the free camera everything in view is drawn.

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
