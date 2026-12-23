/*
 * DirectSound for Loons, replaced at its API.
 *
 * Carried over from Orta Recomp's src/hle/dsound_hle.c (first written for
 * JSRF), with Mad Dash Recomp's fixes (Bink's own buffer memory, 3D
 * streams, warm reboot). Re-addressed for Loons' DSOUND 4531 from
 * XbSymbolDatabase names and the game's call sites; every `ret N` checked
 * in Loons' own code. 4531 is laid out as Orta's 4928: mix bins are
 * DSMIXBINS lists ({count, pointer to {bin, volume} pairs}), the 3D
 * filters the full HRTF (DirectSoundUseFullHRTF).
 *
 * The title links the XDK's DirectSound library, which drives the Xbox's
 * MCPX audio processor directly. With no such hardware nothing it plays is
 * heard, so every DirectSound entry point the game (and Bink's audio) calls
 * is replaced here and routed to our mixer (src/audio/mixer.c). The
 * library's internals are then never reached. XWaveFileCreateMediaObject
 * (0x0024823D) and the WMA decoder stay the game's own: they only read
 * files and decode, into packets the game hands our streams.
 *
 * Conventions: each function is __stdcall. At entry g_esp points at the
 * return address and argument n is at g_esp + 4 + 4n. Each one pops the
 * return address and exactly the argument bytes the original's `ret N` did
 * (measured from the binary), and returns its HRESULT in g_eax.
 *
 * Objects handed to the game are small blocks of guest memory holding a tag
 * and our ids; the game treats them as opaque interface pointers.
 *
 * The DSP effects image (Loons' StartUp/SFX/xaudiodsp.bin) is not run as a
 * program: its I3DL2 reverb (effect 2) runs in C (src/audio/reverb.c) on
 * the effect's own state words and on DirectSound's own conversion of the
 * listener (the recompiled 0x00250C70); the rest of its chain, a crosstalk
 * canceller from the 3D bins to the corner speakers, is the mixer's
 * chain(). A 3D voice's I3DL2 room level is its reverb send; Doppler is
 * DirectSound's. Not run: the I3DL2 sources' HF, obstruction and occlusion
 * filters (the first call that sets one is logged), cones.
 *
 * LOONS_DSOUND_TRACE=1 logs the calls (2 also the polls and positions);
 * LOONS_HRTF=n sets the HRTF filters' scale (below).
 */

#include "recomp_types.h"

#include "audio/mixer.h"
#include "config.h"
#include "guest/guest.h"
#include "xbox_memory_layout.h"

extern recomp_func_t recomp_lookup(uint32_t xbox_va);

#include <SDL3/SDL.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARG(n)      MEM32(g_esp + 4 + 4 * (n))
#define RETURN(argbytes, hr) do { g_eax = (uint32_t)(hr); g_esp += 4 + (argbytes); return; } while (0)

#define DS_OK               0x00000000u
#define DSERR_INVALIDCALL   0x88780032u
#define DSERR_OUTOFMEMORY   0x8007000Eu

#define TAG_DSOUND  0x534F4450u     /* "PDOS" */
#define TAG_BUFFER  0x464F4450u     /* "PDOF" */
#define TAG_STREAM  0x53524450u     /* "PDRS" */

/* Buffer object layout in guest memory. */
#define OBJ_TAG     0
#define OBJ_VOICE   4
#define OBJ_REFS    8
#define OBJ_DATA    12   /* the buffer's memory: ours, or the game's (SetBufferData) */
#define OBJ_BYTES   16
#define OBJ_OWN     20   /* memory we allocated for it, freed with it */
#define OBJ_SIZE    32

/* Stream object layout: the library's vtable first (see "IDirectSoundStream"). */
#define STR_VTBL    0
#define STR_TAG     4
#define STR_VOICE   8
#define STR_REFS    12
#define STR_INDEX   16
#define STR_SIZE    32

static uint32_t the_dsound;

/* 3D state of DSBCAPS_CTRL3D buffers and DSSTREAMCAPS_CTRL3D streams, by
 * voice id (see "3D sound"). */
#define DS3DMODE_HEADRELATIVE 1
#define DS3DMODE_DISABLE      2
#define MAX_3D                1025    /* voice ids are 1..1024 */

static struct {
    float pos[3], front[3], top[3], rolloff;
    float vel[3], distance_factor, doppler;   /* Doppler only */
} listener = { {0, 0, 0}, {0, 0, 1}, {0, 1, 0}, 1.0f, {0, 0, 0}, 1.0f, 1.0f };

#define MAX_CURVE             32

static struct {
    bool  used;
    float pos[3], min_dist, max_dist;
    float vel[3], distance_factor, doppler;   /* Doppler only; factors 1 by default */
    uint32_t mode;
    uint32_t curve_n;               /* SetRolloffCurve's points, 0 for none */
    float curve[MAX_CURVE];
    int32_t direct, room;           /* SetI3DL2Source's levels, 100ths of a dB */
    bool  dirty;                    /* set, not yet worked out (see "Deferred settings") */
} src3d[MAX_3D];

static int trace_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *v = getenv("LOONS_DSOUND_TRACE");
        on = v && *v && *v != '0' ? SDL_atoi(v) > 1 ? 2 : 1 : 0;
    }
    return on;
}

#define TRACE(...) do { if (trace_on()) SDL_Log("dsound: " __VA_ARGS__); } while (0)
/* Polls and positions, thousands a second: LOONS_DSOUND_TRACE=2. */
#define TRACE_POLL(...) do { if (trace_on() > 1) SDL_Log("dsound: " __VA_ARGS__); } while (0)

static void note_once(const char *what)
{
    /* Each unimplemented feature is reported the first time it is used. */
    static const char *seen[64];
    for (int i = 0; i < 64; i++) {
        if (seen[i] == what)
            return;
        if (!seen[i]) {
            seen[i] = what;
            SDL_Log("dsound: %s used by the game (accepted, not implemented yet)", what);
            return;
        }
    }
}

/* A buffer's voice. */
static int voice_of(uint32_t obj)
{
    if (!obj || MEM32(obj + OBJ_TAG) != TAG_BUFFER)
        return 0;
    return (int)MEM32(obj + OBJ_VOICE);
}

/* A buffer's or a stream's voice. */
static int any_voice_of(uint32_t obj)
{
    int id = voice_of(obj);
    if (!id && obj && MEM32(obj + STR_TAG) == TAG_STREAM)
        id = (int)MEM32(obj + STR_VOICE);
    return id;
}

static uint32_t guest_alloc(uint32_t bytes)
{
    uint32_t va = xbox_HeapAlloc(bytes ? bytes : 4, 32);
    if (va)
        memset((void *)((uintptr_t)va + g_xbox_mem_offset), 0, bytes);
    return va;
}

/* A volume as the APU takes it: the library negates volume plus mix-bin
 * volume into an unsigned attenuation, 64ths of a dB capped at 0xFFF
 * (0x0024CE80), so anything above 0 dB wraps to the cap and is silent.
 * Loons' fades (0x001AA180) send such values when a fade's length is 0
 * (0x80000000 - 10000, from the division's infinity); as a gain they were
 * infinite and silenced the whole mix. */
/* A volume out of -10000..0 is silence: 4531 keeps lVolume less the
 * headroom (0x0024752C) and writes each route as the unsigned
 * -(volume + bin) * 64 / 100, at most 0xFFF (0x0024CE80), so a positive
 * or far negative one wraps to the cap. Loons passes such values from a
 * sound object's +0x24 (0x001A4B5E, 0x001AA262), which its setters clamp,
 * so it reads that field when it holds something else. */
static int32_t apu_volume(uint32_t v)
{
    int32_t s = (int32_t)v;
    return s > 0 || s < -10000 ? -10000 : s;
}

/* Mix bins from a DSMIXBINS: dwMixBinCount, then a pointer to that many
 * {dwMixBin, lVolume} pairs. With none, the library's defaults (0x00247411):
 * a 3D voice the crosstalk bins (6-9) and I3DL2 (10), list 0x00264EBC; else
 * by channels / 2 from the table at 0x002526A4: mono and stereo the front
 * pair, 4 channels the front and back pairs, 6 all six speakers. */
static int bins_from_list(uint32_t mb, bool positional, int channels, loons_voice_bin *bins)
{
    static const uint8_t xtlk[5] = { 6, 8, 7, 9, 10 };
    static const uint8_t order[6] = { 0, 1, 4, 5, 2, 3 };
    int n = 0;

    if (mb && MEM32(mb)) {
        uint32_t count = MEM32(mb) & 0xFF, pairs = MEM32(mb + 4);
        for (uint32_t i = 0; i < count && n < LOONS_MAX_VOICE_BINS && pairs; i++, n++) {
            bins[n].bin = MEM32(pairs + i * 8);
            bins[n].volume = apu_volume(MEM32(pairs + i * 8 + 4));
        }
        return n;
    }
    if (positional) {
        for (n = 0; n < 5 && n < LOONS_MAX_VOICE_BINS; n++)
            bins[n].bin = xtlk[n], bins[n].volume = 0;
        return n;
    }
    n = channels >= 6 ? 6 : channels >= 4 ? 4 : 2;
    for (int i = 0; i < n && i < LOONS_MAX_VOICE_BINS; i++)
        bins[i].bin = order[i], bins[i].volume = 0;
    return n;
}

/* A WAVEFORMATEX: PCM or Xbox ADPCM (0x0069). Returns its channel count;
 * the voice plays mono or stereo, others as `fallback`. */
static int read_format(uint32_t wfx, loons_voice_desc *vd, int fallback, const char *what)
{
    uint16_t tag = MEM16(wfx), bits = MEM16(wfx + 14), ch = MEM16(wfx + 2);

    vd->channels = ch == 1 ? 1 : ch == 2 ? 2 : fallback;
    vd->sample_rate = MEM32(wfx + 4);
    if (tag == 0x0069) {
        vd->format = LOONS_FMT_XADPCM;
        vd->samples_per_block = MEM16(wfx + 16) >= 2 ? MEM16(wfx + 18) : 64;
    } else {
        vd->format = bits == 8 ? LOONS_FMT_PCM8 : LOONS_FMT_PCM16;
        if (tag != 1)
            SDL_Log("dsound: %s format 0x%04x, treating as PCM", what, tag);
    }
    return ch;
}

