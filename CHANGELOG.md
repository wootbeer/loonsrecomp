# Changelog

## Next version (not released yet)

### Added

- **CHD disc images**. Besides `.iso` and `.xiso`, the game files can come
  from a compressed `.chd` image (made with MAME's `chdman createdvd`
  or `createcd`);
  Loons' comes to about four fifths of the `.iso` (its movies and music
  barely compress).
- **Mono output** (Settings, Audio), besides stereo, headphones and 5.1.
- **Night mode** (Settings, Sound): Low or High brings loud moments down
  and quiet ones up, for playing at low volume. Off by default.
- **Head size** (Settings, Sound): fits the 3D sound to a smaller or larger
  head, mostly for headphones. The default is the Xbox's own.
- **7.1 output**: 3D sounds beside you play from the side speakers, which
  the Xbox does not have. Not heard on real 7.1 speakers yet.
- **Spatial output** (Windows): the 7.1 sound through whichever spatial
  sound is on in Windows (Sonic, Dolby Atmos or DTS); stereo if none is.
  Not tried on a Windows PC yet.
- **16:10** (Settings, Display, Aspect ratio): fills a Steam Deck's screen,
  between 4:3 and 16:9.
- **Stereoscopic 3D** (Settings, Display, 3D / VR; experimental): side by
  side, side by side for VR headsets, or red/cyan glasses, with depth and
  pop-out settings. The HUD stays at the screen's depth, and the F1 menu
  shows in each eye. Anti-aliasing is off while it is on.

### Changed

- **Sound as the Xbox makes it**: the sound chip's resampling, volume curve
  and smooth volume changes; the reverb and the speakers' crosstalk run
  from the game's own DSP image; 3D sounds with Doppler and the Xbox's HRTF.
  The listener's position, direction and speed now take effect together,
  once a frame, as on the Xbox.

### Fixed

- **Controls**: closing the menu no longer undoes a button just changed for
  players 2-4, or who plays which controller. Leaving Assign players without
  pressing anything keeps the players as they were.
- **A controller that disconnects** (an empty battery) no longer moves the
  other players' controllers to other players.
- **With several controllers**, the button that closes the menu no longer
  reaches the game.
- **Importing a disc image** checks all of it before the game files already
  there are replaced: a damaged image leaves them alone.
- **Sound** starts by itself once a device is there, if there was none when
  the game started; spatial sound comes back with its device.
- **Android**: the game pauses while the app is in the background and goes on
  where it was when you come back. It used to run on out of sight.
- **Android**: coming back to the app during a match could crash it.
- **Windows**: the log works in a folder with accents or other scripts in its
  name.
- Game files next to the program are found on a first start, also with the
  launcher. The settings line in the log has the sound, cheats and
  multiplayer settings.
- **Bloom** no longer washes out the players' portraits in the HUD.
- **Text in the menus and the game**. All of it was missing: the game
  writes its text's vertices straight into the GPU's command stream, and
  those were never drawn.
- **Music in the levels**. Each level's music cues failed to load, so
  levels had no music, only the menus.
- **Characters jittering in play and in the attract demo**. The game timed
  each step by a clock that ran on while a frame waited to be shown, so the
  steps came out uneven; they now follow the Xbox's 60 Hz display.
- **Pieces of the game's code that were left out**. Where the recompiler
  misread where a function began, or cut one in two, calls into it did
  nothing: among them the sound streams' refill, a weapon's model (which
  could freeze the attract demo) and the drawing of one kind of object.
- **The Toontonic V2 level** was unwatchable: the camera never moved from
  an empty corner, one of its functions being among those left out.
- **"Press START to continue" over the arcade's high scores** after every
  arcade game: the game, back at its menus, took the controller for
  unplugged.
- **A rare hang on a black screen when the game restarts itself**, which it
  does after every match: a thread left from before the restart could take
  a lock the restarted game then waited for.
- **Shadows were solid black**. They darken the ground to about 70 %, as on
  the Xbox. Anything else drawn without a texture took on the texture of
  whatever was drawn before it, too.
- **Freezes at the end of a loading screen**.
