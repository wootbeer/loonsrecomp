# Loons: The Fight for Fame: facts

What is known about the game itself, for the port. Addresses are the USA
release's (`default.xbe` SHA-256 fec25a66...c492).

## The executable

- Title: Loons - The Fight For Fame, title ID 49470006 (IG-006,
  Infogrames), North America, disc 0, version 1. Developed by Warthog.
  Retail XBE, entry 0x0001FAC7 (mainCRTStartup), kernel thunk 0x00286860.
- XDK 4531 QFE 1: XAPILIB, D3D8, XGRAPHC, LIBCPMT, LIBCMT, XBOXKRNL,
  DSOUND, D3DX8. (Mad Dash 3936, JSRF 4134, Orta 4928.)
- Sections: .text 0x00011000 (2.0 MB), D3D 0x0020D120, XGRPH 0x0021F240,
  BINK 0x00231680 (and BINK32/BINK32A/BINK16/BINK4444/BINK5551/BINKYUY2/
  BINK16MX/BINK16X2/BINK16M/BINK32MX/BINK32X2/BINK32M up to 0x00246F40),
  DSOUND 0x00246F40, WMADECXM 0x00265980, WMADEC 0x00266500, D3DX
  0x0027F280, XPP 0x0027F500, .rdata 0x00286860, .data 0x002E0B80,
  BINKDATA 0x0036E400, DOLBY 0x0037DB60, then the title/save images.
  `.data`, `BINKDATA` and `DOLBY` are excluded from the code sweep.
