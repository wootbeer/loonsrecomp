/*
 * Software voice mixer. See mixer.h.
 *
 * Output: stereo or mono (the speaker bins folded as the Xbox's encoder
 * DSP folds them), or 5.1, the bins as they are (LFE low-passed as the
 * Xbox's AC-3 encoder does): SDL's 5.1 order (FL, FR, FC, LFE, BL, BR) is
 * the Xbox's bin order. 7.1 adds a side pair (SL, SR last, SDL's order
 * again) fed by 3D voices alone; the Xbox has none.
 *
 * Debugging switches (environment):
 *   LOONS_AUDIO_DUMP=file.wav   record exactly what is mixed (float, the output's channels)
 *   LOONS_AUDIO_SOLO=bytes      mix only the buffers of that size (one sound, for measuring)
 *   LOONS_AUDIO_STATS=1         log peak level and clipped samples per second
 */

#include "audio/mixer.h"
#include "audio/spatial.h"
#include "config.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define MAX_VOICES     1024    /* a voice costs nothing until it plays */
#define BLOCK_FRAMES   256
#define XADPCM_BLOCK   36      /* bytes per channel per block */
#define MAX_PACKETS    64
#define RING           32      /* the interpolator's window, frames (a power of 2) */
/* Mixing columns: mixbins 0-10, the speaker bins, the 3D bins and the
 * reverb send, */
#define SEND           LOONS_BIN_I3DL2
/* and 7.1's side speakers, past the Xbox's bins. */
#define SIDE_LEFT      (LOONS_BIN_I3DL2 + 1)
#define SIDE_RIGHT     (LOONS_BIN_I3DL2 + 2)
#define COLUMNS        (LOONS_BIN_I3DL2 + 3)
#define MAX_OUT        8       /* output channels */

typedef struct packet {
    uint32_t addr, bytes, tag;
} packet;

extern ptrdiff_t g_xbox_mem_offset;

typedef struct voice {
    bool           used;
    loons_voice_desc desc;
    bool           playing, looping, paused;
    double         pos;                 /* in frames */
    uint32_t       loop_start, loop_len;/* frames; len 0 = whole buffer */
    float          volume, headroom;    /* linear */
    float          g3d[2];              /* 3D left/right gains */
    /* 5.1 (loons_voice_set_3d_surround): the 3D gain of each speaker bin
     * instead, the voice's front speakers' level spread over the corners. */
    bool           pan6;
    float          g6[LOONS_BIN_SPEAKERS];
    /* Headphones (loons_voice_set_3d_ears): a mono 3D voice heard through a
     * head -- each ear's delay, head-shadow filter and a cue for behind. */
    bool           ears;
    float          ear_delay[2], ear_delay_now[2];   /* samples */
    float          ear_b0[2], ear_b1[2], ear_a1[2];  /* head shadow, per ear */
    float          ear_x1[2], ear_y1[2], ear_lp[2];
    float          ear_rear;                         /* 0..0.5: behind */
    float          ear_line[64];                     /* the voice's last samples */
    uint32_t       ear_pos;
    /* The Xbox's HRTF (loons_voice_set_3d_hrtf): each ear's FIR in place of
     * the model head's filter, fed from that ear's delayed samples. */
    bool           hrtf;
    float          hrtf_front, hrtf_back;            /* 5.1: the front and back pairs' gains */
    float          hrtf_side;                        /* 7.1: the side pair's */
    float          hrtf_h[2][LOONS_HRTF_TAPS];
    /* As the chip does, latched at each 32-sample frame and glided across
     * it like the gains: the taps and the delays. */
    float          hrtf_from[2][LOONS_HRTF_TAPS], hrtf_to[2][LOONS_HRTF_TAPS];
    float          delay_from[2], delay_to[2];
    float          ramp_t;                           /* this sample's place in the glide */
    float          hrtf_dh[2][LOONS_HRTF_TAPS];        /* to - from, per tap (the glide's slope) */
    bool           hrtf_still;                       /* from == to: no glide this frame */
    /* Each ear's input, newest first from hrtf_x[ear] + hrtf_xp: written
     * twice, TAPS apart, so the window is always contiguous. */
    float          hrtf_x[2][2 * LOONS_HRTF_TAPS];
    uint32_t       hrtf_xp;
    float          direct, room;        /* I3DL2 source levels, linear */
    float          dist;                /* 3D distance gain, linear */
    double         step;                /* frames per output frame */
    uint32_t       freq_hz;             /* SetFrequency's rate; 0 = the format's */
    int32_t        doppler;             /* 3D: DirectSound's Doppler pitch, 4096ths of an octave */
    float          gain[2][COLUMNS];
    /* What the voice processor does with them: each route's gain (volume,
     * headroom and gain[][] together) as its attenuation curve gives it
     * (target), and glided over each 32-sample frame from the last frame's
     * (from -> to). */
    float          target[2][COLUMNS], from[2][COLUMNS], to[2][COLUMNS];
    /* The columns this frame's glide is not 0 on (from or to), in order:
     * the others add nothing. Set by ramp_frame, the only place a column
     * becomes non-zero. */
    uint8_t        cols[COLUMNS], ncols;
    bool           target_dirty, ramp_reset;
    /* Started: the chip takes a voice up at its next 32-sample frame,
     * from its first sample; until then it neither sounds nor moves. */
    bool           wait_frame;
    /* ADPCM: the last decoded block, both channels */
    int32_t        cached_block;
    uint32_t       cached_data;
    int16_t        cache[2][72];
    /* The interpolator's window: the voice's frames in the order it plays
     * them (loop laps and packets joined), numbered from abase = frame 0 of
     * the buffer's current lap or the head packet. Frames [rlo, ra) are in
     * the ring; the reader is at frame rd_f of the buffer, or of packet
     * rd_q after the head. */
    float          ring[2][RING];
    int64_t        abase, rlo, ra;
    uint32_t       rd_f;
    int            rd_q;
    bool           rd_reset;
    /* Packet queue (streams): the head packet is desc.data/desc.bytes. */
    bool           queued;
    packet         q[MAX_PACKETS];
    int            q_head, q_count;
    loons_packet_done_fn done;
    void          *done_user;
} voice;

static voice voices[MAX_VOICES];

/* The voice processor's resampler: an eight-point Lagrange interpolator,
 * frames -3..+4 around a 16.16 cursor, its weights tabled for 256 steps of
 * the fraction and rounded to 1/65536, blended between adjacent steps; a
 * whole frame is taken as it is. Measured on retail hardware (the probes
 * behind hakuX-lr's resample.c and xemu pull request 3105, as summed up by
 * the Ninja Gaiden Black native port; facts only). */
static float lagrange[257][8];

/* The voice processor's attenuation, measured on retail hardware (the
 * probes behind hakuX-lr's vp.c, as the Ninja Gaiden Black native port
 * sums them up; facts only). DirectSound writes a route's level as
 * min(floor(-mB * 64 / 100), 0xFFF), 1/64 dB steps; the chip turns that
 * into a gain in 1/16384: straight lines between whole decibels through
 * round(4095 * 10^(-k / 20)), rounded down, and from 48 dB a straight line
 * to nothing at 63 dB. */
static uint32_t att_nodes[64];

static float hw_gain(float lin)
{
    uint32_t att, n0, n1;
    double mb;

    if (lin >= 1.0f)
        return 1.0f;
    if (lin <= 0.0f)
        return 0.0f;
    mb = 2000.0 * log10((double)lin);
    att = -mb * 64.0 / 100.0 >= 4095.0 ? 0xFFF : (uint32_t)floor(-mb * 64.0 / 100.0);
    if (att == 0)
        return 1.0f;
    if (att >= 63 * 64)
        return 0.0f;
    n0 = att_nodes[att >> 6];
    n1 = att_nodes[(att >> 6) + 1];
    return (float)((256 * n0 - 4 * (n0 - n1) * (att & 63)) >> 6) / 16384.0f;
}

/* The sample's place in the voice processor's 32-sample frame. */
static uint32_t hw_phase;

/* At a frame's start: the routes glide from where the last frame ended to
 * the voice's levels now; a voice that starts glides up from silence. */
/* The HRTF glide's slope for this frame, and whether there is one. */
static void hrtf_latch(voice *v)
{
    v->hrtf_still = true;
    for (int ear = 0; ear < 2; ear++)
        for (int k = 0; k < LOONS_HRTF_TAPS; k++) {
            v->hrtf_dh[ear][k] = v->hrtf_to[ear][k] - v->hrtf_from[ear][k];
            if (v->hrtf_dh[ear][k] != 0.0f)
                v->hrtf_still = false;
        }
}

