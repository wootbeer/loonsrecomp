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

XAPI input: XInitDevices 0x0027F963, XGetDevices 0x00280658,
XGetDeviceChanges 0x0028067A, XInputOpen 0x0028034D (`ret 0x10`),
XInputClose 0x002803A3, XInputGetCapabilities 0x002803AF, XInputGetState
0x0028058C, XInputSetState 0x002805FB (`ret 8` each),
g_DeviceType_Gamepad 0x0027F534. The game's controller code is at
0x00059000-0x0005A600; it uses rumble (XInputSetState) and
XInputGetCapabilities.

DirectSound: DirectSoundCreate 0x00249E80, DirectSoundDoWork 0x00248214,
DirectSoundUseFullHRTF 0x002470BE, the IDirectSoundBuffer_*,
IDirectSoundStream_* and CDirectSound* methods in `build/xdk_symbols.txt`.
Not named by XbSymbolDatabase (find by disassembly):
IDirectSound_CreateSoundBuffer, DirectSoundCreateStream, IDirectSound_Release,
the listener setters, DownloadEffectsImage.