- Middleware: Bink (movies: `video\warthog.bik`, `video\intros\*.bik`,
  `Video\clips\...`), a WMA decoder (WMADEC sections; music is `.wav`
  under `music\` by name, so what uses WMA is not known yet).

## Data on the disc

About 2.2 GB: `default.xbe`, `StartUp\` (about 1 GB, most of it movies in
`StartUp\Video\`: the boot logos, the intro per language, `clips\`; also
FrontEnd, Music, Speech, Packed, LFXShaders, Fonts, SFX and text files
such as `fileallocsizes.txt`, the first file the title opens) and one folder
of about 150 MB per level: BB, GM, HH, JU, LZ, PL, SG, TT (each with its
own Video, Packed/Packed_Aligned, Speech, Music, SFX, Fonts). The XBE's
strings name paths below these (`sfx\<genre>`, `characters\<name>`...).

## Boot and file loading

- The title opens `D:\` paths under `StartUp\` itself (`D:\StartUp\...`).
  First `StartUp\fileallocsizes.txt`, then the LFX vertex shaders
  (`lfxshaders\*.xvu`), parameters, fonts, `frontend\english.txt`, the
  three StartUp packs, `HODdpcs\HODData.hod`, `frontend\fonts\yikes.dxb`,
  then the front end's `FrontEnd/SplashScreen` model.
- Asset loading: 0x001AF600 builds `d:\<name>.dxb` (0x001ADF10) and opens
  it (0x001AF4E0): the loose file first, else the packs (0x001AEE40). Not
  found while the loader thread's id (0x002E2438) is still -1, i.e. at
  start-up, it shows the disc error screen (0x001BF680), which ends in
  `jmp $` at 0x001BF8E3: a hang with the main thread spinning there.
- Packs (`Packed\*.dat`, opened by 0x001AF220): a 2048-byte text header,
  "N" then N pairs of name and offset lines; names are the packer's
  (`Z:\Packed_X.dxb`, `Z:\Packed_X_ResInfo.txt`) and are compared from
  the second character (`:\...`) with the `d:\...` path asked for.
  The `.dxb` (an MDXB0201 resource bundle) follows at 2048, the ResInfo
  text at the end.
- A damaged disc image seen (a rebuilt 2.37 GB XISO; folders extracted
  from it match it byte for byte). Its table lacks one file,
  `StartUp\FrontEnd\Gallery\The_Temple_of_Loon.dds` (one sector), whose
  data is still there; from `StartUp\FrontEnd\Gallery` on
  (sector 563,990) its file table points one sector before each file's
  data, while folder listings sit where the table says, over the last
  sector of the file before them (77 files lose their tail, a few bytes to
  2 KB; `StartUp\FrontEnd\HighScores\AllowedLetters.txt` and
  `StartUp\LFXShaders\YellowRed.dxb` are lost whole). Sector 0 of an
  affected pack is then another file's tail or a folder listing, so the
  game finds nothing in its packs and stops on the error screen.
  `src/assets.c` refuses such a copy (warthog.bik must start with "BIK").
  Read one sector on, the rest is intact (Bink sizes match the table).
  A good image: 4,521 files, every movie, sound, pack and texture starting
  with its header where the table says, no overlaps.

## XDK functions (XbSymbolDatabase on the USA XBE)

Direct3D: D3D_g_pDevice 0x0021ED90 (the device itself is static at
0x0021C290), D3D_g_RenderState 0x0021EFB8, D3D_g_DeferredTextureState
0x0021EDB8, D3D_g_DeferredRenderState 0x0021F104, D3D_g_Stream 0x0021BF88;
device offsets m_SwapCallback 0x2440, m_VBlankCallback 0x2444,
m_VerticalBlankEvent 0x2448, m_VertexShader 0x380.
BlockUntilVerticalBlank 0x0020F140 (`ret`), Direct3D_CreateDevice
0x002107D0 (`ret 0x18`), Clear 0x00215A10 (`ret 0x18`), Swap 0x0021A390
(`ret 4`), CDevice::KickOff 0x0020EA10 (thiscall, `ret`; registers pointer at
device +0x2278, synchronous flag 0x0021EDA8), D3D_BlockOnTime 0x0020EBB0
(`ret 8`). The rest: `build/xdk_symbols.txt`.

Render targets: the back buffers are at device +0x207C (three slots;
GetBackBuffer 0x0020F850, `ret 0xc`, hands them out). SetRenderTarget
0x0020F320 (`ret 8`), CopyRects 0x0020F980 (`ret 0x14`). The game draws
into a texture only through 0x001AD110 (cdecl: index into the table at
[0x00334D48]+0x14, 0x34 bytes an entry: width +0, height +4, texture
+0x1C; 0x200 goes back to the back buffer, with the depth surface it made
released). Its callers: 0x000A4D10 (a vtable method, 0x0029845C),
0x00178AD0 and 0x0019E2B0. At boot it copies the dashboard's persisted
picture (0x0020F170) to the back buffers with CopyRects (0x00019F28).

XAPI input: XInitDevices 0x0027F963, XGetDevices 0x00280658,
XGetDeviceChanges 0x0028067A, XInputOpen 0x0028034D (`ret 0x10`),
XInputClose 0x002803A3, XInputGetCapabilities 0x002803AF, XInputGetState
0x0028058C, XInputSetState 0x002805FB (`ret 8` each),
g_DeviceType_Gamepad 0x0027F534. The game's controller code is at
0x00059000-0x0005A600; it uses rumble (XInputSetState) and
XInputGetCapabilities.

DirectSound (DSOUND 4531, laid out as Orta's 4928: DSMIXBINS lists, the
full HRTF): DirectSoundCreate 0x00249E80 (`ret 0xc`), DirectSoundDoWork
0x00248214, DirectSoundUseFullHRTF 0x002470BE, the IDirectSoundBuffer_*,
IDirectSoundStream_* and CDirectSoundStream_* methods in
`build/xdk_symbols.txt`. Not named there, found from the game's call sites
(`this` is passed less 8, as the C wrappers do): IDirectSound_Release
0x0024708D, GetCaps 0x00247FE0, DownloadEffectsImage 0x00247FFC,
GetEffectData 0x00248023, SetEffectData 0x0024804A,
CommitEffectData 0x00248074 (once named CommitDeferredSettings), GetOutputLevels 0x0024808C (`ret 0xc`; once named SetMixBinHeadroom),
EnableHeadphones 0x00248E88, CommitDeferredSettings 0x00248EA4 (once named SynchPlayback), SetDistanceFactor
0x00249870, SetDopplerFactor 0x00249894, SetOrientation 0x002498B8,
SetPosition 0x00249902, SetVelocity 0x00249937, SetI3DL2Listener
0x0024996C, CreateSoundStream 0x00249BEB and CreateSoundBuffer 0x00249CC6
(`ret 0x10` both). The CDirectSoundStream vtable is 0x002C67C8 (constructor
0x002497A1); default mix bins 0x00247411 (3D: list 0x00264EBC, else by
channels / 2 from 0x002526A4); full-HRTF lookup 0x0024B38B (index
0x00263EF0, filter pairs 0x00252930); the 3D distance gain 0x0024AF97 (a
rolloff curve's points are linear gains). Loons' sounds: Bink's stereo
buffer (SetBufferData, Lock), mono 3D ADPCM buffers and streams (min
distance 1, max 4000, a one-point rolloff curve of 0) and the music and
speech streams; the game's fades (0x001AA180) can send volumes above 0 dB,
which the APU takes as silence. XWaveFileCreateMediaObject 0x0024823D and
the WMA decoder stay recompiled.

The sound path as the console has it (checked offline, not by ear):
- The DSP image, StartUp/SFX/xaudiodsp.bin, holds 4 effects: 0 sends FL
  and FR to bins 16-17; 1 bin 29 to FL/FR; 2 the I3DL2 reverb (1211 code
  words, 554 state, scratch 0x5CC60; dwI3DL2ReverbIndex, the image's first
  word, is 2); 3 the crosstalk, bins 6-9 to FL FR BL BR. Our reverb runs
  effect 2's state; against its code in tools/dsp56k_sim.py the impulse
  response is within 1.7e-5 (error energy -32 dB), one frame later.
- The crosstalk (effect 3): each corner straight through, less
  c[n] = 0.924 c[n-1] + 0.0585 y_other[n-11] from its pair; our C matches
  the DSP to 1e-6.
- The I3DL2 conversion is the library's own, recompiled: 0x00250C70
  (thiscall), from CommitDeferredSettings' 0x002482CB through 0x0024BF78;
  0x00250784's second pass is gated by 0x0026512C, 0 and never written.
- Default headroom 600 mB unless the flags have 0x82000 or 0x10
  (0x00249573). SetMixBinVolumes changes only bins the voice feeds
  (0x002473EC). Pitch 0x0024C882; Doppler 0x0024B2C9 with the speed of
  sound 342 (0x00252928), as 4928's. Volumes: the library keeps lVolume
  less headroom (0x0024752C) and writes -(volume + bin) * 64 / 100,
  unsigned, at most 0xFFF (0x0024CE80).
- The fold programs: mono loads Y 0-4 = 0.5, 0.7071, 0.5, 0.3536, 0.3536
  (0x00384720 on), stereo 0.7071 twice (0x00384A28 on), as 3936 and 4134.
- HRTF taps are 8-bit minifloats (sign 0x80, exponent bits 4-6), /2048.
- 3D settings: a setter's last argument with bit 0 (DS3D_DEFERRED) only
  stores the value; else a voice's setter works out that voice
  (0x002475A5), a listener's everything (0x002482CB: the listener
  0x0024BF78, then each voice), which is also CommitDeferredSettings.
  Starting a voice works it out (0x0024DEB0). DirectSoundDoWork
  (0x0024C138) commits nothing. Loons defers all the listener's settings
  and commits at the end of its update (0x001A0A30, every frame of a
  match); of its sounds' SetPosition calls 98 in 100 apply at once.
- Loudness in a match, stereo, over a moment (10 ms up, 400 ms down):
  median -26.5 and -26.1 dB in two levels, the music alone -28.4. Night
  mode's middle (mixer.c, NIGHT_MIDDLE) is -26.
- Level music: each cue (music\general\expectant 1-8, tension, pickup,
  win, loss, hit; the level's jingles) is an object loaded at level start
  by 0x001A82E0, each with its own ADPCM stereo stream (126 in Draculoon's
  level), fed 0x4800-byte packets by 0x001A8080 from five shared slots of
  three (buffers at [0x0031A2E4], statuses 0x0031A294, owners 0x0031A2D0).
  The update (0x001A8630) gives a slot back when GetStatus' PLAYING
  (0x10000) clears. 4531's GetStatus (0x0024EEA3): 1 while a packet is
  free; PLAYING, or PAUSED (0x20000) with STARVED (0x40000) when dry.
  Errors go through 0x001A3E90 (an HRESULT).

## Camera

- Recompute 0x001ABF30 (thiscall): viewport ints +0..+0xC (x0 y0 x1 y1),
  width +0x10, height +0x14, mode +0x18 (1: height from the width at the
  viewport's shape; 2: the reverse), near +0x1C, far +0x24. It sets the
  centre +0x110/+0x114, pixels per unit +0x118/+0x11C (viewport size *
  near / size), 2*near/size +0x144/+0x148, half the viewport +0x14C/+0x150,
  and the projection +0x48 with 0x001BAE90 (cdecl: out, fov, aspect =
  viewport height / width, near, far; m[0] = aspect*cot(fov/2), m[5] =
  cot(fov/2)), called from 0x001AC09E, then hands it on (0x001ACB80).
- Front end: one camera, width 400, height 300, near 10. In a level: width
  about 12.5, near 10 (a vertical field of view of about 50 degrees). Two
  recomputes a frame.
- 0x001BAE90's other callers, 0x000EDEBA (the aspect from a texture's
  size) and 0x001B25DB (aspect 1.57), are views drawn into textures.
- The title screen and the movies are whole-screen opaque textured 2D
  quads; the menus a whole-screen movie behind 3D.

## Text

- MDUniFont::RectDrawString is 0x00064BC0; it lays out a string and calls
  0x001B7AE0 (thiscall), which reaches each font page's glyph run through
  0x00061F10 and the page's vtable +0x28: 0x001B63F0.
- 0x001B63F0 sets the texture and FVF 0x1C4 (XYZRHW, diffuse, specular,
  one texture coordinate set) and then writes the vertices into the push
  buffer itself: BeginPush (0x0020E9E0), SET_BEGIN_END 5 (triangles),
  INLINE_ARRAY (0x40C01818: 48 dwords, six vertices), SET_BEGIN_END 0,
  EndPush (0x0020EA00). No draw call is made, so the push buffer reader
  draws the inline arrays it finds (`nv_inline`, d3d_hle.c).

## Progress (unlocks)

- The profile, 0x3A4 bytes at 0x002F5CF0, is what savegame.dat keeps
  (three copies after a 0x18-byte signed header). Saving copies it into
  the slot buffer (0x000676A0) and writes it (0x001BC1D0).
- Its progress object at 0x002F5F38: +0x00 a byte per level open (five
  at first; finishing level n opens 5 + n, 0x00066E00), +0x10 per group
  of levels open (7; read by 0x00066E70), +0x17 per group finished,
  +0x1E per level finished, +0x28 per special feature unlocked (7; read
  by 0x00066F00), +0x38 rewards, ten dwords per group (-1: none; counts
  per group 3, 8, 9, 10, 10, 10, 10 at 0x0028C4CC). Reset 0x00066D50.
- The level select reads the level bytes inline in 0x00085160 (the
  poster list) and 0x00085D80 (its input).

## Menus (for scripted runs)

The main menu is four clapboards; A on the first (Start at frames 300,
600, 900, A at 1050) is the 1up character select, Down then A the
multiplayer one, where each other port joins with Start. A 4-player match
unattended: `LOONS_INPUT_SCRIPT="300:start:5,600:start:5,900:start:5,
1000:down:5,1150:a:5,1600:2start:5,1700:3start:5,1800:4start:5,1950:a:5,
2050:2right:5,2150:2a:5,2250:3right:5,2350:3right:5,2450:3a:5,2550:4left:5,
2650:4a:5,2900:a:5,3200:a:5,3500:a:5,3800:a:5,4100:a:5"` (one line, no
spaces): in play from about frame 6000.

