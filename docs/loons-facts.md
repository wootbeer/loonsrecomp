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

## Data on the disc (from the XBE's strings, not a listing)

`video\`, `music\` (`music\general`, `music\sqes`, per-level folders such as
`music\templeloons`), `sfx\` (per film genre: epic, sci-fi, titanic, spy,
western, adventure, horror, monster; `sfx\general`, `sfx\sgsetups`),
`subtitles\<language>\`, `FrontEnd\` (Gallery, Avi), `Levels\`,
`characters\` (bugs, daffy, sylvester, taz, godzilla...), `Packed\`,
`Packed_Aligned\`, `PickupsNew\`, `HODdpcs\`, `ScriptEvents\`. A real
listing is wanted to confirm (for `src/assets.c`'s folder check).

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
