# Current state

Bring-up. The repository was set up from Mad Dash Recomp (v0.1.0, itself
from Orta Recomp): launcher, game-file picker (ISO or folder), F1 menu,
settings, renderer, mixer, crash reports, Android project and the 48
xboxrecomp patches (51 now), renamed for Loons (`LoonsRecomp`, `loonsrecomp.ini`,
`LOONS_*`, `loons_*`). Facts about the game: `docs/loons-facts.md`.

The USA `default.xbe` (IG-006, XDK 4531) recompiles (16,929 functions, 70
C files) and the whole thing builds and links on Linux. On the owner's
clean disc image (an earlier one was damaged, `docs/loons-facts.md`) the
title boots and draws: the Infogrames, WB, Warthog and intro movies, the
title screen, and after it the attract demo (character intros in the
spotlight, then a level played by the computer, e.g. the saloon), with
nothing dropped, with sound: the movies' (Bink), the title music, and the
demo's 3D effects and ambience. Matches, menus and saves were played with
scripted input, not by hand with a controller yet.

## How it fits together

- `tools/recomp.py`: the USA `default.xbe` (or the ISO) -> `gen/`. Title ID
  49470006, one known dump hash and the section layout (kept in step with
  `src/xbe.c`). `.data`, `BINKDATA` and `DOLBY` are excluded from the code
  sweep. `tools/loons_seeds.json`: the functions only reached through
  pointers that the sweep missed (none left unresolved in the first 200 s);
  patch 0049 keeps an observed seed the sweep had already fallen back into
  step at, and 0051 (as corrected in Orta Recomp, its 0050) keeps a start
  behind a switch's tables and closes loops cut in two. After changing it,
  compare `functions.json`, not only the stub count: that also falls when a
  real function is cut. The 42 targets still stubbed (`gen/recomp_stubs_unresolved.c`)
  are all switch tables or strings read as code. A start only a pointer
  leads to is also taken right after a `jmp` (a thunk's end); no other
  pointer in the data sections leads to code that is not a function.
- Hooks carried from Mad Dash are in `#if LOONS_PARKED` blocks, which
  `recomp.py` skips (`strip_parked`): they hook nothing until re-found in
  Loons and taken out. Comments inside them, and in the rest of
  `src/hle/`, describe Mad Dash unless they say Loons.
- Re-found in Loons (`src/hle/d3d_hle.c`, its header lists them): the
  frame clock, CreateDevice, Clear, Swap, KickOff, the state tables
  (render states shifted from 3925: simple 0-82, deferred +1, complex +2),
  the push-buffer ring (device +0x24/+0x28), and the draw path. Loons draws
  through the API, so each draw hook first runs the library's own state
  flush (`CDevice::SetStateVB`/`SetStateUP`, `draw_prepare`) and reads the
  methods it wrote; a created vertex shader's program is followed through
  SET_TRANSFORM_EXECUTION_MODE/PROGRAM_START. New for Loons:
  DrawVerticesUP (the movies), SetPixelShaderConstant (the title screen),
  SetViewport clipped to the target (Loons asks for 0x80000000 square).
  `src/hle/dsound_hle.c`: DirectSound, from Orta Recomp's (4928 is laid
  out as 4531) with Mad Dash's, Orta's and GunValkyrie's Xbox-accurate
  sound: the chip's resampler, gain curve and glides, the game's own DSP
  image run for the reverb (effect 2) and crosstalk (effect 3), the I3DL2
  conversion recompiled, Doppler, HRTF taps, default headroom; volumes
  above 0 dB silent as on the APU (`docs/loons-facts.md`). Stereo, mono,
  headphones, 5.1, 7.1 or Windows' spatial sound (`src/audio/spatial.c`)
  out; night mode, head size. `src/hle/input_hle.c`:
  XInitDevices, XGetDevices, XGetDeviceChanges,
  XInputOpen/Close/GetState, XInputGetCapabilities, XInputSetState.
- Still parked: Begin/EndPushBuffer and LoadVertexShaderProgram (not seen
  in Loons), DrawVerticesUP with a vertex program (logged, not drawn), the
  call-trace hooks (`d3d_calltrace.c`, regenerate with
  `tools/gen_d3d_calltrace.py --symbols build/xdk_symbols.txt`), and Mad
  Dash's game hooks (`stream_wait.c`, `bink_diff.c`, the text hooks in
  `d3d_hle.c`).