static void ramp_frame(voice *v)
{
    if (v->target_dirty) {
        float g = v->volume * v->headroom;
        for (int ch = 0; ch < 2; ch++)
            for (int b = 0; b < COLUMNS; b++)
                v->target[ch][b] = hw_gain(g * v->gain[ch][b]);
        v->target_dirty = false;
    }
    if (v->ramp_reset) {
        memset(v->to, 0, sizeof v->to);
        v->ramp_reset = false;
    }
    memcpy(v->from, v->to, sizeof v->from);
    memcpy(v->to, v->target, sizeof v->to);
    v->ncols = 0;
    for (int b = 0; b < COLUMNS; b++)
        if (v->from[0][b] != 0.0f || v->to[0][b] != 0.0f || v->from[1][b] != 0.0f || v->to[1][b] != 0.0f)
            v->cols[v->ncols++] = (uint8_t)b;
    if (v->hrtf) {
        memcpy(v->hrtf_from, v->hrtf_to, sizeof v->hrtf_from);
        memcpy(v->hrtf_to, v->hrtf_h, sizeof v->hrtf_to);
        memcpy(v->delay_from, v->delay_to, sizeof v->delay_from);
        memcpy(v->delay_to, v->ear_delay, sizeof v->delay_to);
        hrtf_latch(v);
    }
}

/* The routes' gains at a sample n (0..31) of the frame. */
static void ramp_gains(voice *v, uint32_t n, float rg[2][COLUMNS])
{
    float t = (float)(n + 1) / 32.0f;
    v->ramp_t = t;
    for (int ch = 0; ch < v->desc.channels; ch++)
        for (int j = 0; j < v->ncols; j++) {
            int b = v->cols[j];
            rg[ch][b] = v->from[ch][b] + (v->to[ch][b] - v->from[ch][b]) * t;
        }
}
static SDL_Mutex *lock;
static SDL_AudioStream *stream;
static int out_channels = 2;        /* 2, 6 for 5.1 or 8 for 7.1 */
static bool out_mono;               /* 2 channels, both the mono fold */
static SDL_Thread *pacer;
static SDL_AtomicInt pacer_quit;

static SDL_IOStream *dump;
static Uint64 dump_frames;
static int dump_channels;           /* the output's as the dump began; it stops at a change */
static bool stats;
static float stat_peak, stat_send, stat_room;  /* peaks: output, reverb in, reverb out */
static Uint64 stat_clipped, stat_frames;

/* ── Helpers ──────────────────────────────────────────────────────────── */

static float db100_to_gain(int32_t v)
{
    if (v <= -10000)
        return 0.0f;
    return powf(10.0f, (float)v / 2000.0f);
}

static voice *get(int id)
{
    if (id <= 0 || id > MAX_VOICES || !voices[id - 1].used)
        return NULL;
    return &voices[id - 1];
}

static const uint8_t *guest(uint32_t va)
{
    return (const uint8_t *)((uintptr_t)va + g_xbox_mem_offset);
}

static uint32_t spb(const voice *v)
{
    return v->desc.samples_per_block ? v->desc.samples_per_block : 64;
}

static uint32_t frame_bytes(const voice *v)
{
    return (v->desc.format == LOONS_FMT_PCM8 ? 1 : 2) * (uint32_t)v->desc.channels;
}

static uint32_t frames_of(const voice *v, uint32_t bytes)
{
    if (v->desc.format == LOONS_FMT_XADPCM)
        return bytes / (XADPCM_BLOCK * (uint32_t)v->desc.channels) * spb(v);
    return bytes / frame_bytes(v);
}

static uint32_t total_frames(const voice *v)
{
    return v->desc.data ? frames_of(v, v->desc.bytes) : 0;
}

static uint32_t bytes_to_frames(const voice *v, uint32_t bytes)
{
    if (v->desc.format == LOONS_FMT_XADPCM)
        return bytes / (XADPCM_BLOCK * (uint32_t)v->desc.channels) * spb(v);
    return bytes / frame_bytes(v);
}

static uint32_t frames_to_bytes(const voice *v, uint32_t frames)
{
    if (v->desc.format == LOONS_FMT_XADPCM)
        return frames / spb(v) * XADPCM_BLOCK * (uint32_t)v->desc.channels;
    return frames * frame_bytes(v);
}

/* A rate in Hz as the chip plays it: DirectSound's XAudioCalculatePitch
 * (4531: 0x0024C882, 4096 log2 by fyl2x and fistp; 3936 and 4928 the
 * same) makes it a pitch in 4096ths of an octave, 4096 log2(hz * (1 /
 * 48000.0f)) rounded to nearest (0 at 48 kHz); a 3D voice adds its Doppler
 * pitch (0x0024B2C9) and the sum is clamped to -32767..8191. The voice
 * processor steps 2^(pitch / 4096) frames a sample on a 16.16 cursor. */
static void update_step(voice *v, uint32_t hz)
{
    uint32_t rate = hz ? hz : v->desc.sample_rate;
    double pitch;

    v->freq_hz = hz;
    if (!rate) {
        v->step = 0.0;
        return;
    }
    pitch = rate == 48000 ? 0.0 : nearbyint(4096.0 * log2((double)rate * (double)(1.0f / 48000.0f)));
    pitch += v->doppler;
    if (pitch > 8191.0) pitch = 8191.0;
    if (pitch < -32767.0) pitch = -32767.0;
    v->step = pitch == 0.0 ? 1.0 : nearbyint(exp2(pitch / 4096.0) * 65536.0) / 65536.0;
}

/* ── Headphones: a spherical head ─────────────────────────────────────
 * The textbook structural model of a head (a sphere of radius 8.75 cm,
 * ears at its sides): the far ear hears a sound later, by Woodworth's
 * (a/c)(phi + sin phi) for a source at lateral angle phi, and the head
 * shadows it -- a one-pole, one-zero filter whose high frequencies rise to
 * +6 dB at the ear facing the sound and fall to -20 dB at 150 degrees from
 * it. Our own code from the model's formulas; no measured data. Front and
 * back sound alike to a sphere, so sounds behind lose some top end (a
 * pinna's shadow, roughly). Mono 3D voices only. */
#define HEAD_RADIUS 0.0875f
#define SOUND_SPEED 343.0f

static void ear_filter(voice *v, int ear, float cos_to_ear)
{
    /* alpha(theta) with alpha_min 0.1 at theta_min 150 degrees */
    const float amin = 0.1f, tmin = 150.0f;
    float th = acosf(cos_to_ear < -1.0f ? -1.0f : cos_to_ear > 1.0f ? 1.0f : cos_to_ear) * 57.2957795f;
    float alpha = (1.0f + amin * 0.5f) + (1.0f - amin * 0.5f) * cosf(th / tmin * 3.14159265f);
    float beta = 2.0f * SOUND_SPEED / HEAD_RADIUS;   /* 2 w0 */
    float k = 2.0f * LOONS_MIX_RATE / beta;            /* bilinear transform */
    float a0 = 1.0f + k;
    v->ear_b0[ear] = (1.0f + alpha * k) / a0;
    v->ear_b1[ear] = (1.0f - alpha * k) / a0;
    v->ear_a1[ear] = (1.0f - k) / a0;
}

/* One sample through both ears: e[0] left, e[1] right. */
static void ears_process(voice *v, float s, float e[2])
{
    v->ear_line[v->ear_pos & 63] = s;
    for (int ear = 0; ear < 2; ear++) {
        float d = v->ear_delay_now[ear], t = v->ear_delay[ear], x, y;
        uint32_t i;
        float f;
        if (v->hrtf)        /* the chip's: across the 32-sample frame */
            d = v->delay_from[ear] + (v->delay_to[ear] - v->delay_from[ear]) * v->ramp_t;
        else                /* the model head: under 0.1 sample a sample (a jump clicks) */
            d += t - d > 0.05f ? 0.05f : t - d < -0.05f ? -0.05f : t - d;
        v->ear_delay_now[ear] = d;
        i = (uint32_t)d;
        f = d - (float)i;
        x = v->ear_line[(v->ear_pos - i) & 63];
        x += (v->ear_line[(v->ear_pos - i - 1) & 63] - x) * f;
        if (v->hrtf) {
            const float *h0 = v->hrtf_from[ear], *dh = v->hrtf_dh[ear];
            float *in, acc = 0.0f, rt = v->ramp_t;
            uint32_t p = ear ? v->hrtf_xp : (v->hrtf_xp + LOONS_HRTF_TAPS - 1) % LOONS_HRTF_TAPS;
            if (!ear)
                v->hrtf_xp = p;
            in = v->hrtf_x[ear] + p;
            in[0] = in[LOONS_HRTF_TAPS] = x;
            if (v->hrtf_still)
                for (int k = 0; k < LOONS_HRTF_TAPS; k++)
                    acc += h0[k] * in[k];
            else
                for (int k = 0; k < LOONS_HRTF_TAPS; k++)
                    acc += (h0[k] + dh[k] * rt) * in[k];
            e[ear] = acc;
            continue;
        }
        y = v->ear_b0[ear] * x + v->ear_b1[ear] * v->ear_x1[ear] - v->ear_a1[ear] * v->ear_y1[ear];
        v->ear_x1[ear] = x;
        v->ear_y1[ear] = y;
        /* behind: some of a ~4 kHz low-pass */
        v->ear_lp[ear] += 0.41f * (y - v->ear_lp[ear]);
        e[ear] = y + v->ear_rear * (v->ear_lp[ear] - y);
    }
    v->ear_pos++;
}