static const char *format_name(const loons_voice_desc *vd)
{
    return vd->format == LOONS_FMT_XADPCM ? "adpcm" : vd->format == LOONS_FMT_PCM8 ? "pcm8" : "pcm16";
}

static void place_3d(int id, bool positional);

/* DirectSound's default headroom (0x00249573, from the buffer and stream
 * set-up alike, 0x00249768 and 0x00249A7D): 0 for a 3D voice (0x10) or
 * flags 0x82000, else 600 mB, 6 dB under the voice's volume until the game
 * sets its own (SetHeadroom). The same rule as 3936 and 4134. */
static void default_headroom(int id, uint32_t flags)
{
    if (id && !(flags & 0x82000) && !(flags & 0x10))
        loons_voice_set_headroom(id, 600);
}

/* ── IDirectSound ─────────────────────────────────────────────────────── */

/* DirectSoundCreate(pguid, ppDS, pUnkOuter) */
void sub_00249E80(void)
{
    uint32_t pp = ARG(1);

    if (!the_dsound) {
        loons_mixer_init();
        the_dsound = guest_alloc(OBJ_SIZE);
        if (!the_dsound)
            RETURN(12, DSERR_OUTOFMEMORY);
        MEM32(the_dsound + OBJ_TAG) = TAG_DSOUND;
    }
    MEM32(the_dsound + OBJ_REFS) += 1;
    if (pp)
        MEM32(pp) = the_dsound;
    TRACE("DirectSoundCreate -> 0x%08x", the_dsound);
    RETURN(12, DS_OK);
}

/* IDirectSound_Release(pDS). The device lives for the whole run. */
void sub_0024708D(void)
{
    uint32_t ds = ARG(0), refs = 0;
    if (ds && MEM32(ds + OBJ_REFS))
        refs = (MEM32(ds + OBJ_REFS) -= 1);
    RETURN(4, refs);
}

/* IDirectSound_GetCaps(pDS, LPDSCAPS) */
void sub_00247FE0(void)
{
    uint32_t caps = ARG(1);
    if (caps) {
        MEM32(caps + 0) = 192;      /* dwFree2DBuffers */
        MEM32(caps + 4) = 64;       /* dwFree3DBuffers */
        MEM32(caps + 8) = 2047;     /* dwFreeBufferSGEs */
        MEM32(caps + 12) = 0;       /* dwMemoryAllocated */
    }
    RETURN(8, DS_OK);
}

/* IDirectSound_CreateSoundBuffer(pDS, pdsbd, ppBuffer, pUnkOuter).
 * DSBUFFERDESC: dwSize, dwFlags, dwBufferBytes, lpwfxFormat, lpMixBins,
 * dwInputMixBin. */
void sub_00249CC6(void)
{
    uint32_t desc = ARG(1), pp = ARG(2);
    uint32_t flags, bytes, wfx, mixbins, obj, data = 0;
    loons_voice_desc vd;
    int id, ch = 1;

    if (!desc || !pp)
        RETURN(16, DSERR_INVALIDCALL);
    flags = MEM32(desc + 4);
    bytes = MEM32(desc + 8);
    wfx = MEM32(desc + 12);
    mixbins = MEM32(desc + 16);

    memset(&vd, 0, sizeof vd);
    vd.format = LOONS_FMT_PCM16;
    vd.channels = 1;
    vd.sample_rate = 48000;
    vd.positional = (flags & 0x10) != 0;    /* DSBCAPS_CTRL3D */
    if (wfx)
        ch = read_format(wfx, &vd, 1, "buffer");
    vd.bin_count = bins_from_list(mixbins, vd.positional, ch, vd.bins);

    if (bytes) {
        data = guest_alloc(bytes);
        if (!data)
            RETURN(16, DSERR_OUTOFMEMORY);
        vd.data = data;
        vd.bytes = bytes;
    }

    id = loons_voice_create(&vd);
    obj = id ? guest_alloc(OBJ_SIZE) : 0;
    if (!obj) {
        if (id)
            loons_voice_destroy(id);
        if (data)
            xbox_HeapFree(data);
        RETURN(16, DSERR_OUTOFMEMORY);
    }
    default_headroom(id, flags);
    MEM32(obj + OBJ_TAG) = TAG_BUFFER;
    MEM32(obj + OBJ_VOICE) = (uint32_t)id;
    MEM32(obj + OBJ_REFS) = 1;
    MEM32(obj + OBJ_DATA) = data;
    MEM32(obj + OBJ_BYTES) = bytes;
    MEM32(obj + OBJ_OWN) = data;
    MEM32(pp) = obj;
    place_3d(id, vd.positional);

    TRACE("CreateSoundBuffer flags 0x%x, %u bytes, %s %u ch %u Hz, %d bins -> 0x%08x (voice %d)",
          flags, bytes, format_name(&vd), vd.channels, vd.sample_rate, vd.bin_count, obj, id);
    for (int i = 0; i < vd.bin_count; i++)
        TRACE("  0x%08x bin %u volume %d", obj, vd.bins[i].bin, vd.bins[i].volume);
    RETURN(16, DS_OK);
}

/* DirectSoundUseFullHRTF() (called once during sound init): selects the
 * full HRTF tables, which apply_3d reads itself (hrtf_filters). Nothing to
 * set up; takes no arguments. */
void sub_002470BE(void)
{
    g_esp += 4;
}

/* DirectSoundDoWork(): the mixer runs on its own thread. The library's
 * finishes stopped voices (0x0024C138); it commits no deferred settings. */
void sub_00248214(void)
{
    g_esp += 4;
}

/* IDirectSound_CommitEffectData(pDS): sends the DSP the effect data set
 * with DSFX_DEFERRED (0x0024B8BC); ours is in place already. */
void sub_00248074(void) { RETURN(4, DS_OK); }

/* IDirectSound_GetOutputLevels(pDS, pOutputLevels, bResetPeakValues):
 * `ret 0xc`. The library copies the APU's 16 level words (DSOUTPUTLEVELS:
 * analog and digital peaks and RMS) from 0xFE85A6AC and clears them when
 * asked (0x00247375). Loons reads them once, for bars on a debug screen
 * (0x0008BC75 through 0x001A09B0); we have no meters: all zero. */
void sub_0024808C(void)
{
    uint32_t out = ARG(1);

    for (uint32_t i = 0; out && i < 16; i++)
        MEM32(out + 4 * i) = 0;
    RETURN(12, DS_OK);
}

/* IDirectSound_EnableHeadphones(pDS, fEnabled): our output setting decides
 * (Sound > Output). */
void sub_00248E88(void)
{
    TRACE("EnableHeadphones %u", ARG(1));
    RETURN(8, DS_OK);
}

/* ── DSP effects image ─────────────────────────────────────────────────
 * The title loads a DSP program (reverb and the like) and then reads and
 * writes its parameters by effect index. We return a descriptor whose state
 * segments are plain memory, so parameter traffic works, and record it.
 * The image is not run as a program: its I3DL2 reverb runs in C
 * (src/audio/reverb.c) on the effect's own state words and on DirectSound's
 * own conversion of the listener (the recompiled 0x00250C70); the rest of
 * its chain is the mixer's chain(). Loons' image (StartUp/SFX/
 * xaudiodsp.bin) has four effects: the reverb is effect 2, the index the
 * game passes in DSEFFECTIMAGELOC (dwI3DL2ReverbIndex). */

#define FX_COUNT       32
#define FX_STATE_BYTES 4096
static uint32_t fx_desc;

/* The reverb's state words, as the DSP's first frame leaves them (the part
 * DirectSound's conversion reads: words 0-0x45), or none. */
static uint32_t fx0_state[LOONS_REVERB_STATE_WORDS];
static bool fx0_loaded;

/* The reverb's state from the image: plain words in the file (only the
 * code is scrambled). Layout: 0x804 the code's size in words, 0x80C the
 * states', code from 0x818 and the states after it, then the effect table
 * (a count, a word, 32 bytes an effect: code offset and size, state offset
 * and size, in bytes). The reverb is the same effect as GunValkyrie's and
 * Mad Dash's effect 0: 1211 code words, 554 state words. */
static void load_reverb(uint32_t image, uint32_t bytes, uint32_t index)
{
    uint32_t code_w, state_w, tab, ent, off, size;

    if (!image || bytes < 0x818)
        return;
    code_w = MEM32(image + 0x804);
    state_w = MEM32(image + 0x80C);
    if (code_w > bytes / 4 || state_w > bytes / 4)
        return;
    tab = 0x818 + (code_w + state_w) * 4;
    if (tab + 8 > bytes || index >= MEM32(image + tab) || tab + 8 + 32 * (index + 1) > bytes)
        return;
    ent = tab + 8 + 32 * index;
    off = MEM32(image + ent + 8);
    size = MEM32(image + ent + 12);
    if (size != sizeof fx0_state || off > bytes || size > bytes - off) {
        SDL_Log("dsound: the DSP image's effect %u is not the reverb this build knows (%u bytes of state): no reverb",
                index, size);
        return;
    }
    for (int i = 0; i < LOONS_REVERB_STATE_WORDS; i++)
        fx0_state[i] = MEM32(image + off + 4 * (uint32_t)i);
    if (!loons_reverb_image_ok(fx0_state, LOONS_REVERB_STATE_WORDS)) {
        SDL_Log("dsound: the DSP image's effect %u is not the reverb this build knows: no reverb", index);
        return;
    }
    loons_mixer_reverb_image(fx0_state);
    /* What the effect's first frame writes before DirectSound reads it
     * back: its 31 buffer addresses (0x10 apart) and its 14 delay lines'
     * scratch bases, each after the last (the same code as Mad Dash's,
     * where it was checked in tools/dsp56k_sim.py; it also sets bit 0 of
     * word 4, which the conversion does not read). */
    for (int i = 1; i < 31; i++)
        fx0_state[0x0b + i] = fx0_state[0x0b] + 0x10 * (uint32_t)i;
    fx0_state[0x2a] = fx0_state[0];
    for (int i = 1; i < 14; i++)
        fx0_state[0x2a + 2 * i] = fx0_state[0x28 + 2 * i] + fx0_state[0x29 + 2 * i] + 1;
    fx0_state[4] |= 1;
    fx0_loaded = true;
    SDL_Log("dsound: the Xbox reverb loaded from the game's DSP image (effect %u)", index);
}

