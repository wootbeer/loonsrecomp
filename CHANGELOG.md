# Changelog

## Next version (not released yet)

### Added

- **CHD disc images**. Besides `.iso` and `.xiso`, the game files can come
  from a compressed `.chd` image (made with MAME's `chdman createdvd`);
  Loons' comes to about four fifths of the `.iso` (its movies and music
  barely compress).
- **Mono output** (Settings, Audio), besides stereo, headphones and 5.1.

### Changed

- **Sound as the Xbox makes it**: the sound chip's resampling, volume curve
  and smooth volume changes; the reverb and the speakers' crosstalk run
  from the game's own DSP image; 3D sounds with Doppler and the Xbox's HRTF.

### Fixed

- **Text in the menus and the game**. All of it was missing: the game
  writes its text's vertices straight into the GPU's command stream, and
  those were never drawn.
- **Music in the levels**. Each level's music cues failed to load, so
  levels had no music, only the menus.