/* What a bin takes of the two ears: left bins the left (0), right bins
 * the right (1), the centre and LFE both (2: their mean). */
static const uint8_t ear_of[COLUMNS] = {
    [LOONS_BIN_FRONT_LEFT] = 0, [LOONS_BIN_FRONT_RIGHT] = 1, [LOONS_BIN_FRONT_CENTER] = 2,
    [LOONS_BIN_LOW_FREQUENCY] = 2, [LOONS_BIN_BACK_LEFT] = 0, [LOONS_BIN_BACK_RIGHT] = 1,
    [LOONS_BIN_3D_FRONT_LEFT] = 0, [LOONS_BIN_3D_FRONT_RIGHT] = 1,
    [LOONS_BIN_3D_BACK_LEFT] = 0, [LOONS_BIN_3D_BACK_RIGHT] = 1, [SEND] = 2,
    [SIDE_LEFT] = 0, [SIDE_RIGHT] = 1,
};

/* The 3D gain a speaker bin takes: left or right, both for the others. */
static float side_gain(const voice *v, uint32_t bin)
{
    if (bin == LOONS_BIN_FRONT_LEFT || bin == LOONS_BIN_BACK_LEFT)
        return v->g3d[0];
    if (bin == LOONS_BIN_FRONT_RIGHT || bin == LOONS_BIN_BACK_RIGHT)
        return v->g3d[1];
    return 0.5f * (v->g3d[0] + v->g3d[1]);
}

/* The reverb send of a 3D voice takes its distance gain but not its pan:
 * DirectSound's per-bin volumes (3936: 0x002860C0) give the I3DL2 bin the
 * voice's distance attenuation plus its I3DL2 room level (0x0028812E).
 * (The room path's own extra rolloff, flRoomRolloffFactor, is 0 in both
 * listeners Loons sets.) */
/* A 3D voice's default mixbins are the 3D bins (6-9), each a corner of the
 * room: its pan, model head or HRTF works out a gain for each corner as for
 * the corner speaker, and the voice then feeds the 3D bin in its place, for
 * the effects chain to take to the speakers (chain()). */
static uint32_t speaker_of(uint32_t bin)
{
    static const uint8_t corner[4] = { LOONS_BIN_FRONT_LEFT, LOONS_BIN_FRONT_RIGHT,
                                       LOONS_BIN_BACK_LEFT, LOONS_BIN_BACK_RIGHT };
    return bin >= 6 && bin <= 9 ? corner[bin - 6] : bin;
}

static void update_gains(voice *v)
{
    bool sends = false, corners = false, speakers = false;

    v->target_dirty = true;
    float dist = v->desc.positional ? v->dist : 1.0f;

    /* A 2D voice's default mixbins come from DirectSound (in 4531 the
     * front pair for mono and stereo, dsound_hle.c); a voice that feeds
     * the centre or backs has them folded into each side on stereo
     * output below, as the console does. */
    for (int i = 0; i < v->desc.bin_count; i++) {
        uint32_t b = v->desc.bins[i].bin;
        corners |= b >= LOONS_BIN_3D_FRONT_LEFT && b <= LOONS_BIN_3D_BACK_RIGHT;
        speakers |= b < LOONS_BIN_SPEAKERS;
    }
    corners = corners && !speakers;

    memset(v->gain, 0, sizeof v->gain);
    for (int i = 0; i < v->desc.bin_count; i++) {
        int ch = v->desc.channels == 1 ? 0 : i % v->desc.channels;
        uint32_t bin = speaker_of(v->desc.bins[i].bin);
        if (bin < LOONS_BIN_SPEAKERS && v->pan6) {
            /* 5.1: the loudest speaker bin's level, spread over the
             * corners by where the voice is (a stereo voice's two channels
             * both, halved). */
            float level = db100_to_gain(v->desc.bins[i].volume) * v->direct /
                          (v->desc.channels == 1 ? 1.0f : (float)v->desc.channels);
            for (int b = 0; b < LOONS_BIN_SPEAKERS; b++)
                if (level * v->g6[b] > v->gain[ch][b])
                    v->gain[ch][b] = level * v->g6[b];
        } else if (bin < LOONS_BIN_SPEAKERS && v->hrtf && (v->hrtf_back > 0.0f || v->hrtf_side > 0.0f) &&
                   (bin == LOONS_BIN_FRONT_LEFT || bin == LOONS_BIN_FRONT_RIGHT)) {
            /* HRTF on 5.1: a front bin's ear feeds the back speaker of its
             * side too, the voice's level shared between front and back
             * (on 7.1 with the side speaker as well) */
            float g = db100_to_gain(v->desc.bins[i].volume) * side_gain(v, bin) * v->direct;
            v->gain[ch][bin] = g * v->hrtf_front;
            v->gain[ch][bin == LOONS_BIN_FRONT_LEFT ? LOONS_BIN_BACK_LEFT : LOONS_BIN_BACK_RIGHT] = g * v->hrtf_back;
            v->gain[ch][bin == LOONS_BIN_FRONT_LEFT ? SIDE_LEFT : SIDE_RIGHT] = g * v->hrtf_side;
        } else if (bin < LOONS_BIN_SPEAKERS && v->hrtf && corners &&
                   (bin == LOONS_BIN_BACK_LEFT || bin == LOONS_BIN_BACK_RIGHT)) {
            /* HRTF: the back corners take the back share, through the
             * front ones (above); none when it is all front */
        } else if (bin < LOONS_BIN_SPEAKERS)
            v->gain[ch][bin] = db100_to_gain(v->desc.bins[i].volume) * side_gain(v, bin) * v->direct *
                               (v->hrtf ? v->hrtf_front : 1.0f);
        else if (bin == LOONS_BIN_I3DL2) {
            v->gain[ch][SEND] = db100_to_gain(v->desc.bins[i].volume) * v->room * dist;
            sends = true;
        } else {
            static uint32_t seen;
            if (bin < 32 && !(seen & (1u << bin))) {
                seen |= 1u << bin;
                SDL_Log("audio: mixbin %u (effect send) not mixed yet", bin);
            }
        }
    }
    /* A 3D voice whose mixbins name no reverb send feeds it all the same. */
    if (v->desc.positional && !sends)
        for (int ch = 0; ch < v->desc.channels; ch++)
            v->gain[ch][SEND] = v->room * dist / (float)v->desc.channels;
    /* Fed the 3D bins: the corner speakers' gains go to them instead. */
    if (corners)
        for (int ch = 0; ch < 2; ch++) {
            static const uint8_t corner[4] = { LOONS_BIN_FRONT_LEFT, LOONS_BIN_FRONT_RIGHT,
                                               LOONS_BIN_BACK_LEFT, LOONS_BIN_BACK_RIGHT };
            for (int k = 0; k < 4; k++) {
                v->gain[ch][LOONS_BIN_3D_FRONT_LEFT + k] = v->gain[ch][corner[k]];
                v->gain[ch][corner[k]] = 0.0f;
            }
        }
}

/* ── Xbox ADPCM ───────────────────────────────────────────────────────────
 * IMA ADPCM in 36-byte blocks per channel: a 4-byte header (int16 sample,
 * uint8 step index, reserved) then 32 bytes of nibbles, low nibble first.
 * Multichannel blocks interleave the channels four bytes at a time. A block
 * yields 64 samples: the header sample, then 63 nibbles (the last nibble of
 * a block is not played). */

static const int16_t ima_steps[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767,
};
static const int8_t ima_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static void decode_block(voice *v, uint32_t data, uint32_t block)
{
    int chs = v->desc.channels;
    const uint8_t *b = guest(data + block * XADPCM_BLOCK * (uint32_t)chs);
    uint32_t n = spb(v);

    for (int ch = 0; ch < chs; ch++) {
        const uint8_t *h = b + ch * 4;
        int pred = (int16_t)(h[0] | h[1] << 8);
        int idx = h[2] > 88 ? 88 : h[2];
        uint32_t out = 0;

        v->cache[ch][out++] = (int16_t)pred;
        for (uint32_t word = 0; word < 8 && out < n; word++) {
            const uint8_t *d = b + 4 * chs + (word * chs + ch) * 4;
            for (int byte = 0; byte < 4 && out < n; byte++) {
                for (int half = 0; half < 2 && out < n; half++) {
                    int nib = (d[byte] >> (half * 4)) & 15;
                    int step = ima_steps[idx];
                    int diff = step >> 3;
                    if (nib & 1) diff += step >> 2;
                    if (nib & 2) diff += step >> 1;
                    if (nib & 4) diff += step;
                    pred += (nib & 8) ? -diff : diff;
                    if (pred > 32767) pred = 32767;
                    if (pred < -32768) pred = -32768;
                    idx += ima_index[nib];
                    if (idx < 0) idx = 0;
                    if (idx > 88) idx = 88;
                    v->cache[ch][out++] = (int16_t)pred;
                }
            }
        }
    }
    v->cached_block = (int32_t)block;
    v->cached_data = data;
}