/* IDirectSound_DownloadEffectsImage(pDS, pvImage, dwSize, pImageLoc, ppDesc).
 * DSEFFECTIMAGELOC: dwI3DL2ReverbIndex, dwCrosstalkIndex. */
void sub_00247FFC(void)
{
    uint32_t pp = ARG(4), loc = ARG(3);

    TRACE("DownloadEffectsImage %u bytes at 0x%08x, image loc 0x%08x", ARG(2), ARG(1), loc);
    if (!fx0_loaded && loc && MEM32(loc) != 0xFFFFFFFFu)
        load_reverb(ARG(1), ARG(2), MEM32(loc));
    else if (!fx0_loaded)
        SDL_Log("dsound: the DSP image names no reverb: none");
    if (!fx_desc) {
        fx_desc = guest_alloc(8 + FX_COUNT * 32);
        if (!fx_desc)
            RETURN(20, DSERR_OUTOFMEMORY);
        MEM32(fx_desc) = FX_COUNT;
        for (int i = 0; i < FX_COUNT; i++) {
            uint32_t map = fx_desc + 8 + (uint32_t)i * 32;
            MEM32(map + 8) = guest_alloc(FX_STATE_BYTES);    /* lpvStateSegment */
            MEM32(map + 12) = FX_STATE_BYTES;
        }
    }
    if (pp)
        MEM32(pp) = fx_desc;
    RETURN(20, DS_OK);
}

/* The reverb's words for a listener, by DirectSound's own conversion run
 * as 4531's commit runs it (0x0024BF78, from CommitDeferredSettings): it
 * reads the reverb's state words 0-0x45 (0x118 bytes) into a buffer,
 * calls 0x00250C70 once (thiscall, plain `ret`; `this` holds a pointer to
 * the DSI3DL2LISTENER, the buffer follows it), sets bit 2 of word 4 and
 * writes the buffer's words 0x46 on (0x108 bytes, 66 words) back. The
 * conversion turns the delay lines' sizes itself (0x00250784); the commit's
 * second call of that is gated by 0x0026512C, 0 in the XBE and never
 * written, so the reverb decays as asked (as Orta's 4928, where
 * GunValkyrie's 4134 converts twice). */
static uint32_t conv_obj;   /* guest memory for it, and for the listener it reads */
static uint32_t i3dl2_obj;  /* (a warm reboot forgets both) */

static bool convert_i3dl2(uint32_t params, uint32_t *conv)
{
    const uint32_t words = LOONS_REVERB_CONV_FIRST + LOONS_REVERB_CONV_WORDS;
    uint32_t buf, save_ecx = g_ecx;
    recomp_func_t fn;

    if (!fx0_loaded)
        return false;
    fn = recomp_lookup_manual(0x00250C70u);
    if (!fn)
        fn = recomp_lookup(0x00250C70u);
    if (!fn)
        return false;
    if (!conv_obj && !(conv_obj = guest_alloc(4 + 4 * words)))
        return false;
    buf = conv_obj + 4;
    MEM32(conv_obj) = params;
    for (uint32_t i = 0; i < words; i++)
        MEM32(buf + 4 * i) = i < LOONS_REVERB_CONV_FIRST ? fx0_state[i] : 0;
    g_ecx = conv_obj;
    g_esp -= 4;
    MEM32(g_esp) = 0;   /* return address; the callee pops it */
    fn();
    g_ecx = save_ecx;
    for (int i = 0; i < LOONS_REVERB_CONV_WORDS; i++)
        conv[i] = MEM32(buf + 4 * (uint32_t)(LOONS_REVERB_CONV_FIRST + i)) & 0xffffff;
    return true;
}

static uint32_t fx_state(uint32_t index, uint32_t offset, uint32_t size)
{
    uint32_t map;
    if (!fx_desc || index >= FX_COUNT || offset > FX_STATE_BYTES || size > FX_STATE_BYTES - offset)
        return 0;
    map = fx_desc + 8 + index * 32;
    return MEM32(map + 8) + offset;
}

/* IDirectSound_GetEffectData(pDS, index, offset, pvData, size) */
void sub_00248023(void)
{
    uint32_t src = fx_state(ARG(1), ARG(2), ARG(4)), dst = ARG(3), n = ARG(4);
    if (!src || !dst)
        RETURN(20, DSERR_INVALIDCALL);
    for (uint32_t i = 0; i < n; i++)
        MEM8(dst + i) = MEM8(src + i);
    RETURN(20, DS_OK);
}

/* IDirectSound_SetEffectData(pDS, index, offset, pvData, size, dwApply) */
void sub_0024804A(void)
{
    uint32_t dst = fx_state(ARG(1), ARG(2), ARG(4)), src = ARG(3), n = ARG(4);
    TRACE("SetEffectData effect %u offset %u, %u bytes", ARG(1), ARG(2), n);
    if (!dst || !src)
        RETURN(24, DSERR_INVALIDCALL);
    for (uint32_t i = 0; i < n; i++)
        MEM8(dst + i) = MEM8(src + i);
    RETURN(24, DS_OK);
}

/* ── 3D sound ─────────────────────────────────────────────────────────
 * 3D buffers and streams are placed relative to the listener: DirectSound's
 * distance model (full volume up to the minimum distance, then
 * min / (min + rolloff * (d - min)), held from the maximum distance on),
 * then the APU's per-voice HRTF filter from the game's own tables (below;
 * stereo 3D voices are panned), on 5.1 shared between the front and back
 * speaker pairs as DirectSound does. With 3D sound off: an equal-power pan,
 * on Headphones a model head, on 5.1 a pan around the four corners. No
 * cones.
 *
 * Deferred settings. A setter's last argument with bit 0 (DS3D_DEFERRED)
 * only stores the value and marks it (4531's 0x002485BA and the listener's
 * 0x00249353); without it a buffer's or stream's setter works that voice
 * out at once (0x002475A5), a listener's commits everything (0x002482CB).
 * CommitDeferredSettings is that same commit: the listener, then every 3D
 * voice, so they move together. Starting a voice works it out too
 * (0x0024DEB0). Loons defers the listener and commits after each listener
 * update (0x001A0A30); most of its sounds' moves apply at once. */

static float fval(uint32_t v)
{
    float f;
    memcpy(&f, &v, 4);
    return f;
}

/* Sound > 3D sound On (the default): mono 3D voices go through the Xbox's
 * own HRTF filters, as the APU placed them; Off pans them (equal power, on
 * Headphones the model head, on 5.1 around the corners). LOONS_HRTF=n
 * divides the taps by n instead of 2048, LOONS_HRTF=0 is the same as Off. DirectSound's full-HRTF lookup (0x0024B38B, chosen by
 * DirectSoundUseFullHRTF through 0x00246FE7), the same as Orta's 4928:
 * elevation rounded to 6 degrees, azimuth folded to 0-180 and rounded to 3
 * degrees (6 above 30 degrees of elevation, 12 above 60, 0 at the poles),
 * on 5.1 a sound behind folded onto the front, then a uint16 index of
 * 61 x 31 at 0x00263EF0 to a pair of 32-byte entries at 0x00252930 +
 * index * 32. An entry is 31 taps (the newest sample first) and, in the
 * pair's first entry, the delay in 48 kHz samples. DirectSound sends the
 * bytes to the APU as they are (in Orta's 4928, whose table and lookup
 * Loons' match: 0x002C7551, two taps of each ear a word), so they are the
 * chip's own format: a minifloat, sign 0x80, 3 bits of exponent and 4 of
 * mantissa, m or (16 + m) << (e - 1), in 2048ths (measured on retail
 * hardware, GunValkyrie Recomp). The level is the format's own, / 2048:
 * Loons' effects chain takes the 3D bins to their corner speakers at
 * unity (mixer.c, chain()). Read as sign-magnitude / 512, as before, the
 * far ear was the louder one at low frequencies. The first
 * entry is the ear away from the sound (the delay, the head's shadow), the
 * second the ear facing it (sent by the azimuth's sign). */
#define HRTF_INDEX   0x00263EF0u
#define HRTF_PAIRS   0x00252930u

static float hrtf_scale(void)
{
    static float scale = -1.0f;
    if (scale < 0.0f) {
        const char *e = getenv("LOONS_HRTF");
        scale = e ? (float)(atoi(e) > 0 ? atoi(e) : 0) : 2048.0f;
        if (e)
            SDL_Log("dsound: LOONS_HRTF: %s %g", scale > 0.0f ? "HRTF taps /" : "off,", scale);
    }
    return scale;
}

static int round_to(float v, int step)
{
    return (int)floorf(v / (float)step + 0.5f) * step;
}