- Extras done: skip logos (`src/guest/logos.c`), widescreen 16:10, 16:9, 21:9
  Hor+ (`src/guest/widescreen.c`: the camera recompute and its projection;
  the HUD squeezed back, whole-screen pictures pillarboxed in
  `d3d_hle.c`); frame interpolation in play only; cheats Unlock levels
  and Unlock extras (`src/guest/unlocks.c`: the answers where the game
  reads its progress, the save untouched; the level select shows every
  level open, and one chosen there plays and is won); Vibration (0-100 %, the
  game's own rumble); our own icon (`tools/make_icon.py`: a gold star in
  a film ring); bloom at Concept of Love's values (a cel-shaded picture
  like JSRF's: the ink lines are triangles, not lines, so they scale and
  interpolate as the rest). HUD Edges (Mad Dash's) is not offered;
  stereoscopic 3D (Orta's: `stereo_pass` in `renderer.c`, `stereo.frag`;
  `LOONS_STEREO_DEBUG=1` shows what is flat and the depth), not seen in a
  headset or on a 3D screen yet. Orta's three save files are not needed:
  the game has four slots of its own.
- `src/assets.c`: a game folder needs `default.xbe` and `StartUp` (the
  disc's layout, `docs/loons-facts.md`), and refuses a damaged extraction
  (warthog.bik not starting with "BIK").

## Next

1. New `[ICALL] Failed to resolve VA` lines in play: add each to
   `tools/loons_seeds.json` as `"observed": true` and recompile.
2. Play it with a controller on Windows: menus, a match, every level (all
   15 ran as the attract demo with no failed calls: `LOONS_LEVEL`,
   `docs/loons-facts.md`, Levels; 5-14 also as an unattended 1up match,
   three of them looked at up to the restart question; all seven arcade
   minigames too, `docs/loons-facts.md`, Menus, and the 14 inside
   matches: `LOONS_GIZMO`; the ending and credits; and 17 wins
   in a row through the challenges, with their saves and unlocks: `LOONS_WIN`);
   compare with the console for missing effects (fog, lights; views
   drawn into textures go through SetRenderTarget, hooked, but no level
   played here used one) and sound (stream completion
   events and callbacks are recorded, not signalled; cones, obstruction
   and occlusion not done).
3. Local multiplayer works (headless): Down then A on the main menu is
   the multiplayer select; players 2-4 join with Start on their pads, the
   match is one shared screen with a portrait per corner. At 16:9 the
   camera widens and the portraits stay in proportion; interpolation pairs
   the scene (the portraits, as in 1up, are not paired: shown as drawn).
   Local multiplayer is on by default (keyboard and the first pad player
   1, the next pads players 2-4). Still to do: a listening test of the
   new sound against a console; 7.1 on real speakers; spatial sound and
   LSFG untried (Windows only). To reach a level unattended:
   `LOONS_INPUT_SCRIPT`
   with Start at frames 300, 600, 900, then A every 150 frames.
4. Android (`android/README.md`): the release APK builds (arm64, with
   Turnip through libadrenotools and Lossless Scaling, which Orta leaves
   out there for its GPU cost); never run on a device yet. Touch buttons
   are labelled as the pad.

## Testing

- Cloud: lavapipe (`apt-get install mesa-vulkan-drivers`),
  `SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy`, `--game-dir DIR
  --boot --log FILE`; gdb (`thread apply all bt`) on a stuck run. The
  `LOONS_*` debug switches (`LOONS_FAST`, `LOONS_SCREENSHOT`,
  `LOONS_CAPTURE`, `LOONS_INPUT_SCRIPT`, `LOONS_D3D_TRACE`...) come from
  Mad Dash and need the D3D and input hooks.
- XDK names: build Cxbx-Reloaded's XbSymbolDatabase from a local clone and
  run its unit-test binary on your own XBE (`XbSymbolDatabaseUnitTest
  default.xbe --out build/xbsdb -i no`); the .ini it writes has every
  symbol. Sorted into `build/xdk_symbols.txt`; never commit either.
- Before pushing C changes, check that they build for Windows:
  `x86_64-w64-mingw32-gcc -fsyntax-only` on the changed files.