static float sample_at(voice *v, uint32_t data, int ch, uint32_t frame)
{
    switch (v->desc.format) {
    case LOONS_FMT_PCM8:
        return ((float)guest(data)[frame * v->desc.channels + ch] - 128.0f) / 128.0f;
    case LOONS_FMT_PCM16: {
        const uint8_t *p = guest(data) + (frame * v->desc.channels + ch) * 2;
        return (float)(int16_t)(p[0] | p[1] << 8) / 32768.0f;
    }
    case LOONS_FMT_XADPCM: {
        uint32_t block = frame / spb(v);
        if ((int32_t)block != v->cached_block || data != v->cached_data)
            decode_block(v, data, block);
        return (float)v->cache[ch][frame % spb(v)] / 32768.0f;
    }
    }
    return 0.0f;
}

/* The next frame the voice plays after the reader's: false at the end of
 * a buffer that does not loop, or of the packets queued so far. */
static bool read_frame(voice *v, float f[2])
{
    uint32_t data, n;

    if (v->queued) {
        for (;;) {
            const packet *p;
            if (v->rd_q >= v->q_count)
                return false;
            p = &v->q[(v->q_head + v->rd_q) % MAX_PACKETS];
            n = frames_of(v, p->bytes);
            if (v->rd_f < n) {
                data = p->addr;
                break;
            }
            v->rd_q++;
            v->rd_f = 0;
        }
    } else {
        uint32_t total = total_frames(v), ls, le;
        ls = v->looping ? v->loop_start : 0;
        le = (v->looping && v->loop_len) ? v->loop_start + v->loop_len : total;
        if (le > total) le = total;
        if (ls >= le) ls = 0;
        if (v->rd_f >= le) {
            if (!v->looping || ls >= le)
                return false;
            v->rd_f = ls;
        }
        data = v->desc.data;
    }
    for (int ch = 0; ch < v->desc.channels; ch++)
        f[ch] = sample_at(v, data, ch, v->rd_f);
    v->rd_f++;
    return true;
}

static float ring_at(const voice *v, int ch, int64_t a)
{
    return a >= v->rlo && a < v->ra ? v->ring[ch][a & (RING - 1)] : 0.0f;
}

/* The voice's channel ch at its cursor (frame pos of the buffer's lap or
 * the head packet), through the interpolator. */
static float interp(voice *v, int ch, double pos)
{
    uint32_t f0 = (uint32_t)pos;
    uint32_t frac = (uint32_t)((pos - (double)f0) * 65536.0);
    int64_t a = v->abase + f0;
    const float *w0, *w1;
    float t, acc = 0.0f;

    if (v->rd_reset) {      /* a new start: no frames before it */
        v->abase = 0;
        v->rlo = v->ra = a = f0;
        v->rd_f = f0;
        v->rd_q = 0;
        v->rd_reset = false;
    }
    while (v->ra <= a + 4) {
        float f[2];
        if (!read_frame(v, f))
            break;
        for (int c = 0; c < v->desc.channels; c++)
            v->ring[c][v->ra & (RING - 1)] = f[c];
        v->ra++;
        if (v->ra - v->rlo > RING)
            v->rlo = v->ra - RING;
    }
    if (!frac)
        return ring_at(v, ch, a);
    w0 = lagrange[frac >> 8];
    w1 = lagrange[(frac >> 8) + 1];
    t = (float)(frac & 255) / 256.0f;
    if (a - 3 >= v->rlo && a + 4 < v->ra) {     /* the whole window in the ring */
        const float *r = v->ring[ch];
        for (int k = 0; k < 8; k++)
            acc += (w0[k] + (w1[k] - w0[k]) * t) * r[(a + k - 3) & (RING - 1)];
    } else
        for (int k = 0; k < 8; k++)
            acc += (w0[k] + (w1[k] - w0[k]) * t) * ring_at(v, ch, a + k - 3);
    return acc;
}

/* ── Mixing ───────────────────────────────────────────────────────────── */

/* Make the head of the queue the voice's data (or none). */
static void load_head(voice *v)
{
    if (v->q_count) {
        v->desc.data = v->q[v->q_head].addr;
        v->desc.bytes = v->q[v->q_head].bytes;
    } else {
        v->desc.data = 0;
        v->desc.bytes = 0;
    }
    v->cached_block = -1;
}

static void pop_head(voice *v, bool flushed)
{
    packet p = v->q[v->q_head];

    v->abase += frames_of(v, p.bytes);
    if (v->rd_q > 0)
        v->rd_q--;
    else
        v->rd_reset = true;
    v->q_head = (v->q_head + 1) % MAX_PACKETS;
    v->q_count--;
    load_head(v);
    if (v->done)
        v->done(v->done_user, p.tag, flushed);
}

/* A packet-queue voice: play the head packet, moving to the next one at its
 * end without a gap (the fraction of a frame carries over); the
 * interpolator reads on into the packets queued after it. */
/* One output sample of a voice at its cursor, sample n (0..31) of the
 * chip's frame, added into the bins: through the HRTF or the model head
 * (each bin the ear on its side; the reverb send as is) or straight. */
static void mix_sample(voice *v, float row[COLUMNS], uint32_t n)
{
    float rg[2][COLUMNS];

    if (!n)
        ramp_frame(v);
    ramp_gains(v, n, rg);
    for (int ch = 0; ch < v->desc.channels; ch++) {
        float s = interp(v, ch, v->pos);
        if (v->ears) {
            float e[3];
            ears_process(v, s, e);
            e[2] = 0.5f * (e[0] + e[1]);
            for (int j = 0; j < v->ncols; j++) {
                int b = v->cols[j];
                row[b] += (b == SEND ? s : e[ear_of[b]]) * rg[ch][b];
            }
        } else
            for (int j = 0; j < v->ncols; j++) {
                int b = v->cols[j];
                row[b] += s * rg[ch][b];
            }
    }
}

static void mix_queue(voice *v, float bins[][COLUMNS], int frames)
{
    for (int i = 0; i < frames; i++) {
        uint32_t total;

        while (v->q_count && v->pos >= (total = total_frames(v))) {
            v->pos -= total;
            pop_head(v, false);
        }
        if (!v->q_count) {
            v->pos = 0;
            v->rd_reset = true;
            return;
        }
        uint32_t n = (hw_phase + (uint32_t)i) & 31;
        if (v->wait_frame) {
            if (n)
                continue;
            v->wait_frame = false;
        }
        mix_sample(v, bins[i], n);
        v->pos += v->step;
    }
}

static void mix_voice(voice *v, float bins[][COLUMNS], int frames)
{
    uint32_t total = total_frames(v);
    uint32_t ls, le;

    if (!total)
        return;
    ls = v->looping ? v->loop_start : 0;
    le = (v->looping && v->loop_len) ? v->loop_start + v->loop_len : total;
    if (le > total) le = total;
    if (ls >= le) ls = 0;

    for (int i = 0; i < frames; i++) {
        uint32_t n = (hw_phase + (uint32_t)i) & 31;
        if (v->wait_frame) {
            if (n)
                continue;
            v->wait_frame = false;
        }
        /* Wrap before taking this frame's sample, not instead of it:
         * skipping the frame left one silent output sample per lap of a
         * looping buffer, a click ~2.7 times a second under streamed music
         * (64 KB ring at 44.1 kHz), and lost a frame of time per lap. */
        if (v->pos >= le) {
            if (!v->looping) {
                v->playing = false;
                return;
            }
            v->pos -= (le - ls);
            v->abase += le - ls;
            if (v->pos < ls) {
                v->pos = ls;
                v->rd_reset = true;
            }
        }

        mix_sample(v, bins[i], n);
        v->pos += v->step;
    }
}

static void write_dump_header(void)
{
    /* RIFF/WAVE, IEEE float, the output's channels, sizes patched as the
     * file grows. */
    uint32_t fb = 4u * (uint32_t)dump_channels;
    uint32_t data = (uint32_t)(dump_frames * fb);
    uint8_t h[44];
    memcpy(h, "RIFF", 4);
    *(uint32_t *)(h + 4) = 36 + data;
    memcpy(h + 8, "WAVEfmt ", 8);
    *(uint32_t *)(h + 16) = 16;
    *(uint16_t *)(h + 20) = 3;
    *(uint16_t *)(h + 22) = (uint16_t)dump_channels;
    *(uint32_t *)(h + 24) = LOONS_MIX_RATE;
    *(uint32_t *)(h + 28) = LOONS_MIX_RATE * fb;
    *(uint16_t *)(h + 32) = (uint16_t)fb;
    *(uint16_t *)(h + 34) = 32;
    memcpy(h + 36, "data", 4);
    *(uint32_t *)(h + 40) = data;
    SDL_SeekIO(dump, 0, SDL_IO_SEEK_SET);
    SDL_WriteIO(dump, h, sizeof h);
    SDL_SeekIO(dump, 0, SDL_IO_SEEK_END);
}