/* az: degrees, positive to the right; el: degrees, positive up. */
static void hrtf_filters(float az, float el, float scale, bool surround, float h[2][LOONS_HRTF_TAPS], float delay[2])
{
    int e = round_to(el, 6), a = 0, row, col;
    uint32_t pair;
    float aa = fabsf(az);

    if (e > 90) e = 90;
    if (e < -90) e = -90;
    if (e != 90 && e != -90)
        a = round_to(aa, e > 60 || e < -60 ? 12 : e > 30 || e < -30 ? 6 : 3);
    if (a > 180) a = 180;
    if (surround && a > 90)
        a = 180 - a;
    row = a / 3;
    col = (e + 90) / 6;
    pair = HRTF_PAIRS + (uint32_t)MEM16(HRTF_INDEX + 2u * (uint32_t)(row * 31 + col)) * 32u;
    for (int k = 0; k < 2; k++) {
        /* k 0: the far ear (the first entry), 1: the near ear */
        int ear = (az >= 0.0f) == (k == 0) ? 0 : 1;
        uint32_t ent = pair + 32u * (uint32_t)k;
        for (int i = 0; i < LOONS_HRTF_TAPS; i++) {
            uint8_t b = MEM8(ent + (uint32_t)i);
            int ex = (b >> 4) & 7, m = b & 15;
            float v = (float)(ex ? (16 + m) << (ex - 1) : m) / scale;
            h[ear][i] = b & 0x80 ? -v : v;
        }
        delay[ear] = k == 0 ? (float)(MEM8(pair + 31u) & 0x7F) : 0.0f;
    }
}

/* On 5.1, DirectSound shares a 3D voice's power between the front and
 * back speaker pairs (as Orta's 4928 does; the APU's HRTF filter does left
 * and right): the back share is (1 - |el| / 90) (|az| / 90 - 1) + 0.5,
 * held to 0..1 -- all front within 45 degrees of ahead, all back within 45
 * of behind, even overhead. A voice nearer than half a unit is drawn
 * towards even, by half its distance. Each share becomes a volume,
 * 1000 log10 (share). */
static float back_share(float az, float el, float d)
{
    float v = (1.0f - fabsf(el) / 90.0f) * (fabsf(az) / 90.0f - 1.0f) + 0.5f;
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    if (d < 0.5f)
        v = 0.5f + (v - 0.5f) * d * 0.5f;
    return v;
}

/* The distance's gain, as DirectSound's 0x0024AF97: full up to the
 * minimum distance, the distance then held at the maximum. With a rolloff
 * curve (SetRolloffCurve), its n points are linear gains at the ends of n
 * equal steps from the minimum distance to the maximum, from 1 at the
 * minimum, interpolated between (Loons' 3D sounds: one point, 0, so a
 * straight fall to silence at the maximum). Without, min / (min + rolloff
 * (d - min)). The library makes the gain a volume, 2000 log10 (gain). */
static float distance_gain(int id, float d)
{
    float mn = src3d[id].min_dist > 0 ? src3d[id].min_dist : 1.0f;
    float mx = src3d[id].max_dist > mn ? src3d[id].max_dist : 1e9f;
    uint32_t n = src3d[id].curve_n;

    if (d <= mn)
        return 1.0f;
    if (d > mx)
        d = mx;
    if (n) {
        float step = (mx - mn) / (float)n, at = (d - mn) / step, prev, next, g;
        uint32_t i = (uint32_t)at;
        if (i >= n)
            i = n - 1;
        prev = i ? src3d[id].curve[i - 1] : 1.0f;
        next = src3d[id].curve[i];
        g = prev + (at - (float)i) * (next - prev);
        return g < 0.0f ? 0.0f : g > 1.0f ? 1.0f : g;
    }
    return mn / (mn + listener.rolloff * (d - mn));
}

/* DirectSound's Doppler shift (0x0024B2C9, recomputed with the rest of the
 * 3D state; the same as Orta's 4928, 0x002C53D5): the source's velocity
 * less the listener's (the source's alone when head-relative), along the
 * unit vector from the listener to the source, times the listener's and
 * the voice's distance factors and Doppler factors, in units per second
 * against a speed of sound of 342 (0x00252928): 0 at rest, -32767 (the
 * chip's lowest pitch) at 342 or more going away, an octave up at 342 or
 * more coming closer, else 4096 log2(1 - v / 342), rounded (0x0024C882,
 * of the float). It is added to the voice's pitch unless its 3D mode is
 * disabled. */
static int32_t doppler_pitch(int id, const float rel[3], float d)
{
    const bool hr = src3d[id].mode == DS3DMODE_HEADRELATIVE;
    double v = 0.0;
    float f;

    if (src3d[id].mode == DS3DMODE_DISABLE)
        return 0;
    if (d > 0.0f && d < 3.4e38f) {   /* a zero vector stays as it is */
        double inv = 1.0 / d;
        for (int k = 0; k < 3; k++)
            v += (double)(float)(inv * rel[k]) * ((double)src3d[id].vel[k] - (hr ? 0.0 : (double)listener.vel[k]));
    }
    v = (double)listener.distance_factor * src3d[id].distance_factor * v * src3d[id].doppler * listener.doppler;
    if (v == 0.0)
        return 0;
    if (v >= 342.0)
        return -32767;
    if (v <= -342.0)
        return 4096;
    f = (float)(1.0 - v / 342.0);
    return (int32_t)nearbyint(4096.0 * log2((double)f));
}

/* Settings > Sound > Head size: the filters read at another speed, for a
 * head larger or smaller than the one the Xbox's were measured on (Concept
 * of Love's EarFilter::Resize): band limited, as loud at the bottom, the
 * far ear's delay longer or shorter with it (at most 38 of the 64 samples
 * the mixer keeps). Original: not touched. */
static void fit_head(int head, float h[2][LOONS_HRTF_TAPS], float delay[2])
{
    static const float sizes[5] = { 0.84f, 0.92f, 1.0f, 1.09f, 1.18f };
    static float w[LOONS_HRTF_TAPS][LOONS_HRTF_TAPS];
    static int made = 2;                /* the size w is for */
    float size;

    if (head == 2 || head < 0 || head > 4)
        return;
    size = sizes[head];
    if (made != head) {
        float band = size < 1.0f ? size : 1.0f;
        for (int n = 0; n < LOONS_HRTF_TAPS; n++)
            for (int k = 0; k < LOONS_HRTF_TAPS; k++) {
                float x = 3.14159265f * band * ((float)n / size - (float)k);
                w[n][k] = (fabsf(x) < 1e-4f ? 1.0f : sinf(x) / x) * band / size;
            }
        made = head;
    }
    for (int ear = 0; ear < 2; ear++) {
        float from[LOONS_HRTF_TAPS];
        memcpy(from, h[ear], sizeof from);
        for (int n = 0; n < LOONS_HRTF_TAPS; n++) {
            float sum = 0.0f;
            for (int k = 0; k < LOONS_HRTF_TAPS; k++)
                sum += from[k] * w[n][k];
            h[ear][n] = sum;
        }
        delay[ear] = floorf(delay[ear] * size + 0.5f);
    }
}