The main menu's reel: 1up, 4up, Arcade, Special Features, Options (Down
goes on; it takes presses from about frame 1200). Arcade is the seven
"supergizmos" on their own (Funky Disco, Bully Bikes, Temple Run, Alien
Invasion, Sub Warz, Spy Hawk, Under Siege, in that order; the cheat Unlock
extras opens them): `1300:down:5,1500:down:5`, A at 1700, 1950, 2200 and
2450, Right n times from 2900, 100 frames apart, then A. The screen's
choice, 0x0007C9E0, sets the level the minigame is in, its index
(0x002F5AA8) and "minigame only" (0x002F2C51). Leaving one reboots the title (HalReturnToFirmware
with launch data) into the menus.

In a match, levels 0-13 have theirs as an object at [0x002FD074], its state
at +0x1C: 0 not armed, 1 armed, 2 starting, 3 the set-up scene, 4 played, 5
its end, 6 done (the match goes on). The level's ACME script starts it by
0x00174180(_, player), with the player's meter (+0x344) over 198 of 200 and
another player's not empty. `LOONS_GIZMO=n` starts it for player 1 after n
frames of play (with a small n the match's "Action!" stays over it). All 14
start, end and go back to the match.

## Levels

The level id is 0x002E479C, an index into the folder names at 0x002E22D0:

| id | folder under `Levels\` | id | folder | id | folder |
|---|---|---|---|---|---|
| 0 | h_house | 5 | jungle | 10 | G(r)eek Myths |
| 1 | h_house2 | 6 | smash_n_grab | 11 | Glooniator |
| 2 | barroom brawl | 7 | LicenceToLoon | 12 | toontonic |
| 3 | HighLoon | 8 | planet_loons | 13 | Toontonic_V2 |
| 4 | TempleOfLoon | 9 | 2001_Space_Loonacy | 14 | WBLot |

The level select sets it (0x00085F68); the attract demo picks one of the
first five at random (0x0006A465). Both then call 0x0006D530(8, menu), the
front end's change to the match. `LOONS_LEVEL=n[,n...]` puts other ids
there (`src/guest/level_select.c`): with `LOONS_INPUT_SCRIPT="300:start:5"`
the demo, which starts at about frame 4200 and lasts some 1500 frames,
plays any level unattended. Not together with wins in a 1up challenge: a
level the challenge does not list has no next one (0x00011A40), and after
the reboot the title opens `Packed_Aligned\Packed_HOD.dat` without the
level's folder and crashes.

`LOONS_WIN=n` makes player 1 win each match after n frames of play: the
match (`this` 0x002E20E8) checks each frame for a last one standing
(0x00013CB0) and calls 0x00013760(winner): +0x34 = 1 (2: player 1 lost),
+0x38 the winner. The end screen hands it to 0x00011A80, which goes to the
challenge's next level or unlocks (0x00066E00). Each win saves and reboots
the title.

The ending: the King of Hollywood challenge (the tenth poster, 0x002F5A70 =
9; 15 levels) won at WBLot (14) by player 1. 0x00013930 plays
`LZ\Video\outro <language>.bik`, then `credits.bik` (0x00013E90, state +4:
3, 4, 5), then "You've completed the Challenge!" over the movie's last
picture, which the game itself draws. To see it: the cheat Unlock levels,
Right nine times on the posters, `LOONS_LEVEL=14 LOONS_WIN=400`.

## The frame

A match's frame, on the screen itself: a clear, the scene (about 200-350
vertex-program draws), glows and shadows as screen-space draws that write no
depth, subtitles as ones that do, then a clear of the depth and the HUD, the
players' heads in it as 3D models. 3D and bloom end the scene at that clear
(`stereo_find_view`).

## The clock

- Clock object 0x002F30A8: +0 the step in ms, +4 the total; updated by
  0x0002C360. Animation clock in ms: 0x001AB1A0. Both read
  QueryPerformanceCounter through 0x0001DBB5. The port answers those
  callers from the count of vertical blanks (`sub_0001DBB5`,
  `src/hle/d3d_hle.c`), so a step is a whole number of 1/60 s, as on a
  console whose Swap waits for the display. `LOONS_CLOCK_TRACE=1` logs it.
- The attract demo is played by the computer; there is no recording, so
  uneven steps change how it goes.

## Loading screens

- Two threads: 0x000198D0 (a picture; state 0x002F2C40, stopped by
  0x000199F0) and 0x00019E40 (3D; state 0x002F2C80, stopped by 0x00019530).
  The stop sets the state to 1 and spins, with no kernel call, until the
  thread sets 2. They are the only loops in the program that spin on a word
  another thread writes (`src/guest/stream_wait.c`).

## Materials and textures

- Material manager at [0x00334D50], materials of 0xC8 bytes, applied by
  0x001B0B20: byte 1 is the number of texture stages, stages past it get no
  texture and COLOROP DISABLE. Current material id 0x002EBF78.
- Texture manager at [0x00334D48]: +4 + 4 s is stage s's texture id, -1
  none; bound by 0x001AFF80.
- SetTexture(s, NULL) writes only the stage's CONTROL0 = 0; offset and
  format keep the last texture's values.

## Shadows

- Stencil volumes (0x0012C370), then 0x0012C630 darkens the marked pixels
  with one screen-covering triangle: XYZRHW|DIFFUSE, 0xFFB0B0B0, blend
  DESTCOLOR/ZERO, no texture. In 0x0012D2E0's passes.

## Weapons

- Preloaded with the level by 0x000E8210. The Sasparilla's: 0x0016BFA0
  tail-jumps to 0x0016ADC0, which loads its model into 0x002FC7F0; thrown
  objects are made from it by 0x0016AE80. Without the model the object
  list walk at 0x0002B840 never ends.