/* 5.1 on the Xbox is Dolby Digital only, and its AC-3 encoder (the EP
 * DSP) low-passes the LFE channel before coding it: four cascaded
 * direct-form-I biquads, switched on by DirectSound's parameter block
 * (GunValkyrie Recomp's facts, XDK 4134). That is the AC-3 standard's encoder note, an 8th
 * order elliptic filter at 120 Hz. Its coefficients are in the chip's ROM,
 * not in the game, so the ripple and stop band are tools/lfe_filter.py's
 * choice (0.1 dB, 80 dB): gain never above 0 dB. Double precision, as the
 * EP keeps its own error feedback for this filter. */
static const double lfe_sos[4][5] = {   /* b0, b1, b2, a1, a2 */
    { 9.8971985107260412e-05, -0.00019703295573479039, 9.8971985107260439e-05, -1.9881104554205733, 0.98816170647140378 },
    { 1, -1.9987465017111001, 1.0000000000000002, -1.9914324896130544, 0.99156229491165926 },
    { 1, -1.9993629710349323, 1, -1.9953190989152105, 0.99553253533959918 },
    { 1, -1.9995009059696862, 1.0000000000000002, -1.9984012638472823, 0.9986599224031254 },
};
static double lfe_state[4][4];          /* x1, x2, y1, y2 per section */

static float lfe_lowpass(float in)
{
    double x = in;

    for (int s = 0; s < 4; s++) {
        const double *c = lfe_sos[s];
        double *z = lfe_state[s];
        double y = c[0] * x + c[1] * z[0] + c[2] * z[1] - c[3] * z[2] - c[4] * z[3];

        if (fabs(y) < 1e-25)            /* -500 dB: never slow denormals in silence */
            y = 0.0;
        z[1] = z[0];
        z[0] = x;
        z[3] = z[2];
        z[2] = y;
        x = y;
    }
    return (float)x;
}

/* The rest of the DSP effects image, which the Xbox runs on the mixbins
 * every frame after the reverb: what it does to the speaker bins, measured
 * on Loons' own image (StartUp/SFX/xaudiodsp.bin, four effects;
 * tools/dsp_chain.py; loons-facts.md). The speaker bins 0-5 pass at unity.
 * The 3D bins 6-9 (with the reverb in them) go through its effect 3, a
 * crosstalk canceller, to their corner speakers FL, FR, BL, BR, nothing
 * into the centre or LFE. Per pair (6-7 front, 8-9 back) each side takes
 * away a low-passed, delayed copy of the other side's output:
 *   c_left[n] = r c_left[n - 1] + g y_right[n - 11],
 *   y_left[n] = x_left[n] - c_left[n]
 * and the same the other way, g = 0.0585 and r = 0.924 (the impulse
 * response: -0.0585 across at 11 samples, falling by 0.924 a sample). On
 * random input this matches the image's DSP code to 1e-6, every sample.
 * The FX sends (effects 0 and 1, bins 16, 17 and 29) are not mixed: the
 * game's mixbins name none. */
#define XTLK_DELAY 11
static float xtlk_ring[4][XTLK_DELAY];  /* the outputs FL FR BL BR, the last 11 */
static float xtlk_c[4];                 /* each output's low-passed cross term */
static int xtlk_pos;

static float xtlk_flush(float v)
{
    return fabsf(v) < 1e-20f ? 0.0f : v;    /* end the feedback at zero, not in denormals */
}

static void chain(float bins[][COLUMNS], int frames)
{
    const float g = 0.0585f, r = 0.924f;

    for (int i = 0; i < frames; i++) {
        float *b = bins[i];
        int p = xtlk_pos;   /* the slot of y[n - 11], overwritten with y[n] */
        float y[4];

        xtlk_c[0] = xtlk_flush(r * xtlk_c[0] + g * xtlk_ring[1][p]);
        xtlk_c[1] = xtlk_flush(r * xtlk_c[1] + g * xtlk_ring[0][p]);
        xtlk_c[2] = xtlk_flush(r * xtlk_c[2] + g * xtlk_ring[3][p]);
        xtlk_c[3] = xtlk_flush(r * xtlk_c[3] + g * xtlk_ring[2][p]);
        y[0] = b[LOONS_BIN_3D_FRONT_LEFT] - xtlk_c[0];
        y[1] = b[LOONS_BIN_3D_FRONT_RIGHT] - xtlk_c[1];
        y[2] = b[LOONS_BIN_3D_BACK_LEFT] - xtlk_c[2];
        y[3] = b[LOONS_BIN_3D_BACK_RIGHT] - xtlk_c[3];
        for (int k = 0; k < 4; k++)
            xtlk_ring[k][p] = xtlk_flush(y[k]);
        xtlk_pos = p + 1 == XTLK_DELAY ? 0 : p + 1;
        b[LOONS_BIN_FRONT_LEFT] += y[0];
        b[LOONS_BIN_FRONT_RIGHT] += y[1];
        b[LOONS_BIN_BACK_LEFT] += y[2];
        b[LOONS_BIN_BACK_RIGHT] += y[3];
    }
}

/* Night mode: how loud the mix has been over a moment is brought towards a
 * middle level, quiet up and loud down (Concept of Love's Evener). On the
 * final speaker mix, a block of 96 frames (2 ms) at a time: nothing is held
 * back, and a block's own peak is known before it is played: where the gain
 * would take it past 0.98 it comes down over the block's first 16 samples
 * (what is over full scale in those is clamped as ever). The middle is
 * Loons' own mix in a match (docs/loons-facts.md), which therefore stays
 * about as loud as it is. */
#define NIGHT_BLOCK  96
#define NIGHT_MIDDLE -26.0f     /* dB, the stereo fold's mean power */

static float night_power, night_gain = 1.0f;

static float night_want(float level, int strength)
{
    float share = strength >= 2 ? 0.7f : 0.45f, most = strength >= 2 ? 12.0f : 6.0f;
    float up = (NIGHT_MIDDLE - level) * share;

    if (up > most)
        up = most;
    if (up > 0.0f) {                    /* what is all but silent stays so */
        float in = (level + 65.0f) / 15.0f;
        up *= in < 0.0f ? 0.0f : in > 1.0f ? 1.0f : in;
    }
    return powf(10.0f, up / 20.0f);
}

static void night_block(float *out, int frames, int chs, int strength)
{
    const float k = 0.70710678f, sec = (float)frames / LOONS_MIX_RATE;
    float power = 0.0f, peak = 0.0f, want, to;
    int glide;

    for (int i = 0; i < frames; i++) {
        const float *f = out + i * chs;
        float l = f[0], r = f[1];
        if (chs >= 6) {
            l += k * (f[LOONS_BIN_FRONT_CENTER] + f[LOONS_BIN_BACK_LEFT]);
            r += k * (f[LOONS_BIN_FRONT_CENTER] + f[LOONS_BIN_BACK_RIGHT]);
        }
        if (chs == 8) {
            l += k * f[6];
            r += k * f[7];
        }
        power += 0.5f * (l * l + r * r);
        for (int c = 0; c < chs; c++)
            if (fabsf(f[c]) > peak)
                peak = fabsf(f[c]);
    }
    power /= (float)frames;
    night_power += (power - night_power) * (1.0f - expf(-sec / (power > night_power ? 0.010f : 0.400f)));
    want = strength ? night_want(10.0f * log10f(night_power + 1e-12f), strength) : 1.0f;
    to = night_gain + (want - night_gain) * (1.0f - expf(-sec / (want < night_gain ? 0.005f : 0.150f)));
    if (!strength && fabsf(to - 1.0f) < 0.001f)
        to = 1.0f;                      /* turned off: glided back, then out of the way */
    if (strength && peak * to > 0.98f)
        to = 0.98f / peak;
    glide = to < night_gain && frames > 16 ? 16 : frames;
    for (int i = 0; i < frames; i++) {
        float g = i < glide ? night_gain + (to - night_gain) * (float)(i + 1) / (float)glide : to;
        for (int c = 0; c < chs; c++)
            out[i * chs + c] *= g;
    }
    night_gain = to;
}

static void night(float *out, int frames, int chs)
{
    int strength = loons_settings_get()->audio_night;

    if (!strength && night_gain == 1.0f) {
        night_power = 0.0f;
        return;
    }
    for (int i = 0; i < frames; i += NIGHT_BLOCK)
        night_block(out + i * chs, frames - i < NIGHT_BLOCK ? frames - i : NIGHT_BLOCK, chs, strength);
}

