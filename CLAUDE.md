# Loons Recomp: notes for Claude sessions

Static recompilation of Loons: The Fight for Fame (Xbox, NTSC-U,
Infogrames/Warthog, 2002) on xboxrecomp, SDL3 throughout so the same code
later runs on Android. Set up from Mad Dash Recomp (wootbeer/maddashrecomp,
itself from Orta Recomp, wootbeer/ortarecomp): its launcher, game-file
picker, F1 menu, renderer, mixer, Android project and kernel patches,
renamed. Those were built on Concept of Love (JSRF, wootbeer/conceptoflove):
read its `docs/porting-another-title.md` once for the plan and the lessons.

**Start each session by reading `docs/STATE.md` (one page).** Do not read
`gen/` wholesale: generated C is ~2M lines; grep it for one function by
address or name instead.

## Rules

- **Nothing from the game is ever committed**: no XBE, ISO, extracted files,
  generated C, screenshots, captures, listings, symbol lists, match reports
  or hashes beyond the dump hashes in `src/xbe.c`/`tools/recomp.py`. Players
  supply their own game files. Check `git status` before every commit. No
  personal names, paths or emails in anything committed.
- **Never edit generated C.** Fix the lifter (patch in `patches/xboxrecomp/`,
  to send upstream), the inputs to `tools/recomp.py`, or override a function
  in `src/guest/` or `src/hle/`. Regeneration must stay deterministic.
- **xboxrecomp patches must not overlap.** `recomp.py` and CMake decide a
  patch is applied with `git apply --reverse --check`, one patch at a time.
  To change lines an earlier patch added, edit that patch instead.
  There are 48 now, all as Mad Dash Recomp's: 0001-0043 Orta Recomp's
  (0023 extended there with the boot generation for 0047), 0044-0048 found
  in Mad Dash.
- **Third-party projects** (Cxbx-Reloaded and its XbSymbolDatabase, xemu,
  other ports): facts only, no code. Symbol databases and listings are read
  from a local clone at run time, never committed. Our own GPL code from
  Mad Dash Recomp, Orta Recomp, Concept of Love and our other ports may be
  copied.
- Graphics/audio/input are ours, on SDL3 (GPU API, audio, gamepad);
  xboxrecomp is used for the recompiler and the kernel layer only. No
  NV2A/APU emulation.
- Linux and Steam Deck too, though the owner tests on Windows only: game
  files and folders found in any case, host paths with `/`, no
  Windows-only calls outside `#ifdef _WIN32`, files only in
  `loons_data_dir()`. Rules, what is in place and the release checklist:
  `docs/linux.md`.
- Accuracy over speed; keep fixes minimal and explain them in commit messages.
- Keep `docs/STATE.md` to one page: update it at the end of a session and
  move finished detail into `docs/archive/`. Facts about the game go in
  `docs/loons-facts.md`.

## Overriding game functions

`tools/recomp.py` passes every `.c` file under `src/` to the recompiler,
which reads these forms (literally, at the start of a line):

- `void sub_XXXXXXXX(void)` replaces the function for every caller, direct
  calls included. Declare `extern void sub_XXXXXXXX_gen(void);` to keep the
  original callable (wrapping).
- `void sub_XXXXXXXX_enter(void)` runs at the top of the generated function
  (no trailing comment on that line).

After adding or removing one, rerun `tools/recomp.py`. Guest registers are
`g_eax`... and memory is `MEM32(va)` from `gen/recomp_types.h`. Guest ABI:
stdcall, arguments at `g_esp+4+4n`. Name hooks by address; XDK API names in
comments are fine (public API, factual mapping). Put the API name in the
comment just above the function.

Hooks still at Mad Dash's addresses sit in `#if LOONS_PARKED` blocks:
`tools/recomp.py` skips those blocks, so they hook nothing until re-found in
Loons and taken out of the block.

## Porting from Mad Dash Recomp and Orta Recomp

Loons is **XDK 4531** (D3D8, DSOUND, XAPILIB, XGRAPHC, D3DX8 all 4531 QFE 1).
Mad Dash is 3936 (D3D8 3925), Orta 4928, JSRF 4134. Every `sub_XXXXXXXX`,
`_gen`, `_enter` and every data address carried over (`D3D__RenderState`,
`D3D__pDevice`, back-buffer surfaces, texture slots, `RS_ENCODE`) must be
re-found in Loons and the render-state indices re-derived from Loons' own
setters, never from another XDK's table. Before replacing a function, check
its `ret N` and argument use in Loons' own code. 4531's device and Swap are
shaped like Orta's 4928 (CDevice::KickOff, Swap(Flags)), so for D3D and
DirectSound, Orta Recomp's hooks are often the nearer model; Mad Dash's
carry the newer shared code (local multiplayer, push-buffer reader).

Sources of names, all read locally: Cxbx-Reloaded's XbSymbolDatabase built
from a local clone (its unit-test binary, run on the player's own XBE, writes
an .ini of XDK symbols; `build/xdk_symbols.txt` is that list sorted, never
committed), `tools/xbe_match.py` against another of our titles' XBEs,
disassembly (capstone). Loons uses Bink for its movies (`video\*.bik`), as
Mad Dash did, and links a WMA decoder (WMADEC section).

## Layout

- `tools/xbe_info.py`: identify an XBE (title ID, XDK build, sections)
- `tools/xbe_match.py`: functions shared with another XBE (Mad Dash, Orta,
  JSRF)
- `tools/recomp.py`: XBE/ISO -> `gen/` (xboxrecomp pipeline)
- `src/`: launcher, game-file picker, XISO reader, XBE identification
- `src/hle/`: Direct3D, DirectSound and input in place of the Xbox's
- `src/guest/`: bring-up of the recompiled title and Loons' own hooks;
  `program.c` routes the dispatch
- `src/gfx/`, `src/audio/`: renderer, launcher/menu overlay, mixer
- `tools/package.py`: release zip; `tools/make_icon.py`: the app icon
- `tools/check_menu_text.py`: run after changing menu labels, values or help
- `external/xboxrecomp`, `external/SDL`: pinned submodules

The owner tests on Windows (PowerShell, a Developer shell for the build),
in `C:\dev\loonsrecomp`. PC (Windows, Linux, Steam Deck) first; Android
after PC is solid, so keep everything SDL3 and out of Windows-only calls.
