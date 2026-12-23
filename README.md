# Loons Recomp: Loons: The Fight for Fame (2002 Xbox) Recompiled and Port

You will need the game files from a licensed copy in order to play it.

A native PC port of Loons: The Fight for Fame, made by statically
recompiling the Xbox game with [xboxrecomp](https://github.com/sp00nznet/xboxrecomp),
with graphics, audio and input of its own on [SDL 3](https://libsdl.org).

Unofficial, and not affiliated with the rights holders. **No game data is
included.** You need your own copy of the game to play this.

**Early work in progress: not playable yet.** The game is recompiled and
the port is being brought up; there is no release yet.

Planned for Windows, Linux and Steam Deck first, then Android.

## Planned features

The same set as our other Xbox ports (Orta Recomp, Mad Dash Recomp):

- Higher resolutions, widescreen, anti-aliasing and anisotropic filtering
- Smooth motion above 60 fps (frame interpolation), and Lossless Scaling
  frame generation with your own copy of Lossless Scaling (PC and Android)
- Color correction, CRT look and bloom
- Local multiplayer for up to 4 players, with each controller assigned to
  a player
- Controllers with vibration, keyboard and mouse, every button rebindable
- Sound as the Xbox makes it: 3D positional sound with Doppler and HRTF,
  the reverb and crosstalk run from the game's own DSP image; stereo,
  mono, headphones, 5.1, 7.1 or Windows' spatial sound; a master volume and a night mode
- Cheats and extras, skip the boot logos, an FPS counter, fullscreen
  (Alt+Enter), portable by default, every setting on the command line
- Easy setup: point the launcher at your disc image or game folder
- Crash and freeze reports written to a log

## Game Files

You need Loons: The Fight for Fame (USA), either:

- a disc image (`.iso`, `.xiso`, or a compressed `.chd` made with
  `chdman createdvd`), or
- a folder with the extracted game (`default.xbe` and the rest of the disc).

default.xbe SHA-256:
fec25a661765321e40b3b346eb3aa219c5f7151d147f29ed7878f4b5a022c492

## Building

See [BUILDING.md](BUILDING.md).

## Credits

- [xboxrecomp](https://github.com/sp00nznet/xboxrecomp) by sp00nz and
  contributors: the recompiler and the Xbox kernel layer this port runs on
- [SDL](https://libsdl.org): windowing, graphics, audio and input
- [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk) (MIT) and
  [DXVK](https://github.com/doitsujin/dxvk)'s shader compiler (zlib), through
  `lib/lsfg` from BattleTanx: Global Assault Recompiled: Lossless Scaling
  frame generation
- [SPIRV-Headers](https://github.com/KhronosGroup/SPIRV-Headers) (MIT), for
  building that
- [libadrenotools](https://github.com/bylaws/libadrenotools) (BSD-2-Clause):
  custom GPU drivers on Android
- [glslang](https://github.com/KhronosGroup/glslang) (BSD and others, see
  its license): the game's vertex programs made into GPU shaders of their own
- [libchdr](https://github.com/rtissera/libchdr) (BSD-3-Clause, with
  LZMA SDK, miniz, Zstandard and dr_flac): CHD disc images
- Built on our own Mad Dash Recomp, Orta Recomp and Concept of Love

## License

The project's own code is GPL-3.0; see [COPYING](COPYING). Third-party
licenses are in [licenses/](licenses). The game itself remains the property
of its rights holders.