/* frames of chs floats (2, 6 or 8). */
static void mix_block(float *out, int frames, int chs)
{
    static float bins[BLOCK_FRAMES][COLUMNS];
    static float send[BLOCK_FRAMES];
    static float room[BLOCK_FRAMES * 4];
    const float k = 0.70710678f;

    memset(bins, 0, sizeof(bins[0]) * (size_t)frames);
    static long solo = -1;
    if (solo < 0)   /* LOONS_AUDIO_SOLO=bytes: mix only buffers of that size */
        solo = getenv("LOONS_AUDIO_SOLO") ? atol(getenv("LOONS_AUDIO_SOLO")) : 0;
    SDL_LockMutex(lock);
    for (int i = 0; i < MAX_VOICES; i++)
        if (voices[i].used && voices[i].playing &&
            (!solo || voices[i].desc.bytes == (uint32_t)solo)) {
            if (voices[i].queued)
                mix_queue(&voices[i], bins, frames);
            else
                mix_voice(&voices[i], bins, frames);
        }
    hw_phase = (hw_phase + (uint32_t)frames) & 31;

    /* The mixbins' headroom. DirectSound's start-up (3936: 0x002857DC,
     * through CMcpxAPU_SetMixBinHeadroom 0x002850FA to APU method 0x200 +
     * 4 * bin; 4134 the same) gives mixbins 0-30 a headroom of 1 and bin
     * 31 0, a shift right by one: every bin we mix is halved, -6.02 dB,
     * the HRTF's sends too (measured on GunValkyrie's), before the reverb
     * and the output. Taken as it is for Loons' 4531 (its write not yet
     * found); the game never calls SetMixBinHeadroom itself. */
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < COLUMNS; c++)
            bins[i][c] *= 0.5f;

    /* The reverb: the Xbox's adds its four channels into the 3D bins 6-9,
     * with the 3D voices. */
    memset(room, 0, sizeof(float) * 4 * (size_t)frames);
    for (int i = 0; i < frames; i++)
        send[i] = bins[i][SEND];
    loons_reverb_process(send, room, frames);
    if (stats)
        for (int i = 0; i < frames; i++) {
            if (fabsf(send[i]) > stat_send) stat_send = fabsf(send[i]);
            for (int c = 0; c < 4; c++)
                if (fabsf(room[i * 4 + c]) > stat_room) stat_room = fabsf(room[i * 4 + c]);
        }
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < 4; c++)
            bins[i][LOONS_BIN_3D_FRONT_LEFT + c] += room[i * 4 + c];
    chain(bins, frames);

    if (chs >= 6) {
        /* 7.1's side pair goes past the effects chain, as loud as the chain
         * passes the front and back pairs (Loons' own image: unity, and
         * nothing of them into the LFE; other games' images differ). */
        for (int i = 0; i < frames; i++) {
            float *f = out + i * chs;
            memcpy(f, bins[i], 6 * sizeof(float));
            f[LOONS_BIN_LOW_FREQUENCY] = lfe_lowpass(bins[i][LOONS_BIN_LOW_FREQUENCY]);
            if (chs == 8) {
                f[6] = bins[i][SIDE_LEFT];
                f[7] = bins[i][SIDE_RIGHT];
            }
        }
    } else {
        /* Fold the speaker bins as the Xbox does: its encoder DSP (EP)
         * runs DirectSound's stereo or mono program (4531's in Loons, the
         * same coefficients as 3936's and 4134's: loons-facts.md) on the
         * five main bins, LFE left out: L = FL + k C + k BL, R =
         * FR + k C + k BR; mono, both channels (L + R) / 2. */
        for (int i = 0; i < frames; i++) {
            float *b = bins[i];
            float l = b[LOONS_BIN_FRONT_LEFT] + k * b[LOONS_BIN_FRONT_CENTER] + k * b[LOONS_BIN_BACK_LEFT];
            float r = b[LOONS_BIN_FRONT_RIGHT] + k * b[LOONS_BIN_FRONT_CENTER] + k * b[LOONS_BIN_BACK_RIGHT];

            if (out_mono)
                l = r = 0.5f * (l + r);
            out[i * 2] = l;
            out[i * 2 + 1] = r;
        }
    }
    SDL_UnlockMutex(lock);
    night(out, frames, chs);

    for (int i = 0; i < frames * chs; i++) {
        float x = out[i];

        if (stats) {
            float m = fabsf(x);
            if (m > stat_peak) stat_peak = m;
            if (m > 1.0f) stat_clipped++;
        }
        out[i] = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
    }

    if (dump && chs == dump_channels) {
        SDL_WriteIO(dump, out, (size_t)frames * 4 * (size_t)chs);
        dump_frames += (Uint64)frames;
        if (dump_frames % LOONS_MIX_RATE < (Uint64)frames)
            write_dump_header();
    }
    if (stats) {
        stat_frames += (Uint64)frames;
        if (stat_frames >= LOONS_MIX_RATE) {
            int playing = 0, looping = 0;

            SDL_LockMutex(lock);
            for (int i = 0; i < MAX_VOICES; i++)
                if (voices[i].used && voices[i].playing && !voices[i].queued) {
                    playing++;
                    looping += voices[i].looping;
                }
            SDL_UnlockMutex(lock);
            SDL_Log("audio: peak %.2f dBFS, %llu clipped frames in the last second, %d voices playing (%d looping); "
                    "reverb in %.1f dB, out %.1f dB",
                    stat_peak > 0 ? 20.0 * log10(stat_peak) : -120.0,
                    (unsigned long long)stat_clipped, playing, looping,
                    stat_send > 0 ? 20.0 * log10(stat_send) : -120.0,
                    stat_room > 0 ? 20.0 * log10(stat_room) : -120.0);
            if (getenv("LOONS_AUDIO_VOICES")) {
                SDL_LockMutex(lock);
                for (int i = 0; i < MAX_VOICES; i++)
                    if (voices[i].used && voices[i].playing && !voices[i].queued)
                        SDL_Log("audio:   voice %d data 0x%08x %u bytes%s", i + 1, voices[i].desc.data,
                                voices[i].desc.bytes, voices[i].looping ? " looping" : "");
                SDL_UnlockMutex(lock);
            }
            stat_frames = 0;
            stat_peak = stat_send = stat_room = 0;
            stat_clipped = 0;
        }
    }
}

/* While the options overlay is open the voices hold still: silence out, and
 * no play cursor moves. */
static SDL_AtomicInt paused;

void loons_mixer_set_paused(bool on)
{
    SDL_SetAtomicInt(&paused, on);
}

/* Up to BLOCK_FRAMES of the output, the master volume on it. */
static void fill(float *buf, int frames, int chs)
{
    /* The overlay's master volume, squared so the slider feels even. */
    float g = (float)loons_settings_get()->master_volume / 100.0f;

    g *= g;
    if (SDL_GetAtomicInt(&paused)) {
        memset(buf, 0, sizeof(float) * (size_t)chs * (size_t)frames);
        return;
    }
    mix_block(buf, frames, chs);
    if (g != 1.0f)
        for (int i = 0; i < frames * chs; i++)
            buf[i] *= g;
}

static void SDLCALL stream_cb(void *userdata, SDL_AudioStream *s, int additional, int total)
{
    float buf[BLOCK_FRAMES * MAX_OUT];
    int chs = (int)(intptr_t)userdata, fb = 4 * chs;

    if (chs != out_channels)        /* a stream being replaced (loons_mixer_apply_output) */
        return;
    while (additional > 0) {
        int frames = additional / fb;
        if (frames > BLOCK_FRAMES) frames = BLOCK_FRAMES;
        if (frames <= 0) frames = 1;
        fill(buf, frames, chs);
        SDL_PutAudioStreamData(s, buf, frames * fb);
        additional -= frames * fb;
    }
}

/* Without an audio device the game still needs its play cursors to move at
 * the real rate, or streaming code waits forever. */
static int SDLCALL pacer_main(void *unused)
{
    float buf[BLOCK_FRAMES * MAX_OUT];
    Uint64 start = SDL_GetTicksNS(), mixed = 0;

    while (!SDL_GetAtomicInt(&pacer_quit)) {
        Uint64 due = (SDL_GetTicksNS() - start) * LOONS_MIX_RATE / SDL_NS_PER_SECOND;
        while (mixed + BLOCK_FRAMES <= due) {
            if (!SDL_GetAtomicInt(&paused))
                mix_block(buf, BLOCK_FRAMES, out_channels);
            mixed += BLOCK_FRAMES;
        }
        SDL_Delay(2);
    }
    return 0;
}

/* ── API ──────────────────────────────────────────────────────────────── */

static SDL_Mutex *out_lock;         /* one change of output at a time */
static bool spatial;                /* playing through Windows' spatial sound */

int loons_mixer_channels(void) { return out_channels; }
bool loons_mixer_spatial_on(void) { return spatial; }

#ifdef _WIN32
static void spatial_fill(float *buf, int frames) { fill(buf, frames, MAX_OUT); }
#endif

/* The device with as many channels as are mixed: 6 for 5.1, 8 for 7.1 (SDL
 * folds them down itself if the device has fewer), else 2. */
static SDL_AudioStream *open_output(void)
{
    SDL_AudioSpec spec = { SDL_AUDIO_F32, 2, LOONS_MIX_RATE };
    SDL_AudioStream *s;

    spec.channels = out_channels;
    s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, stream_cb,
                                  (void *)(intptr_t)out_channels);
    if (s) {
        SDL_ResumeAudioStreamDevice(s);
        SDL_Log("audio: %s, 48 kHz %s", SDL_GetCurrentAudioDriver(),
                out_channels == 8 ? "7.1" : out_channels == 6 ? "5.1" : out_mono ? "mono" : "stereo");
    }
    return s;
}

