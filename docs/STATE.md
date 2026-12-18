# Current state

Bring-up. The repository was set up from Mad Dash Recomp (v0.1.0, itself
from Orta Recomp): launcher, game-file picker (ISO or folder), F1 menu,
settings, renderer, mixer, crash reports, Android project and the 48
xboxrecomp patches, renamed for Loons (`LoonsRecomp`, `loonsrecomp.ini`,
`LOONS_*`, `loons_*`). Facts about the game: `docs/loons-facts.md`.

The USA `default.xbe` (IG-006, XDK 4531) recompiles (16,920 functions, 70
C files) and the whole thing builds and links on Linux. The owner's disc
image is damaged (files one sector off, `docs/loons-facts.md`); read one
sector on (cloud scratch copy, damaged tails zeroed, `wb.bik` replaced by
another movie) the title boots without a crash: loads its shaders, fonts,
text and packs, creates the device, opens controller 1, plays the
Infogrames, WB, Warthog and intro movies at 59.94 fps and goes on to the
front end. Nothing is drawn yet (draw path parked). A clean disc image is
still needed.

## How it fits together

- `tools/recomp.py`: the USA `default.xbe` (or the ISO) -> `gen/`. Title ID
  49470006, one known dump hash and the section layout (kept in step with
  `src/xbe.c`). `.data`, `BINKDATA` and `DOLBY` are excluded from the code
  sweep. No seeds yet (`tools/loons_seeds.json`).
- Hooks carried from Mad Dash are in `#if LOONS_PARKED` blocks, which
  `recomp.py` skips (`strip_parked`): they hook nothing until re-found in
  Loons and taken out. Comments inside them, and in the rest of
  `src/hle/`, describe Mad Dash unless they say Loons.
- Re-found in Loons (`src/hle/d3d_hle.c`): BlockUntilVerticalBlank,
  Direct3D_CreateDevice, Clear, Swap (4531 has Swap, as Orta's 4928; Mad
  Dash's 3925 ended frames with Present), CDevice::KickOff (Orta's shape,
  4531 offsets), D3D_BlockOnTime; D3D_g_pDevice and the vblank callback
  offset. `src/hle/input_hle.c`: XInitDevices, XGetDevices,
  XGetDeviceChanges, XInputOpen/Close/GetState, plus XInputGetCapabilities
  and XInputSetState (rumble; Loons uses both, Mad Dash neither) from Orta.
- Still parked: the whole draw path (render states, textures, vertex
  programs, draws, Begin/End, push-buffer reader), all of DirectSound,
  the call-trace hooks (`d3d_calltrace.c`, regenerate with
  `tools/gen_d3d_calltrace.py --symbols build/xdk_symbols.txt`), and Mad
  Dash's game hooks (`stream_wait.c`, `widescreen.c`, `unlocks.c`,
  `logos.c`, `bink_diff.c`). Data addresses outside parked blocks
  (`RS_BASE`, `TS_BASE`, `RS_ENCODE`, `VSH_SHADOW`, Mad Dash's game
  addresses in `d3d_hle.c`) are still Mad Dash's.
- `src/assets.c`: a game folder needs `default.xbe` and `StartUp` (the
  disc's layout, `docs/loons-facts.md`), and refuses a damaged extraction
  (warthog.bik not starting with "BIK").

## Next

1. Re-find the draw path (render states, textures, draws) in 4531 so the
   movies and menus show. Get a clean disc image from the owner.
   Expect `[ICALL] Failed to resolve VA` lines: add them to
   `tools/loons_seeds.json` as `"observed": true`.
2. DirectSound (DSOUND 4531): DirectSoundCreate 0x00249E80 and the methods
   XbSymbolDatabase names; find CreateSoundBuffer, DirectSoundCreateStream,
   Release and the listener setters by disassembly. 4531 is closer to Orta's
   4928 than to Mad Dash's 3936 (DSMIXBINS pointers rather than masks?
   check): compare both repos' `dsound_hle.c` before choosing a base.
3. The draw path: find out whether Loons writes NV2A methods itself (Mad
   Dash's push-buffer reader) or draws through the D3D API (Orta's path),
   then re-find SetRenderState_*/SetTextureState_*, SetTexture,
   SetStreamSource, SetIndices, Draw*, vertex shader and pixel shader entry
   points (all in `build/xdk_symbols.txt`), render-state indices from
   Loons' own setters.
4. Bink movies (`video\warthog.bik` at boot): Mad Dash's Bink fixes (patch
   0046 cpuid, 0048 movsx) are in; the movie's texture path (SetTexture
   hook) and DirectSound stream come with 2 and 3.
5. Then the extras, as Orta Recomp and Mad Dash Recomp have them:
   widescreen, frame interpolation, local multiplayer (4 players; the game's
   own split-screen/multiplayer to be learned), cheats, skip logos, sound
   packs or reverb as fits.
6. An app icon of our own (`tools/make_icon.py` still draws Mad Dash's paw
   print), Android (`android/`, renamed only, never built for Loons; touch
   labels are Orta's).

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