static void apply_3d(int id)
{
    float rel[3], right[3], d, g, x = 0.0f, l, r;
    const float *f = listener.front, *t = listener.top;

    if (id <= 0 || id >= MAX_3D || !src3d[id].used)
        return;
    src3d[id].dirty = false;
    loons_voice_set_i3dl2(id, src3d[id].direct, src3d[id].room);
    if (src3d[id].mode == DS3DMODE_DISABLE) {
        loons_voice_set_doppler(id, 0);
        loons_voice_set_3d_distance(id, 1.0f);
        loons_voice_set_3d(id, 1.0f, 1.0f);
        return;
    }
    for (int k = 0; k < 3; k++)
        rel[k] = src3d[id].pos[k] - (src3d[id].mode == DS3DMODE_HEADRELATIVE ? 0.0f : listener.pos[k]);
    d = sqrtf(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
    g = distance_gain(id, d);
    loons_voice_set_3d_distance(id, g);
    {
        int32_t dp = doppler_pitch(id, rel, d);
        static bool seen;
        if (dp && !seen) {
            seen = true;
            SDL_Log("dsound: Doppler in use (voice %d: velocity %g %g %g, listener %g %g %g, pitch %d)",
                    id, src3d[id].vel[0], src3d[id].vel[1], src3d[id].vel[2], listener.vel[0],
                    listener.vel[1], listener.vel[2], (int)dp);
        }
        loons_voice_set_doppler(id, dp);
    }
    /* Right = top x front (D3D is left-handed); head-relative uses the
     * listener's own axes, which are the identity there. */
    if (src3d[id].mode == DS3DMODE_HEADRELATIVE) {
        right[0] = 1; right[1] = 0; right[2] = 0;
    } else {
        right[0] = t[1] * f[2] - t[2] * f[1];
        right[1] = t[2] * f[0] - t[0] * f[2];
        right[2] = t[0] * f[1] - t[1] * f[0];
    }
    if (d > 1e-6f) {
        float n = sqrtf(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
        if (n > 1e-6f)
            x = (rel[0] * right[0] + rel[1] * right[1] + rel[2] * right[2]) / (d * n);
    }
    if (loons_settings_get()->hrtf && hrtf_scale() > 0.0f) {
        const float fr[3] = { 0.0f, 0.0f, 1.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
        const bool hr = src3d[id].mode == DS3DMODE_HEADRELATIVE;
        const float *ff = hr ? fr : f, *tt = hr ? up : t;
        float fz = 0.0f, y = 0.0f, h[2][LOONS_HRTF_TAPS], delay[2];
        float nf = sqrtf(ff[0] * ff[0] + ff[1] * ff[1] + ff[2] * ff[2]);
        float nt = sqrtf(tt[0] * tt[0] + tt[1] * tt[1] + tt[2] * tt[2]);
        if (d > 1e-6f && nf > 1e-6f)
            fz = (rel[0] * ff[0] + rel[1] * ff[1] + rel[2] * ff[2]) / (d * nf);
        if (d > 1e-6f && nt > 1e-6f)
            y = (rel[0] * tt[0] + rel[1] * tt[1] + rel[2] * tt[2]) / (d * nt);
        if (y > 1.0f) y = 1.0f;
        if (y < -1.0f) y = -1.0f;
        {
            float az = atan2f(x, fz) * 57.2957795f, el = asinf(y) * 57.2957795f, back = 0.0f;
            float front = 1.0f, side = 0.0f;
            const int chs = loons_mixer_channels();
            if (chs >= 6) {
                back = back_share(az, el, d);
                front = 1.0f - back;
            }
            if (chs == 8) {     /* what both pairs share to sound from the side has speakers of its own */
                side = 1.0f - fabsf(2.0f * back - 1.0f);
                front = SDL_max(1.0f - 2.0f * back, 0.0f);
                back = SDL_max(2.0f * back - 1.0f, 0.0f);
            }
            hrtf_filters(az, el, hrtf_scale(), chs >= 6, h, delay);
            fit_head(loons_settings_get()->audio_head, h, delay);
            loons_voice_set_3d_hrtf(id, g, h, delay, sqrtf(front), sqrtf(back), sqrtf(side));
        }
        return;
    }
    /* Headphones (a model head) and 5.1 (around four speakers), the output
     * setting: both need ahead or behind too. */
    if (loons_mixer_channels() >= 6 || loons_settings_get()->audio_out == LOONS_AUDIO_HEADPHONES) {
        float fz = 0.0f;
        const float fr[3] = { 0.0f, 0.0f, 1.0f };
        const float *ff = src3d[id].mode == DS3DMODE_HEADRELATIVE ? fr : f;
        float n = sqrtf(ff[0] * ff[0] + ff[1] * ff[1] + ff[2] * ff[2]);
        if (d > 1e-6f && n > 1e-6f)
            fz = (rel[0] * ff[0] + rel[1] * ff[1] + rel[2] * ff[2]) / (d * n);
        if (loons_mixer_channels() >= 6)
            loons_voice_set_3d_surround(id, g, x, fz);
        else
            loons_voice_set_3d_ears(id, g, x, fz);
        return;
    }
    /* Equal-power pan: a source straight ahead is -3 dB in each ear. */
    l = sqrtf(0.5f * (1.0f - x));
    r = sqrtf(0.5f * (1.0f + x));
    loons_voice_set_3d(id, g * l, g * r);
}

/* The listener's settings waiting for the commit: any, and the reverb's
 * (a copy of the game's DSI3DL2LISTENER). */
static bool listener_dirty, i3dl2_dirty;
static uint32_t i3dl2_pending[12];
static void apply_i3dl2(void);

/* The commit, in one go: the mixer plays no sample between two voices'. */
static void commit_3d(void)
{
    if (i3dl2_dirty)
        apply_i3dl2();
    loons_mixer_lock();
    for (int id = 1; id < MAX_3D; id++)
        if (src3d[id].used && (listener_dirty || src3d[id].dirty))
            apply_3d(id);
    loons_mixer_unlock();
    listener_dirty = false;
}

/* After a setter: `apply` its last argument. */
static void set_source(int id, uint32_t apply)
{
    src3d[id].dirty = true;
    if (!(apply & 1))
        apply_3d(id);
}

static void set_listener(uint32_t apply)
{
    listener_dirty = true;
    if (!(apply & 1))
        commit_3d();
}

/* A voice starts: its own waiting settings count from its first sample. */
static void start_3d(int id)
{
    if (id > 0 && id < MAX_3D && src3d[id].used && src3d[id].dirty)
        apply_3d(id);
}

/* IDirectSound_CommitDeferredSettings(pDS) */
void sub_00248EA4(void)
{
    commit_3d();
    RETURN(4, DS_OK);
}

/* A new voice, 3D or not; a 3D one at DirectSound's default parameters,
 * at the listener until the game places it. */
static void place_3d(int id, bool positional)
{
    if (id <= 0 || id >= MAX_3D)
        return;
    memset(&src3d[id], 0, sizeof src3d[id]);
    src3d[id].used = positional;
    src3d[id].distance_factor = src3d[id].doppler = 1.0f;   /* DirectSound's defaults */
    apply_3d(id);
}

/* IDirectSound_SetDistanceFactor(pDS, f, apply) and _SetDopplerFactor:
 * Doppler only (the library keeps them at +0x68 and +0x70 of its listener). */
void sub_00249870(void)
{
    listener.distance_factor = fval(ARG(1));
    set_listener(ARG(2));
    RETURN(12, DS_OK);
}
void sub_00249894(void)
{
    listener.doppler = fval(ARG(1));
    set_listener(ARG(2));
    RETURN(12, DS_OK);
}

/* IDirectSound_SetOrientation(pDS, xFront, yFront, zFront, xTop, yTop, zTop, apply) */
void sub_002498B8(void)
{
    for (int k = 0; k < 3; k++) {
        listener.front[k] = fval(ARG(1 + k));
        listener.top[k] = fval(ARG(4 + k));
    }
    set_listener(ARG(7));
    RETURN(32, DS_OK);
}

/* IDirectSound_SetPosition(pDS, x, y, z, apply) */
void sub_00249902(void)
{
    for (int k = 0; k < 3; k++)
        listener.pos[k] = fval(ARG(1 + k));
    TRACE_POLL("listener SetPosition %g %g %g", listener.pos[0], listener.pos[1], listener.pos[2]);
    set_listener(ARG(4));
    RETURN(20, DS_OK);
}

/* IDirectSound_SetVelocity(pDS, x, y, z, apply): Doppler only */
void sub_00249937(void)
{
    for (int k = 0; k < 3; k++)
        listener.vel[k] = fval(ARG(1 + k));
    set_listener(ARG(4));
    RETURN(20, DS_OK);
}

/* IDirectSound_SetI3DL2Listener(pDS, pds3dl, dwApply). DSI3DL2LISTENER:
 * lRoom, lRoomHF, flRoomRolloffFactor, flDecayTime, flDecayHFRatio,
 * lReflections, flReflectionsDelay, lReverb, flReverbDelay, flDiffusion,
 * flDensity, flHFReference. */
void sub_0024996C(void)
{
    uint32_t p = ARG(1);

    if (p) {
        for (uint32_t i = 0; i < 12; i++)
            i3dl2_pending[i] = MEM32(p + 4 * i);
        i3dl2_dirty = true;
        set_listener(ARG(2));
    }
    RETURN(12, DS_OK);
}

/* The commit's part for the reverb: the environment last set. */
static void apply_i3dl2(void)
{
    static loons_i3dl2 last;
    uint32_t p;

    i3dl2_dirty = false;
    if (!i3dl2_obj && !(i3dl2_obj = guest_alloc(sizeof i3dl2_pending)))
        return;
    p = i3dl2_obj;
    for (uint32_t i = 0; i < 12; i++)
        MEM32(p + 4 * i) = i3dl2_pending[i];
    loons_i3dl2 env = {
        .room = (int32_t)MEM32(p), .room_hf = (int32_t)MEM32(p + 4),
        .room_rolloff = fval(MEM32(p + 8)), .decay_time = fval(MEM32(p + 12)),
        .decay_hf_ratio = fval(MEM32(p + 16)), .reflections = (int32_t)MEM32(p + 20),
        .reflections_delay = fval(MEM32(p + 24)), .reverb = (int32_t)MEM32(p + 28),
        .reverb_delay = fval(MEM32(p + 32)), .diffusion = fval(MEM32(p + 36)),
        .density = fval(MEM32(p + 40)), .hf_reference = fval(MEM32(p + 44)),
    };
    uint32_t conv[LOONS_REVERB_CONV_WORDS];
    if (memcmp(&env, &last, sizeof env) != 0)   /* rare: once per environment */
        SDL_Log("dsound: reverb room %d hf %d rolloff %.2f decay %.2f s hf ratio %.2f "
                "reflections %d delay %.3f reverb %d delay %.3f diffusion %.0f density %.0f",
                env.room, env.room_hf, env.room_rolloff, env.decay_time, env.decay_hf_ratio,
                env.reflections, env.reflections_delay, env.reverb, env.reverb_delay,
                env.diffusion, env.density);
    last = env;
    if (convert_i3dl2(p, conv)) {
        if (trace_on()) {
            char line[66 * 7 + 1];
            for (int i = 0; i < LOONS_REVERB_CONV_WORDS; i++)
                snprintf(line + 7 * i, sizeof line - 7 * (size_t)i, " %06x", conv[i]);
            TRACE("I3DL2 conversion, words 0x46 on:%s", line);
        }
        loons_mixer_set_i3dl2(&env, conv);
    } else
        loons_mixer_set_i3dl2(&env, NULL);
    TRACE("SetI3DL2Listener room %d hf %d rolloff %.2f decay %.2f s hf ratio %.2f "
          "reflections %d delay %.3f reverb %d delay %.3f diffusion %.0f density %.0f "
          "hf ref %.0f", (int32_t)MEM32(p), (int32_t)MEM32(p + 4), fval(MEM32(p + 8)),
          fval(MEM32(p + 12)), fval(MEM32(p + 16)), (int32_t)MEM32(p + 20),
          fval(MEM32(p + 24)), (int32_t)MEM32(p + 28), fval(MEM32(p + 32)),
          fval(MEM32(p + 36)), fval(MEM32(p + 40)), fval(MEM32(p + 44)));
}

/* ── IDirectSoundBuffer ───────────────────────────────────────────────── */

/* IDirectSoundBuffer_Release(pBuf) */
void sub_002470A8(void)
{
    uint32_t b = ARG(0), refs = 0;
    int id = voice_of(b);

    if (id && MEM32(b + OBJ_REFS)) {
        refs = (MEM32(b + OBJ_REFS) -= 1);
        if (!refs) {
            if (id < MAX_3D)
                src3d[id].used = false;
            loons_voice_destroy(id);
            MEM32(b + OBJ_TAG) = 0;
            if (MEM32(b + OBJ_OWN))
                xbox_HeapFree(MEM32(b + OBJ_OWN));
            xbox_HeapFree(b);
        }
    }
    TRACE("Release 0x%08x (voice %d) -> %u", b, id, refs);
    RETURN(4, refs);
}

/* IDirectSoundBuffer_SetBufferData(pBuf, pvData, dwBytes): play the game's
 * own memory, which Lock then hands out. Bink creates its buffer with no
 * bytes, gives it its own memory here and Locks it to fill (in Mad Dash,
 * Lock refused a buffer that had memory only in the mixer, and the logo
 * movies stalled before their first frame). */
void sub_0024998C(void)
{
    int id = voice_of(ARG(0));
    if (!id)
        RETURN(12, DSERR_INVALIDCALL);
    loons_voice_set_data(id, ARG(1), ARG(2));
    MEM32(ARG(0) + OBJ_DATA) = ARG(1);
    MEM32(ARG(0) + OBJ_BYTES) = ARG(2);
    TRACE("SetBufferData 0x%08x: 0x%08x, %u bytes", ARG(0), ARG(1), ARG(2));
    RETURN(12, DS_OK);
}

/* IDirectSoundBuffer_Lock(pBuf, offset, bytes, ppv1, pdw1, ppv2, pdw2, flags) */
void sub_002481D0(void)
{
    uint32_t b = ARG(0), off = ARG(1), n = ARG(2), flags = ARG(7);
    int id = voice_of(b);
    uint32_t data = id ? MEM32(b + OBJ_DATA) : 0, size = id ? MEM32(b + OBJ_BYTES) : 0;
    uint32_t n1, n2;

    if (!id || !data || !size)
        RETURN(32, DSERR_INVALIDCALL);
    if (flags & 2)              /* DSBLOCK_ENTIREBUFFER */
        off = 0, n = size;
    else if (flags & 1)         /* DSBLOCK_FROMWRITECURSOR */
        off = loons_voice_position(id);
    off %= size;
    if (n > size)
        n = size;
    n1 = size - off < n ? size - off : n;
    n2 = n - n1;
    TRACE_POLL("Lock 0x%08x offset %u, %u bytes, flags 0x%x", b, off, n, flags);
    if (ARG(3)) MEM32(ARG(3)) = data + off;
    if (ARG(4)) MEM32(ARG(4)) = n1;
    if (ARG(5)) MEM32(ARG(5)) = n2 ? data : 0;
    if (ARG(6)) MEM32(ARG(6)) = n2;
    RETURN(32, DS_OK);
}

/* IDirectSoundBuffer_Unlock(pBuf, pv1, dw1, pv2, dw2): the voice reads the
 * memory itself. */
void sub_002470A3(void) { RETURN(20, DS_OK); }

/* IDirectSoundBuffer_Play(pBuf, reserved1, reserved2, flags) */
void sub_0024811C(void)
{
    int id = voice_of(ARG(0));
    if (!id)
        RETURN(16, DSERR_INVALIDCALL);
    if (ARG(3) & 2)             /* DSBPLAY_FROMSTART */
        loons_voice_set_position(id, 0);
    start_3d(id);
    loons_voice_play(id, (ARG(3) & 1) != 0);
    TRACE("Play 0x%08x flags 0x%x", ARG(0), ARG(3));
    RETURN(16, DS_OK);
}

/* IDirectSoundBuffer_Stop(pBuf) */
void sub_00248140(void)
{
    int id = voice_of(ARG(0));
    if (id)
        loons_voice_stop(id);
    TRACE("Stop 0x%08x", ARG(0));
    RETURN(4, DS_OK);
}

/* IDirectSoundBuffer_GetStatus(pBuf, pdwStatus) */
void sub_00248178(void)
{
    int id = voice_of(ARG(0));
    bool looping = false, playing = id && loons_voice_playing(id, &looping);
    if (ARG(1))
        MEM32(ARG(1)) = (playing ? 1u : 0u) | (playing && looping ? 4u : 0u);
    TRACE_POLL("GetStatus 0x%08x -> %s", ARG(0), playing ? "playing" : "stopped");
    RETURN(8, id ? DS_OK : DSERR_INVALIDCALL);
}

/* IDirectSoundBuffer_GetCurrentPosition(pBuf, pdwPlay, pdwWrite) */
void sub_00248194(void)
{
    int id = voice_of(ARG(0));
    uint32_t pos = id ? loons_voice_position(id) : 0;
    TRACE_POLL("GetCurrentPosition 0x%08x -> %u", ARG(0), pos);
    if (ARG(1)) MEM32(ARG(1)) = pos;
    if (ARG(2)) MEM32(ARG(2)) = pos;
    RETURN(12, id ? DS_OK : DSERR_INVALIDCALL);
}

/* IDirectSoundBuffer_SetCurrentPosition(pBuf, dwOffset) */
void sub_002481B4(void)
{
    int id = voice_of(ARG(0));
    if (id)
        loons_voice_set_position(id, ARG(1));
    RETURN(8, DS_OK);
}

/* IDirectSoundBuffer_SetLoopRegion(pBuf, dwStart, dwLength) */
void sub_00248158(void)
{
    int id = voice_of(ARG(0));
    if (id)
        loons_voice_set_loop_region(id, ARG(1), ARG(2));
    TRACE("SetLoopRegion 0x%08x %u, %u bytes", ARG(0), ARG(1), ARG(2));
    RETURN(12, DS_OK);
}

/* IDirectSoundBuffer_SetVolume(pBuf, lVolume) */
void sub_002480AC(void)
{
    int id = voice_of(ARG(0));
    if (id)
        loons_voice_set_volume(id, apu_volume(ARG(1)));
    TRACE("SetVolume 0x%08x %d from 0x%08x", ARG(0), (int32_t)ARG(1), MEM32(g_esp));
    RETURN(8, DS_OK);
}

/* IDirectSoundBuffer_SetHeadroom(pBuf, dwHeadroom) */
void sub_002480C8(void)
{
    int id = voice_of(ARG(0));
    if (id)
        loons_voice_set_headroom(id, ARG(1));
    TRACE("SetHeadroom 0x%08x %u", ARG(0), ARG(1));
    RETURN(8, DS_OK);
}

/* IDirectSoundBuffer_SetFrequency(pBuf, dwFrequency) */
void sub_00248EBC(void)
{
    int id = voice_of(ARG(0));
    TRACE("SetFrequency 0x%08x %u Hz", ARG(0), ARG(1));
    if (id)
        loons_voice_set_frequency(id, ARG(1));
    RETURN(8, DS_OK);
}

/* SetMixBins and SetMixBinVolumes: a DSMIXBINS list. SetMixBins routes
 * the voice to the bins listed; SetMixBinVolumes (0x00247588, then
 * 0x002473EC) only writes each listed bin's volume into the voice's table
 * by bin number, so it changes the level of bins the voice feeds and never
 * its routing. */
static void set_bins_or_volumes(int id, uint32_t obj, uint32_t mb, bool volumes_only)
{
    loons_voice_bin bins[LOONS_MAX_VOICE_BINS];
    int n;

    if (!id || !mb)
        return;
    n = bins_from_list(mb, false, 2, bins);
    if (volumes_only)
        loons_voice_set_bin_volumes(id, bins, n);
    else
        loons_voice_set_bins(id, bins, n);
    for (int i = 0; i < n; i++)
        TRACE("  0x%08x bin %u volume %d", obj, bins[i].bin, bins[i].volume);
}

static void set_bins(int id, uint32_t obj, uint32_t mb)
{
    set_bins_or_volumes(id, obj, mb, false);
}

/* IDirectSoundBuffer_SetMixBins(pBuf, pMixBins) */
void sub_002480E4(void)
{
    set_bins(voice_of(ARG(0)), ARG(0), ARG(1));
    RETURN(8, DS_OK);
}

/* IDirectSoundBuffer_SetMixBinVolumes(pBuf, pMixBins) */
void sub_00248100(void)
{
    set_bins_or_volumes(voice_of(ARG(0)), ARG(0), ARG(1), true);
    RETURN(8, DS_OK);
}

/* ── 3D buffers and streams ─────────────────────────────────────────────
 * The IDirectSoundBuffer_ and IDirectSoundStream_ 3D setters take the same
 * arguments and pop the same bytes; each pair shares its code. */

/* A buffer's or a stream's voice, if it is 3D. */
static int src_of(uint32_t obj)
{
    int id = any_voice_of(obj);
    return id > 0 && id < MAX_3D && src3d[id].used ? id : 0;
}

/* SetMaxDistance(p, f, apply) */
static void set_max_distance(void)
{
    int id = src_of(ARG(0));
    TRACE("3D 0x%08x SetMaxDistance %g", ARG(0), fval(ARG(1)));
    if (id) { src3d[id].max_dist = fval(ARG(1)); set_source(id, ARG(2)); }
    RETURN(12, DS_OK);
}

/* SetMinDistance(p, f, apply) */
static void set_min_distance(void)
{
    int id = src_of(ARG(0));
    TRACE("3D 0x%08x SetMinDistance %g", ARG(0), fval(ARG(1)));
    if (id) { src3d[id].min_dist = fval(ARG(1)); set_source(id, ARG(2)); }
    RETURN(12, DS_OK);
}

/* SetPosition(p, x, y, z, apply) */
static void set_position(void)
{
    int id = src_of(ARG(0));
    if (id) {
        for (int k = 0; k < 3; k++)
            src3d[id].pos[k] = fval(ARG(1 + k));
        TRACE_POLL("3D 0x%08x SetPosition %g %g %g apply %u", ARG(0), src3d[id].pos[0], src3d[id].pos[1],
                   src3d[id].pos[2], ARG(4));
        set_source(id, ARG(4));
    }
    RETURN(20, DS_OK);
}

/* SetRolloffCurve(p, pflPoints, dwPointCount, apply): see distance_gain.
 * The library keeps the game's pointer; we copy the points. */
static void set_rolloff_curve(void)
{
    int id = src_of(ARG(0));
    uint32_t pts = ARG(1), n = pts ? ARG(2) : 0;

    if (n > MAX_CURVE) {
        SDL_Log("dsound: a rolloff curve of %u points, the first %d kept", n, MAX_CURVE);
        n = MAX_CURVE;
    }
    TRACE("3D 0x%08x SetRolloffCurve %u points, first %g", ARG(0), n, n ? fval(MEM32(pts)) : 0.0f);
    if (id) {
        src3d[id].curve_n = n;
        for (uint32_t i = 0; i < n; i++)
            src3d[id].curve[i] = fval(MEM32(pts + 4 * i));
        set_source(id, ARG(3));
    }
    RETURN(16, DS_OK);
}

/* SetI3DL2Source(p, pds3db, dwApply). DSI3DL2BUFFER: lDirect, lDirectHF,
 * lRoom, lRoomHF, flRoomRolloffFactor, Obstruction {lHFLevel, flLFRatio},
 * Occlusion {lHFLevel, flLFRatio}. */
static void set_i3dl2_source(void)
{
    uint32_t p = ARG(1);
    int id = any_voice_of(ARG(0));

    if (p) {
        TRACE("0x%08x SetI3DL2Source direct %d hf %d room %d hf %d rolloff %.2f obstruction %d %.2f "
              "occlusion %d %.2f", ARG(0), (int32_t)MEM32(p), (int32_t)MEM32(p + 4),
              (int32_t)MEM32(p + 8), (int32_t)MEM32(p + 12), fval(MEM32(p + 16)),
              (int32_t)MEM32(p + 20), fval(MEM32(p + 24)), (int32_t)MEM32(p + 28),
              fval(MEM32(p + 32)));
        /* Only a 3D voice's levels are used: DirectSound applies them in
         * its 3D commit, with DSBCAPS_CTRL3D (3936 and 4928 alike). The HF
         * levels, room rolloff, obstruction and occlusion filter a voice
         * on the Xbox; we play its direct and room levels only, so the
         * first call that sets any of those is logged. */
        static bool told;
        for (uint32_t k = 0; k < 9 && !told; k++)
            if (k != 0 && k != 2 && MEM32(p + 4 * k)) {
                told = true;
                SDL_Log("dsound: SetI3DL2Source sets field %u (0x%08x), a filter we do not run", k, MEM32(p + 4 * k));
            }
        if (src_of(ARG(0))) {
            id = src_of(ARG(0));
            src3d[id].direct = (int32_t)MEM32(p);
            src3d[id].room = (int32_t)MEM32(p + 8);
            set_source(id, ARG(2));
        } else if (id)
            note_once("SetI3DL2Source on a 2D voice (no effect, as on the Xbox)");
    }
    RETURN(12, DS_OK);
}

/* SetVelocity(p, x, y, z, apply), SetDistanceFactor(p, f, apply) and
 * SetDopplerFactor(p, f, apply): Doppler (doppler_pitch). */
static void set_velocity(void)
{
    int id = src_of(ARG(0));
    if (id) {
        for (int k = 0; k < 3; k++)
            src3d[id].vel[k] = fval(ARG(1 + k));
        set_source(id, ARG(4));
    }
    RETURN(20, DS_OK);
}

static void set_distance_factor(void)
{
    int id = src_of(ARG(0));
    if (id) {
        src3d[id].distance_factor = fval(ARG(1));
        set_source(id, ARG(2));
    }
    RETURN(12, DS_OK);
}

static void set_doppler_factor(void)
{
    int id = src_of(ARG(0));
    if (id) {
        src3d[id].doppler = fval(ARG(1));
        set_source(id, ARG(2));
    }
    RETURN(12, DS_OK);
}

void sub_00248ED8(void) { set_max_distance(); }    /* IDirectSoundBuffer_SetMaxDistance */
void sub_00248EFC(void) { set_min_distance(); }    /* IDirectSoundBuffer_SetMinDistance */
void sub_00248F20(void) { set_position(); }        /* IDirectSoundBuffer_SetPosition */
void sub_00248F55(void) { set_velocity(); }        /* IDirectSoundBuffer_SetVelocity: Doppler */
void sub_00248F8A(void) { set_distance_factor(); } /* IDirectSoundBuffer_SetDistanceFactor */
void sub_00248FAE(void) { set_doppler_factor(); }  /* IDirectSoundBuffer_SetDopplerFactor */
void sub_00248FD2(void) { set_rolloff_curve(); }   /* IDirectSoundBuffer_SetRolloffCurve */
void sub_00248FF6(void) { set_i3dl2_source(); }    /* IDirectSoundBuffer_SetI3DL2Source */

void sub_0024901B(void) { set_max_distance(); }    /* IDirectSoundStream_SetMaxDistance */
void sub_00249033(void) { set_min_distance(); }    /* IDirectSoundStream_SetMinDistance */
void sub_0024904B(void) { set_position(); }        /* IDirectSoundStream_SetPosition */
void sub_00249074(void) { set_velocity(); }        /* IDirectSoundStream_SetVelocity: Doppler */
void sub_0024909D(void) { set_distance_factor(); } /* IDirectSoundStream_SetDistanceFactor */
void sub_002490B5(void) { set_doppler_factor(); }  /* IDirectSoundStream_SetDopplerFactor */
void sub_002490CD(void) { set_rolloff_curve(); }   /* IDirectSoundStream_SetRolloffCurve (jmp 0x00248DD8) */
void sub_002490D2(void) { set_i3dl2_source(); }    /* IDirectSoundStream_SetI3DL2Source (jmp 0x00248E32) */

/* ── IDirectSoundStream ───────────────────────────────────────────────────
 * A stream is an XMediaObject: the game hands it packets with Process and
 * polls their status. Our stream objects carry the library's own vtable
 * (CDirectSoundStream, 0x002C67C8, set by its constructor 0x002497A1; the
 * same slots as 4928's), whose methods are replaced below, so calls
 * through the vtable and through the C wrappers both land here.
 *
 * Packets play back to back on a mixer voice (loons_voice_queue). The
 * descriptor the game passes may be on its stack, so each packet's
 * pdwCompletedSize, pdwStatus and completion event are copied when it is
 * queued, and written from the mixer thread when it has played. */

#define STREAM_VTABLE       0x002C67C8u

#define XMEDIAPACKET_STATUS_SUCCESS 0x00000000u
#define XMEDIAPACKET_STATUS_PENDING 0x8000000Au
#define XMEDIAPACKET_STATUS_FLUSHED 0x80004004u
#define XMO_STATUSF_ACCEPT_INPUT_DATA 0x00000001u
#define DSSTREAMSTATUS_PLAYING  0x00010000u
#define DSSTREAMSTATUS_PAUSED   0x00020000u
#define DSSTREAMSTATUS_STARVED  0x00040000u

/* Loons makes a stream for every music cue of a level when it loads
 * (Expectant, Tension, Pickup, Win, Loss, Hit, the jingles: 126 in the
 * Draculoon level) and plays a few; with 32 the rest failed to load
 * (E_OUTOFMEMORY from 0x001A82E0's CreateSoundStream) and the level was
 * silent of music. The library has no such limit: a voice is the chip's
 * only while it plays. */
#define MAX_STREAMS     256
#define STREAM_PACKETS  64

typedef struct stream_packet {
    uint32_t completed_size, status, event, bytes;
} stream_packet;

typedef struct stream {
    uint32_t      obj;
    int           voice;
    uint32_t      max_packets;
    uint32_t      callback, context;
    uint32_t      block_align;
    uint32_t      next;                 /* next packet slot */
    bool          paused, started;      /* for GetStatus */
    stream_packet packets[STREAM_PACKETS];
} stream;

static stream streams[MAX_STREAMS];

static stream *stream_of(uint32_t obj)
{
    uint32_t i;

    if (!obj || MEM32(obj + STR_TAG) != TAG_STREAM)
        return NULL;
    i = MEM32(obj + STR_INDEX);
    return i < MAX_STREAMS && streams[i].obj == obj ? &streams[i] : NULL;
}

static int stream_voice(uint32_t obj)
{
    stream *s = stream_of(obj);
    return s ? s->voice : 0;
}

/* Mixer thread: a packet has been played, or flushed. */
static void packet_done(void *user, uint32_t tag, bool flushed)
{
    stream *s = user;
    stream_packet *p = &s->packets[tag % STREAM_PACKETS];

    if (p->completed_size)
        MEM32(p->completed_size) = flushed ? 0 : p->bytes;
    if (p->status)
        MEM32(p->status) = flushed ? XMEDIAPACKET_STATUS_FLUSHED : XMEDIAPACKET_STATUS_SUCCESS;
}

/* IDirectSound_CreateSoundStream(pDS, pdssd, ppStream, pUnkOuter).
 * DSSTREAMDESC: dwFlags, dwMaxAttachedPackets, lpwfxFormat, lpfnCallback,
 * lpvContext, lpMixBins. */
void sub_00249BEB(void)
{
    uint32_t desc = ARG(1), pp = ARG(2), obj;
    loons_voice_desc vd;
    stream *s = NULL;
    int ch = 2;

    if (!desc || !pp)
        RETURN(16, DSERR_INVALIDCALL);
    for (int i = 0; i < MAX_STREAMS && !s; i++)
        if (!streams[i].obj)
            s = &streams[i];
    if (!s)
        RETURN(16, DSERR_OUTOFMEMORY);
    if (!the_dsound)
        loons_mixer_init();

    memset(&vd, 0, sizeof vd);
    vd.format = LOONS_FMT_PCM16;
    vd.channels = 2;
    vd.sample_rate = 48000;
    if (MEM32(desc + 8))
        ch = read_format(MEM32(desc + 8), &vd, 2, "stream");
    vd.positional = (MEM32(desc) & 0x10) != 0;          /* DSSTREAMCAPS_CTRL3D */
    vd.bin_count = bins_from_list(MEM32(desc + 20), vd.positional, ch, vd.bins);

    memset(s, 0, sizeof *s);
    s->voice = loons_voice_create(&vd);
    obj = s->voice ? guest_alloc(STR_SIZE) : 0;
    if (!obj) {
        if (s->voice)
            loons_voice_destroy(s->voice);
        s->voice = 0;
        RETURN(16, DSERR_OUTOFMEMORY);
    }
    s->obj = obj;
    s->max_packets = MEM32(desc + 4) ? MEM32(desc + 4) : 1;
    if (s->max_packets > STREAM_PACKETS)
        s->max_packets = STREAM_PACKETS;
    s->callback = MEM32(desc + 12);
    s->context = MEM32(desc + 16);
    s->block_align = loons_voice_block_align(s->voice);
    MEM32(obj + STR_VTBL) = STREAM_VTABLE;
    MEM32(obj + STR_TAG) = TAG_STREAM;
    MEM32(obj + STR_VOICE) = (uint32_t)s->voice;
    MEM32(obj + STR_REFS) = 1;
    MEM32(obj + STR_INDEX) = (uint32_t)(s - streams);
    loons_voice_set_packet_done(s->voice, packet_done, s);
    default_headroom(s->voice, MEM32(desc));
    place_3d(s->voice, vd.positional);
    loons_voice_play(s->voice, false);    /* plays packets as they arrive */
    if (s->callback)
        note_once("stream packet callbacks");
    MEM32(pp) = obj;
    TRACE("stream 0x%08x: flags 0x%x, %s %u ch %u Hz, %u packets, %d bins (voice %d)", obj, MEM32(desc),
          format_name(&vd), vd.channels, vd.sample_rate, s->max_packets, vd.bin_count, s->voice);
    RETURN(16, DS_OK);
}

/* CDirectSoundStream::AddRef(this) */
void sub_00247AAA(void)
{
    uint32_t o = ARG(0);
    RETURN(4, stream_of(o) ? (MEM32(o + STR_REFS) += 1) : 0);
}

/* CDirectSoundStream::Release(this) */
void sub_00247AF1(void)
{
    uint32_t o = ARG(0), refs = 0;
    stream *s = stream_of(o);

    if (s && MEM32(o + STR_REFS)) {
        refs = (MEM32(o + STR_REFS) -= 1);
        if (!refs) {
            loons_voice_flush(s->voice);
            if (s->voice < MAX_3D)
                src3d[s->voice].used = false;
            loons_voice_destroy(s->voice);
            MEM32(o + STR_TAG) = 0;
            s->obj = 0;
            xbox_HeapFree(o);
        }
    }
    RETURN(4, refs);
}

/* CDirectSoundStream::GetInfo(this, pInfo): XMEDIAINFO { dwFlags,
 * dwInputSize, dwOutputSize, dwMaxLookahead }. */
void sub_00247B3F(void)
{
    stream *s = stream_of(ARG(0));
    uint32_t info = ARG(1);

    if (!s || !info)
        RETURN(8, DSERR_INVALIDCALL);
    MEM32(info + 0) = 0x00000005u;      /* XMO_STREAMF_FIXED_SAMPLE_SIZE | INPUT_ASYNC */
    MEM32(info + 4) = s->block_align;
    MEM32(info + 8) = 0;
    MEM32(info + 12) = 0;
    RETURN(8, DS_OK);
}

/* CDirectSoundStream::GetStatus(this, pdwStatus) */
void sub_00247C40(void)
{
    stream *s = stream_of(ARG(0));

    if (!s)
        RETURN(8, DSERR_INVALIDCALL);
    if (ARG(1)) {
        /* As 4531's 0x0024EEA3: input accepted while a packet is free;
         * PLAYING while the voice has data and runs, else PAUSED, with
         * STARVED once it ran dry. Loons hands a music cue's packet slots
         * (shared, 0x0031A294) to the next cue only when PLAYING clears
         * (0x001A8692): without it a finished packet of the old cue marked
         * the new cue's as done, and its refills were refused. */
        int queued = loons_voice_queued(s->voice);
        uint32_t st = (uint32_t)queued < s->max_packets ? XMO_STATUSF_ACCEPT_INPUT_DATA : 0;

        if (s->paused)
            st |= DSSTREAMSTATUS_PAUSED;
        else if (queued)
            st |= DSSTREAMSTATUS_PLAYING;
        else if (s->started)
            st |= DSSTREAMSTATUS_PAUSED | DSSTREAMSTATUS_STARVED;
        MEM32(ARG(1)) = st;
    }
    RETURN(8, DS_OK);
}

/* CDirectSoundStream::Process(this, pInputPacket, pOutputPacket).
 * XMEDIAPACKET: pvBuffer, dwMaxSize, pdwCompletedSize, pdwStatus,
 * hCompletionEvent (pContext with a callback), prtTimestamp. */
void sub_00247C91(void)
{
    stream *s = stream_of(ARG(0));
    uint32_t in = ARG(1), slot;
    stream_packet *p;

    if (!s || !in)
        RETURN(12, DSERR_INVALIDCALL);
    if ((uint32_t)loons_voice_queued(s->voice) >= s->max_packets) {
        TRACE("stream 0x%08x Process refused: %d of %u packets queued", ARG(0),
              loons_voice_queued(s->voice), s->max_packets);
        RETURN(12, DSERR_INVALIDCALL);
    }
    slot = s->next++ % STREAM_PACKETS;
    p = &s->packets[slot];
    p->bytes = MEM32(in + 4);
    p->completed_size = MEM32(in + 8);
    p->status = MEM32(in + 12);
    p->event = MEM32(in + 16);
    if (p->event && !s->callback)
        note_once("stream packet completion events");
    if (p->completed_size)
        MEM32(p->completed_size) = 0;
    if (p->status)
        MEM32(p->status) = XMEDIAPACKET_STATUS_PENDING;
    start_3d(s->voice);
    if (!loons_voice_queue(s->voice, MEM32(in), p->bytes, slot)) {
        if (p->status)
            MEM32(p->status) = XMEDIAPACKET_STATUS_FLUSHED;
        RETURN(12, DSERR_INVALIDCALL);
    }
    s->started = true;
    TRACE_POLL("stream 0x%08x Process 0x%08x, %u bytes", ARG(0), MEM32(in), p->bytes);
    RETURN(12, DS_OK);
}

/* CDirectSoundStream::Discontinuity(this): the end of the data for now;
 * what is queued still plays. */
void sub_00247BA6(void)
{
    RETURN(4, stream_of(ARG(0)) ? DS_OK : DSERR_INVALIDCALL);
}

/* CDirectSoundStream::Flush(this) */
void sub_00247BF3(void)
{
    stream *s = stream_of(ARG(0));
    if (s) {
        loons_voice_flush(s->voice);
        s->started = false;
    }
    RETURN(4, s ? DS_OK : DSERR_INVALIDCALL);
}

/* IDirectSoundStream_* setters (5-byte jumps into CDirectSoundStream),
 * same arguments as the buffer ones. */

/* SetVolume(pStream, lVolume) */
void sub_00248200(void)
{
    int id = stream_voice(ARG(0));
    if (id)
        loons_voice_set_volume(id, apu_volume(ARG(1)));
    TRACE("stream SetVolume 0x%08x %d from 0x%08x", ARG(0), (int32_t)ARG(1), MEM32(g_esp));
    RETURN(8, DS_OK);
}

/* SetHeadroom(pStream, dwHeadroom) */
void sub_00248205(void)
{
    int id = stream_voice(ARG(0));
    if (id)
        loons_voice_set_headroom(id, ARG(1));
    RETURN(8, DS_OK);
}

/* SetMixBins(pStream, pMixBins) */
void sub_0024820A(void)
{
    set_bins(stream_voice(ARG(0)), ARG(0), ARG(1));
    RETURN(8, DS_OK);
}

/* Pause(pStream, dwPause): DSSTREAMPAUSE_RESUME 0, DSSTREAMPAUSE_PAUSE 1.
 * Pausing keeps the queued packets and the position. */
void sub_0024820F(void)
{
    stream *s = stream_of(ARG(0));
    if (s) {
        loons_voice_pause(s->voice, ARG(1) != 0);
        s->paused = ARG(1) != 0;
    }
    TRACE("stream Pause 0x%08x %u", ARG(0), ARG(1));
    RETURN(8, DS_OK);
}

/* SetFrequency(pStream, dwFrequency) (jmp 0x00248B48) */
void sub_00249016(void)
{
    int id = stream_voice(ARG(0));
    if (id)
        loons_voice_set_frequency(id, ARG(1));
    RETURN(8, DS_OK);
}

/* ── Warm reboot (src/guest/guest.c) ──────────────────────────────────────
 * The title boots again in place: its voices stop (without reporting to
 * memory about to be reset) and every object of the old boot is forgotten. */
void loons_dsound_reboot(void)
{
    loons_mixer_drop_voices();
    the_dsound = 0;
    fx_desc = 0;
    memset(src3d, 0, sizeof src3d);
    listener_dirty = i3dl2_dirty = false;
    conv_obj = i3dl2_obj = 0;
    memset(streams, 0, sizeof streams);
    listener.pos[0] = listener.pos[1] = listener.pos[2] = 0.0f;
    listener.front[0] = 0.0f; listener.front[1] = 0.0f; listener.front[2] = 1.0f;
    listener.top[0] = 0.0f; listener.top[1] = 1.0f; listener.top[2] = 0.0f;
    listener.rolloff = 1.0f;
    listener.vel[0] = listener.vel[1] = listener.vel[2] = 0.0f;
    listener.distance_factor = listener.doppler = 1.0f;
}

/* The game's music cue load (thiscall, 0x001A82E0: XWaveFileCreateMediaObject,
 * CreateSoundStream, the shared packet buffers) and its HRESULT check
 * (0x001A3E90, called with any failure), traced: how the level's silent
 * music was found (MAX_STREAMS, GetStatus above). */
extern void sub_001A82E0_gen(void);
extern void sub_001A3E90_gen(void);
void sub_001A82E0(void)
{
    uint32_t obj = g_ecx, arg = ARG(0), np = MEM32(obj + 0x90);
    char name[96] = "";
    for (int i = 0; np && i < 95 && MEM8(np + i); i++) name[i] = (char)MEM8(np + i), name[i + 1] = 0;
    sub_001A82E0_gen();
    TRACE("music load 0x%08x (%s) arg 0x%08x -> 0x%08x, active %u, stream 0x%08x",
          obj, name, arg, g_eax, MEM8(obj + 0x40), MEM32(obj + 0x48));
}
void sub_001A3E90(void)
{
    TRACE("game error 0x%08x from 0x%08x", ARG(0), MEM32(g_esp));
    sub_001A3E90_gen();
}