static void set_channels(int n)
{
    SDL_LockMutex(lock);
    out_channels = n;
    memset(lfe_state, 0, sizeof lfe_state);
    for (int i = 0; i < MAX_VOICES; i++)
        if (voices[i].used)
            update_gains(&voices[i]);
    SDL_UnlockMutex(lock);
}

/* Opens what the setting asks for; out_lock held, nothing playing. */
static void start_output(void)
{
    int out = loons_settings_get()->audio_out;

#ifdef _WIN32
    if (out == LOONS_AUDIO_SPATIAL) {
        set_channels(MAX_OUT);
        spatial = loons_spatial_start(spatial_fill);
        if (spatial) {
            SDL_Log("audio: Windows' spatial sound, 48 kHz 7.1");
            return;
        }
        SDL_Log("audio: spatial sound is off in Windows, or missing: stereo");
    }
#endif
    set_channels(out == LOONS_AUDIO_SURROUND ? 6 : out == LOONS_AUDIO_SURROUND71 ? 8 : 2);
    if (SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO))
        stream = open_output();
    if (!stream && !pacer) {
        SDL_Log("audio: no output device (%s); mixing silently in real time", SDL_GetError());
        SDL_SetAtomicInt(&pacer_quit, 0);
        pacer = SDL_CreateThread(pacer_main, "loons_audio", NULL);
    }
}

static void stop_output(void)
{
#ifdef _WIN32
    if (spatial)
        loons_spatial_stop();
#endif
    spatial = false;
    if (stream) {
        SDL_DestroyAudioStream(stream);
        stream = NULL;
    }
    if (pacer) {
        SDL_SetAtomicInt(&pacer_quit, 1);
        SDL_WaitThread(pacer, NULL);
        pacer = NULL;
    }
}

static int playing_out = -1;        /* the setting start_output last ran for */

static bool two_channels(int out)
{
    return out == LOONS_AUDIO_STEREO || out == LOONS_AUDIO_MONO || out == LOONS_AUDIO_HEADPHONES;
}

void loons_mixer_apply_output(void)
{
    int out = loons_settings_get()->audio_out;

    if (!lock)
        return;
    SDL_LockMutex(out_lock);
    SDL_LockMutex(lock);
    out_mono = out == LOONS_AUDIO_MONO;
    SDL_UnlockMutex(lock);
    if (out != playing_out && !(two_channels(out) && two_channels(playing_out))) {
        stop_output();
        start_output();
    }
    playing_out = out;
    SDL_UnlockMutex(out_lock);
}

void loons_mixer_poll(void)
{
#ifdef _WIN32
    if (spatial && loons_spatial_ended()) {
        SDL_Log("audio: the spatial output ended (another device?), opening it again");
        SDL_LockMutex(out_lock);
        if (spatial) {
            stop_output();
            start_output();
        }
        SDL_UnlockMutex(out_lock);
    }
#endif
    /* Every 2 s, less often while it fails: a device since there was none (started with the headphones
     * off, say), or another one since spatial sound was not to be had.
     * SDL moves a stream it has open to a new default by itself. */
    {
        static Uint64 next, wait = 2000;
        bool again = false;

        if (!out_lock || SDL_GetTicks() < next)
            return;
        if (pacer) {
            int n = 0;
            if (SDL_WasInit(SDL_INIT_AUDIO) || SDL_InitSubSystem(SDL_INIT_AUDIO))
                SDL_free(SDL_GetAudioPlaybackDevices(&n));
            again = n > 0;
        }
#ifdef _WIN32
        if (!spatial && loons_settings_get()->audio_out == LOONS_AUDIO_SPATIAL)
            again = again || loons_spatial_device_changed();
#endif
        if (again) {
            SDL_LockMutex(out_lock);
            stop_output();
            start_output();
            SDL_UnlockMutex(out_lock);
        }
        wait = again && pacer ? SDL_min(wait * 2, 60000) : 2000;
        next = SDL_GetTicks() + wait;
    }
}

bool loons_mixer_init(void)
{
    const char *path = getenv("LOONS_AUDIO_DUMP");
    const char *st = getenv("LOONS_AUDIO_STATS");

    if (lock)
        return true;
    lock = SDL_CreateMutex();
    out_lock = SDL_CreateMutex();
    for (int k = 0; k <= 48; k++)
        att_nodes[k] = (uint32_t)floor(4095.0 * pow(10.0, -k / 20.0) + 0.5);
    for (int k = 49; k < 64; k++)
        att_nodes[k] = att_nodes[48] * (uint32_t)(63 - k) / 15;
    for (int r = 0; r <= 256; r++)
        for (int k = -3; k <= 4; k++) {
            double w = 1.0;
            for (int j = -3; j <= 4; j++)
                if (j != k)
                    w *= (r / 256.0 - j) / (double)(k - j);
            lagrange[r][k + 3] = (float)(floor(w * 65536.0 + 0.5) / 65536.0);
        }
    stats = st && *st && *st != '0';
    playing_out = loons_settings_get()->audio_out;
    out_mono = playing_out == LOONS_AUDIO_MONO;
    SDL_LockMutex(out_lock);
    start_output();
    SDL_UnlockMutex(out_lock);
    if (path && *path) {
        SDL_LockMutex(lock);
        dump_channels = out_channels;
        dump = SDL_IOFromFile(path, "wb");
        if (dump)
            write_dump_header();
        SDL_UnlockMutex(lock);
    }
    return true;
}

void loons_mixer_shutdown(void)
{
    if (!lock)
        return;
    SDL_LockMutex(out_lock);
    stop_output();
    SDL_UnlockMutex(out_lock);
    if (dump) {
        write_dump_header();
        SDL_CloseIO(dump);
        dump = NULL;
    }
}

void loons_mixer_lock(void) { SDL_LockMutex(lock); }
void loons_mixer_unlock(void) { SDL_UnlockMutex(lock); }

int loons_voice_create(const loons_voice_desc *desc)
{
    int id = 0;

    SDL_LockMutex(lock);
    for (int i = 0; i < MAX_VOICES; i++) {
        if (!voices[i].used) {
            voice *v = &voices[i];
            memset(v, 0, sizeof *v);
            v->used = true;
            v->desc = *desc;
            v->volume = 1.0f;
            v->headroom = 1.0f;
            v->g3d[0] = v->g3d[1] = 1.0f;
            v->direct = v->room = 1.0f;
            v->dist = 1.0f;
            v->cached_block = -1;
            v->rd_reset = true;
            v->ramp_reset = v->wait_frame = true;
            update_step(v, 0);
            update_gains(v);
            id = i + 1;
            break;
        }
    }
    SDL_UnlockMutex(lock);
    if (!id)
        SDL_Log("audio: out of voices");
    return id;
}

void loons_voice_destroy(int id)
{
    SDL_LockMutex(lock);
    if (get(id))
        voices[id - 1].used = false;
    SDL_UnlockMutex(lock);
}

/* Every voice gone at once, none reporting its packets (a warm reboot:
 * the guest memory they would report to is about to be reset). */
void loons_mixer_drop_voices(void)
{
    SDL_LockMutex(lock);
    for (int i = 0; i < MAX_VOICES; i++)
        voices[i].used = false;
    SDL_UnlockMutex(lock);
}

#define WITH_VOICE(id, body) do {               \
        voice *v;                               \
        SDL_LockMutex(lock);                    \
        if ((v = get(id)) != NULL) { body; }    \
        SDL_UnlockMutex(lock);                  \
    } while (0)

void loons_voice_set_data(int id, uint32_t addr, uint32_t bytes)
{
    WITH_VOICE(id, v->desc.data = addr; v->desc.bytes = bytes; v->pos = 0; v->cached_block = -1; v->rd_reset = true);
}

void loons_voice_play(int id, bool looping)
{
    WITH_VOICE(id, if (!v->playing) { v->rd_reset = v->ramp_reset = v->wait_frame = true; memset(v->from, 0, sizeof v->from); memset(v->to, 0, sizeof v->to); } v->playing = true; v->looping = looping; v->paused = false);
}

void loons_voice_stop(int id)
{
    WITH_VOICE(id, v->playing = false; v->paused = false);
}

void loons_voice_pause(int id, bool pause)
{
    WITH_VOICE(id,
        if (pause && v->playing) { v->playing = false; v->paused = true; }
        else if (!pause && v->paused) { v->playing = true; v->paused = false; });
}

bool loons_voice_playing(int id, bool *looping)
{
    bool playing = false;
    WITH_VOICE(id, playing = v->playing; if (looping) *looping = v->looping);
    return playing;
}

void loons_voice_set_position(int id, uint32_t byte_offset)
{
    WITH_VOICE(id, v->pos = bytes_to_frames(v, byte_offset); v->rd_reset = true);
}

uint32_t loons_voice_position(int id)
{
    uint32_t pos = 0;
    WITH_VOICE(id, pos = frames_to_bytes(v, (uint32_t)v->pos));
    return pos;
}

void loons_voice_set_loop_region(int id, uint32_t start, uint32_t length)
{
    WITH_VOICE(id, v->loop_start = bytes_to_frames(v, start); v->loop_len = bytes_to_frames(v, length); v->rd_reset = true);
}

void loons_voice_set_3d_distance(int id, float gain)
{
    WITH_VOICE(id, v->dist = gain; update_gains(v));
}

void loons_voice_set_3d(int id, float left, float right)
{
    WITH_VOICE(id, v->ears = false; v->hrtf = false; v->pan6 = false; v->g3d[0] = left; v->g3d[1] = right; update_gains(v));
}

static void set_ears(voice *v, float gain, float lateral, float front)
{
    float lat = lateral < -1.0f ? -1.0f : lateral > 1.0f ? 1.0f : lateral;
    float phi = asinf(lat < 0 ? -lat : lat);
    float itd = HEAD_RADIUS / SOUND_SPEED * (phi + sinf(phi)) * LOONS_MIX_RATE;   /* samples */
    v->pan6 = false;
    if (v->desc.channels != 1) {    /* stereo 3D buffers: the pan */
        float l = sqrtf(0.5f * (1.0f - lat)), r = sqrtf(0.5f * (1.0f + lat));
        v->ears = false;
        v->g3d[0] = gain * l;
        v->g3d[1] = gain * r;
        update_gains(v);
        return;
    }
    if (!v->ears) {                 /* start at the delays, not gliding from 0 */
        v->ear_delay_now[0] = lat > 0 ? itd : 0.0f;
        v->ear_delay_now[1] = lat < 0 ? itd : 0.0f;
    }
    v->ears = true;
    v->hrtf = false;
    v->ear_delay[0] = lat > 0 ? itd : 0.0f;     /* the far ear hears it later */
    v->ear_delay[1] = lat < 0 ? itd : 0.0f;
    ear_filter(v, 0, -lat);
    ear_filter(v, 1, lat);
    v->ear_rear = front < 0 ? -0.5f * front : 0.0f;
    /* -3 dB each ear, as the pan has straight ahead */
    v->g3d[0] = v->g3d[1] = gain * 0.70710678f;
    update_gains(v);
}

void loons_voice_set_3d_ears(int id, float gain, float lateral, float front)
{
    WITH_VOICE(id, set_ears(v, gain, lateral, front));
}

static void set_hrtf(voice *v, float gain, float h[2][LOONS_HRTF_TAPS], const float delay[2], float front,
                     float back, float side)
{
    v->pan6 = false;
    v->hrtf_front = front;
    v->hrtf_back = back;
    v->hrtf_side = side;
    if (v->desc.channels != 1) {    /* stereo 3D buffers: no HRTF (the APU's is for mono voices) */
        v->ears = v->hrtf = false;
        v->g3d[0] = v->g3d[1] = gain * 0.70710678f;
        update_gains(v);
        return;
    }
    if (!v->ears || !v->hrtf) {     /* start at the filters and delays, not gliding from 0 */
        v->ear_delay_now[0] = delay[0];
        v->ear_delay_now[1] = delay[1];
        memcpy(v->delay_from, delay, sizeof v->delay_from);
        memcpy(v->delay_to, delay, sizeof v->delay_to);
        memcpy(v->hrtf_from, h, sizeof v->hrtf_from);
        memcpy(v->hrtf_to, h, sizeof v->hrtf_to);
        hrtf_latch(v);
    }
    v->ears = v->hrtf = true;
    v->ear_delay[0] = delay[0];
    v->ear_delay[1] = delay[1];
    memcpy(v->hrtf_h, h, sizeof v->hrtf_h);
    v->g3d[0] = v->g3d[1] = gain;   /* the filters carry the level */
    update_gains(v);
}

void loons_voice_set_3d_hrtf(int id, float gain, float h[2][LOONS_HRTF_TAPS], const float delay[2], float front,
                           float back, float side)
{
    WITH_VOICE(id, set_hrtf(v, gain, h, delay, front, back, side));
}

/* Pairwise constant-power panning around the four corner speakers, by the
 * source's angle from straight ahead (positive to the right). */
static void set_surround(voice *v, float gain, float lateral, float front)
{
    static const struct { int bin; float deg; } ring[] = {
        { LOONS_BIN_BACK_LEFT, -110.0f }, { LOONS_BIN_FRONT_LEFT, -30.0f }, { LOONS_BIN_FRONT_RIGHT, 30.0f },
        { LOONS_BIN_BACK_RIGHT, 110.0f }, { LOONS_BIN_BACK_LEFT, 250.0f },
    };
    float az = (lateral == 0.0f && front == 0.0f) ? 0.0f : atan2f(lateral, front) * 57.29578f;

    if (az < -110.0f)
        az += 360.0f;                   /* behind on the left: between BR and BL */
    memset(v->g6, 0, sizeof v->g6);
    for (int i = 0; i < 4; i++)
        if (az >= ring[i].deg && az <= ring[i + 1].deg) {
            float p = (az - ring[i].deg) / (ring[i + 1].deg - ring[i].deg) * 1.5707963f;
            v->g6[ring[i].bin] += gain * cosf(p);
            v->g6[ring[i + 1].bin] += gain * sinf(p);
            break;
        }
    v->ears = v->hrtf = false;
    v->pan6 = true;
    update_gains(v);
}

void loons_voice_set_3d_surround(int id, float gain, float lateral, float front)
{
    WITH_VOICE(id, set_surround(v, gain, lateral, front));
}

void loons_voice_set_i3dl2(int id, int32_t direct, int32_t room)
{
    WITH_VOICE(id, v->direct = db100_to_gain(direct); v->room = db100_to_gain(room); update_gains(v));
}

void loons_mixer_reverb_image(const uint32_t *state)
{
    SDL_LockMutex(lock);
    loons_reverb_image(state);
    SDL_UnlockMutex(lock);
}

void loons_mixer_set_i3dl2(const loons_i3dl2 *env, const uint32_t *conv)
{
    SDL_LockMutex(lock);
    loons_reverb_set(env, conv);
    SDL_UnlockMutex(lock);
}

void loons_voice_set_volume(int id, int32_t hundredths_db)
{
    WITH_VOICE(id, v->volume = db100_to_gain(hundredths_db); v->target_dirty = true);
}

void loons_voice_set_headroom(int id, uint32_t hundredths_db)
{
    WITH_VOICE(id, v->headroom = db100_to_gain(-(int32_t)hundredths_db); v->target_dirty = true);
}

void loons_voice_set_frequency(int id, uint32_t hz)
{
    WITH_VOICE(id, update_step(v, hz));
}

void loons_voice_set_doppler(int id, int32_t pitch)
{
    WITH_VOICE(id, if (v->doppler != pitch) { v->doppler = pitch; update_step(v, v->freq_hz); });
}

void loons_voice_set_bins(int id, const loons_voice_bin *bins, int count)
{
    if (count > LOONS_MAX_VOICE_BINS)
        count = LOONS_MAX_VOICE_BINS;
    WITH_VOICE(id, memcpy(v->desc.bins, bins, sizeof(*bins) * (size_t)count);
               v->desc.bin_count = count; update_gains(v));
}

void loons_voice_set_bin_volumes(int id, const loons_voice_bin *bins, int count)
{
    WITH_VOICE(id,
        for (int i = 0; i < count; i++)
            for (int j = 0; j < v->desc.bin_count; j++)
                if (v->desc.bins[j].bin == bins[i].bin)
                    v->desc.bins[j].volume = bins[i].volume;
        update_gains(v));
}

uint32_t loons_voice_block_align(int id)
{
    uint32_t a = 1;
    WITH_VOICE(id, a = v->desc.format == LOONS_FMT_XADPCM
                   ? XADPCM_BLOCK * (uint32_t)v->desc.channels : frame_bytes(v));
    return a;
}

void loons_voice_set_packet_done(int id, loons_packet_done_fn done, void *user)
{
    WITH_VOICE(id, v->done = done; v->done_user = user);
}

bool loons_voice_queue(int id, uint32_t addr, uint32_t bytes, uint32_t tag)
{
    bool ok = false;
    voice *v;

    SDL_LockMutex(lock);
    if ((v = get(id)) != NULL && v->q_count < MAX_PACKETS) {
        packet *p = &v->q[(v->q_head + v->q_count) % MAX_PACKETS];
        p->addr = addr;
        p->bytes = bytes;
        p->tag = tag;
        v->queued = true;
        if (v->q_count++ == 0) {
            v->pos = 0;
            v->rd_reset = v->ramp_reset = v->wait_frame = true;
            memset(v->from, 0, sizeof v->from);
            memset(v->to, 0, sizeof v->to);
            load_head(v);
        }
        ok = true;
    }
    SDL_UnlockMutex(lock);
    return ok;
}

int loons_voice_queued(int id)
{
    int n = 0;
    WITH_VOICE(id, n = v->q_count);
    return n;
}

void loons_voice_flush(int id)
{
    WITH_VOICE(id, while (v->q_count) pop_head(v, true); v->pos = 0; v->rd_reset = true);
}
