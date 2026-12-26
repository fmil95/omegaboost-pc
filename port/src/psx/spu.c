/*
 * spu.c: the emulated SPU behind spu.h.
 *
 * 24 voices play 4-bit ADPCM from a 512 KB sound RAM at 44100 Hz, with the
 * hardware's block flags (loop start/end/repeat), 12-bit pitch counters,
 * the ADSR envelope generator and per-voice volumes. CD audio (decoded XA
 * from cd.c) arrives through spu_cd_input and is mixed like the console's
 * CD input. The reverb unit runs the hardware's algorithm at 22050 Hz on
 * the voices with reverb on. Samples are interpolated with the SPU's
 * 4-point gaussian filter, its table rebuilt from its shape (see
 * gauss_init). Not emulated: pitch modulation,
 * which the game does not use.
 *
 * The game and hardware threads change voices while the audio thread
 * renders, so everything here is under one lock.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "psx_internal.h"
#include "spu.h"

/* ---- state ----------------------------------------------------------- */

enum
{
    ENV_OFF,
    ENV_ATTACK,
    ENV_DECAY,
    ENV_SUSTAIN,
    ENV_RELEASE
};

typedef struct
{
    /* registers */
    uint32_t start;
    uint32_t repeat;
    uint16_t pitch;
    int16_t vol_l, vol_r;
    uint16_t adsr1, adsr2;
    int reverb;
    int noise; /* plays the noise generator, not its sample */

    /* playback */
    uint32_t addr;       /* current block */
    uint32_t counter;    /* 12.12 position inside the decoded block */
    int16_t block[28];
    int16_t prev[2];     /* last two decoded samples, for the filter */
    int16_t hist[3];     /* last three samples of the previous block, for interpolation */
    int block_flags;

    /* envelope */
    int phase;
    int32_t level;
    int32_t env_counter;
    int fresh; /* keyed on, and no sample of it rendered yet */
} Voice;

static CRITICAL_SECTION lock;
static int lock_ready;
static uint8_t ram[SPU_RAM_SIZE];
static Voice voices[SPU_VOICES];
static int16_t master_l = 0x3FFF, master_r = 0x3FFF;

/* reverb: registers, work area (apart from sound RAM, which here holds only
 * samples; on the console it sits at the end of it), state */
enum
{
    dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2,
    mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME,
    mLDIFF, mRDIFF, mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF,
    mLAPF1, mRAPF1, mLAPF2, mRAPF2, vLIN, vRIN
};
static uint16_t rev[32];
static int16_t rev_ram[SPU_RAM_SIZE / 2];
static uint32_t rev_base = SPU_RAM_SIZE, rev_addr = SPU_RAM_SIZE; /* bytes */
static int rev_on;
static int16_t rev_depth_l, rev_depth_r;
static int32_t rev_in_l, rev_in_r;     /* input summed over the two samples of a step */
static int16_t rev_out_l, rev_out_r;   /* last output, and the one before */
static int16_t rev_prev_l, rev_prev_r;
static int rev_odd;

/* CD audio input: a ring of stereo frames at the source rate */
#define CD_RING 32768
static int16_t cd_ring[CD_RING][2];
static uint32_t cd_read, cd_write; /* positions in frames */
static uint32_t cd_frac;           /* 16.16 resampling phase */
static uint32_t cd_rate = 37800;
static int16_t cd_vol_l, cd_vol_r = 0;
static int cd_mute;
static int cd_mix_l = 0x80, cd_mix_r = 0x80;

/* the noise generator, one for all voices */
static int noise_clock, noise_timer;
static uint16_t noise_level = 1;

static void gauss_init(void);

static void lock_init(void)
{
    if (!lock_ready)
    {
        gauss_init();
        InitializeCriticalSection(&lock);
        lock_ready = 1;
    }
}

#define LOCK() EnterCriticalSection(&lock)
#define UNLOCK() LeaveCriticalSection(&lock)

/* ---- sound RAM --------------------------------------------------------- */

void spu_init(void)
{
    lock_init();
    LOCK();
    memset(ram, 0, sizeof(ram));
    memset(voices, 0, sizeof(voices));
    UNLOCK();
}

void spu_upload(uint32_t addr, const void *data, uint32_t size)
{
    lock_init();
    if (addr >= SPU_RAM_SIZE)
    {
        return;
    }
    if (size > SPU_RAM_SIZE - addr)
    {
        size = SPU_RAM_SIZE - addr;
    }
    LOCK();
    memcpy(ram + addr, data, size);
    UNLOCK();
}

void spu_download(uint32_t addr, void *data, uint32_t size)
{
    lock_init();
    if (addr >= SPU_RAM_SIZE)
    {
        return;
    }
    if (size > SPU_RAM_SIZE - addr)
    {
        size = SPU_RAM_SIZE - addr;
    }
    LOCK();
    memcpy(data, ram + addr, size);
    UNLOCK();
}

/* ---- ADPCM --------------------------------------------------------------- */

static const int filter_k0[5] = {0, 60, 115, 98, 122};
static const int filter_k1[5] = {0, 0, -52, -55, -60};

static void decode_block(Voice *v)
{
    const uint8_t *b = &ram[v->addr & (SPU_RAM_SIZE - 1) & ~15u];
    int shift = b[0] & 0x0F, filter = (b[0] >> 4) & 0x07;
    int k0, k1, i;

    if (shift > 12)
    {
        shift = 9;
    }
    if (filter > 4)
    {
        filter = 4;
    }
    k0 = filter_k0[filter];
    k1 = filter_k1[filter];
    v->block_flags = b[1];
    if (v->block_flags & 4)
    {
        v->repeat = v->addr; /* loop start */
    }
    for (i = 0; i < 28; i++)
    {
        int nib = (b[2 + i / 2] >> ((i & 1) * 4)) & 0x0F;
        int32_t s = (int16_t)(nib << 12) >> shift;
        s += (v->prev[0] * k0 + v->prev[1] * k1 + 32) >> 6;
        if (s > 32767) s = 32767;
        if (s < -32768) s = -32768;
        v->prev[1] = v->prev[0];
        v->prev[0] = (int16_t)s;
        v->block[i] = (int16_t)s;
    }
}

/* Moves to the next block once the current one is played. */
static void next_block(Voice *v)
{
    if (v->block_flags & 1)
    {
        /* loop end: jump to the repeat address; without the repeat flag the
         * voice is silenced */
        v->addr = v->repeat;
        if (!(v->block_flags & 2))
        {
            v->phase = ENV_OFF;
            v->level = 0;
        }
    }
    else
    {
        v->addr = (v->addr + 16) & (SPU_RAM_SIZE - 1);
    }
    decode_block(v);
}

static int16_t clamp16(int32_t s)
{
    return (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
}

/* ---- envelope -------------------------------------------------------------- */

/* One envelope step of the hardware: rate = shift and step, exponential and
 * decreasing modes as in the SPU. The decay and release registers hold the
 * shift itself (their step is fixed at -8), not shift * 4. */
static void env_step(Voice *v, int shift, int step, int exponential, int decrease)
{
    int32_t cycles = 1 << (shift > 11 ? shift - 11 : 0);
    int32_t delta = step << (shift < 11 ? 11 - shift : 0);

    if (exponential && !decrease && v->level > 0x6000)
    {
        cycles *= 4;
    }
    if (exponential && decrease)
    {
        delta = delta * v->level >> 15;
    }
    if (--v->env_counter > 0)
    {
        return;
    }
    v->env_counter = cycles;
    v->level += delta;
    if (v->level > 0x7FFF) v->level = 0x7FFF;
    if (v->level < 0) v->level = 0;
}

static void env_tick(Voice *v)
{
    uint16_t a1 = v->adsr1, a2 = v->adsr2;

    switch (v->phase)
    {
        case ENV_ATTACK:
            env_step(v, (a1 >> 10) & 0x1F, 7 - ((a1 >> 8) & 3), (a1 >> 15) & 1, 0);
            if (v->level >= 0x7FFF)
            {
                v->phase = ENV_DECAY;
                v->env_counter = 0;
            }
            break;
        case ENV_DECAY:
        {
            int32_t sustain = ((a1 & 0x0F) + 1) * 0x800;
            env_step(v, (a1 >> 4) & 0x0F, -8, 1, 1);
            if (v->level <= sustain)
            {
                v->phase = ENV_SUSTAIN;
                v->env_counter = 0;
            }
            break;
        }
        case ENV_SUSTAIN:
        {
            int decrease = (a2 >> 14) & 1;
            int step = (a2 >> 6) & 3;
            env_step(v, (a2 >> 8) & 0x1F, decrease ? -8 + step : 7 - step, (a2 >> 15) & 1, decrease);
            break;
        }
        case ENV_RELEASE:
            env_step(v, a2 & 0x1F, -8, (a2 >> 5) & 1, 1);
            if (v->level == 0)
            {
                v->phase = ENV_OFF;
            }
            break;
    }
}

/* ---- reverb ------------------------------------------------------------------- */

/* The work area word `offset` bytes after the current address, wrapping
 * inside the work area. */
static int16_t *rev_at(uint32_t offset)
{
    uint32_t a = rev_addr + offset;

    if (a >= SPU_RAM_SIZE)
    {
        a = a - SPU_RAM_SIZE + rev_base;
    }
    return &rev_ram[(a & (SPU_RAM_SIZE - 1)) >> 1];
}

#define R(r) (rev[r] * 8u)
#define V(r) ((int32_t)(int16_t)rev[r])
#define MUL(a, b) (((int32_t)(a) * (b)) >> 15)

/* One reverb step (22050 Hz) on the summed input; psx-spx's algorithm. */
static void reverb_step(int32_t in_l, int32_t in_r)
{
    int32_t lin = MUL(clamp16(in_l), V(vLIN)), rin = MUL(clamp16(in_r), V(vRIN));
    int32_t l, r, t, d;

    if (rev_base >= SPU_RAM_SIZE)
    {
        return;
    }
    /* same side and cross reflections */
    *rev_at(R(mLSAME)) = clamp16(MUL(lin + MUL(*rev_at(R(dLSAME)), V(vWALL)) - *rev_at(R(mLSAME) - 2), V(vIIR)) +
                                 *rev_at(R(mLSAME) - 2));
    *rev_at(R(mRSAME)) = clamp16(MUL(rin + MUL(*rev_at(R(dRSAME)), V(vWALL)) - *rev_at(R(mRSAME) - 2), V(vIIR)) +
                                 *rev_at(R(mRSAME) - 2));
    *rev_at(R(mLDIFF)) = clamp16(MUL(lin + MUL(*rev_at(R(dRDIFF)), V(vWALL)) - *rev_at(R(mLDIFF) - 2), V(vIIR)) +
                                 *rev_at(R(mLDIFF) - 2));
    *rev_at(R(mRDIFF)) = clamp16(MUL(rin + MUL(*rev_at(R(dLDIFF)), V(vWALL)) - *rev_at(R(mRDIFF) - 2), V(vIIR)) +
                                 *rev_at(R(mRDIFF) - 2));
    /* early echo */
    l = MUL(*rev_at(R(mLCOMB1)), V(vCOMB1)) + MUL(*rev_at(R(mLCOMB2)), V(vCOMB2)) +
        MUL(*rev_at(R(mLCOMB3)), V(vCOMB3)) + MUL(*rev_at(R(mLCOMB4)), V(vCOMB4));
    r = MUL(*rev_at(R(mRCOMB1)), V(vCOMB1)) + MUL(*rev_at(R(mRCOMB2)), V(vCOMB2)) +
        MUL(*rev_at(R(mRCOMB3)), V(vCOMB3)) + MUL(*rev_at(R(mRCOMB4)), V(vCOMB4));
    /* the two all-pass filters */
    d = *rev_at(R(mLAPF1) - R(dAPF1));
    t = clamp16(l - MUL(d, V(vAPF1)));
    *rev_at(R(mLAPF1)) = (int16_t)t;
    l = MUL(t, V(vAPF1)) + d;
    d = *rev_at(R(mRAPF1) - R(dAPF1));
    t = clamp16(r - MUL(d, V(vAPF1)));
    *rev_at(R(mRAPF1)) = (int16_t)t;
    r = MUL(t, V(vAPF1)) + d;
    d = *rev_at(R(mLAPF2) - R(dAPF2));
    t = clamp16(l - MUL(d, V(vAPF2)));
    *rev_at(R(mLAPF2)) = (int16_t)t;
    l = MUL(t, V(vAPF2)) + d;
    d = *rev_at(R(mRAPF2) - R(dAPF2));
    t = clamp16(r - MUL(d, V(vAPF2)));
    *rev_at(R(mRAPF2)) = (int16_t)t;
    r = MUL(t, V(vAPF2)) + d;

    rev_prev_l = rev_out_l;
    rev_prev_r = rev_out_r;
    rev_out_l = clamp16(l);
    rev_out_r = clamp16(r);
    rev_addr += 2;
    if (rev_addr >= SPU_RAM_SIZE)
    {
        rev_addr = rev_base;
    }
}

/* ---- rendering ----------------------------------------------------------------- */

/* The SPU's gaussian interpolation table. Its 512 entries are hardware
 * data; this rebuilds them from the curve they sample: a gaussian with a
 * standard deviation of 0.5658 samples, each set of four weights summing to
 * 0x7F80 as the hardware's do (7F7Fh..7F81h); the width makes the centre
 * weight the hardware's, 0x59B3. The other weights are close, not exact:
 * the filter sounds as the hardware's, give or take a little. */
static int16_t gauss[512];

static void gauss_init(void)
{
    int i, k;

    for (i = 0; i < 256; i++)
    {
        double x = i / 256.0, w[4], sum = 0;
        int v[4], total = 0;

        /* distances of the oldest, older, old and new samples */
        static const double base[4] = {-1, 0, 1, 2};
        for (k = 0; k < 4; k++)
        {
            double d = base[k] - x;
            w[k] = exp(-d * d / (2 * 0.5658 * 0.5658));
            sum += w[k];
        }
        for (k = 0; k < 4; k++)
        {
            v[k] = (int)(w[k] / sum * 0x7F80 + 0.5);
            total += v[k];
        }
        v[1] += 0x7F80 - total;
        gauss[0x0FF - i] = (int16_t)v[0];
        gauss[0x1FF - i] = (int16_t)v[1];
        gauss[0x100 + i] = (int16_t)v[2];
        gauss[0x000 + i] = (int16_t)v[3];
    }
}

static void noise_step(void)
{
    int reload = 0x20000 >> (noise_clock >> 2);

    noise_timer -= 4 + (noise_clock & 3);
    if (noise_timer < 0)
    {
        int bit = (noise_level >> 15 ^ noise_level >> 12 ^ noise_level >> 11 ^ noise_level >> 10 ^ 1) & 1;

        noise_level = (uint16_t)(noise_level << 1 | bit);
        noise_timer += reload;
        if (noise_timer < 0)
        {
            noise_timer += reload;
        }
    }
}

/* Sample `k` of the voice's block, negative ones from the previous block. */
static int32_t sample_at(const Voice *v, int k)
{
    return k >= 0 ? v->block[k] : v->hist[3 + k];
}

/* ---- limiter ---- */

/* Many loud effects at once add up to more than 16 bits hold, and cutting off
 * the peaks crackles. Instead the whole mix is turned down around such a peak,
 * starting before it (the output is LIMIT_AHEAD samples, 1.5 ms, behind) and
 * back up over about a fifth of a second. Below LIMIT_PEAK nothing changes. */
#define LIMIT_AHEAD   64
#define LIMIT_PEAK    32000.0f
#define LIMIT_RELEASE (1.0f / 8820)

static int32_t lim_l[LIMIT_AHEAD], lim_r[LIMIT_AHEAD];
static float lim_need[LIMIT_AHEAD]; /* the gain that each of those samples needs */
static float lim_hold[LIMIT_AHEAD]; /* the lowest of them at each step; the output's gain is the average */
static float lim_gain = 1;
static int lim_at, lim_ready;

static void limit(int32_t l, int32_t r, int16_t *out)
{
    int32_t peak = abs(l) > abs(r) ? abs(l) : abs(r);
    float gain = lim_gain + LIMIT_RELEASE, sum = 0;
    int i;

    if (!lim_ready)
    {
        for (i = 0; i < LIMIT_AHEAD; i++)
        {
            lim_need[i] = lim_hold[i] = 1;
        }
        lim_ready = 1;
    }
    lim_l[lim_at] = l;
    lim_r[lim_at] = r;
    lim_need[lim_at] = peak > LIMIT_PEAK ? LIMIT_PEAK / peak : 1;
    if (gain > 1)
    {
        gain = 1;
    }
    for (i = 0; i < LIMIT_AHEAD; i++)
    {
        if (lim_need[i] < gain)
        {
            gain = lim_need[i];
        }
    }
    lim_gain = lim_hold[lim_at] = gain;
    for (i = 0; i < LIMIT_AHEAD; i++)
    {
        sum += lim_hold[i];
    }
    lim_at = (lim_at + 1) % LIMIT_AHEAD; /* the oldest: the one to play */
    gain = sum / LIMIT_AHEAD;
    out[0] = clamp16((int32_t)(lim_l[lim_at] * gain));
    out[1] = clamp16((int32_t)(lim_r[lim_at] * gain));
}

/* Renders `frames` stereo frames at 44100 Hz (audio thread). */
void spu_render(int16_t *out, int frames)
{
    int f, i;

    lock_init();
    LOCK();
    for (f = 0; f < frames; f++)
    {
        int32_t l = 0, r = 0, rl = 0, rr = 0;

        noise_step();
        for (i = 0; i < SPU_VOICES; i++)
        {
            Voice *v = &voices[i];
            int idx, g;
            int32_t s;

            if (v->phase == ENV_OFF)
            {
                continue;
            }
            /* the four newest samples, interpolated between the middle two
             * by bits 4..11 of the pitch counter, as the SPU does */
            idx = v->counter >> 12;
            g = (v->counter >> 4) & 0xFF;
            v->fresh = 0;
            s = (gauss[0x0FF - g] * sample_at(v, idx - 3)) >> 15;
            s += (gauss[0x1FF - g] * sample_at(v, idx - 2)) >> 15;
            s += (gauss[0x100 + g] * sample_at(v, idx - 1)) >> 15;
            s += (gauss[0x000 + g] * sample_at(v, idx)) >> 15;
            if (v->noise)
            {
                s = (int16_t)noise_level;
            }
            env_tick(v);
            s = s * v->level >> 15;
            {
                int32_t vl = s * v->vol_l >> 14, vr = s * v->vol_r >> 14;

                l += vl;
                r += vr;
                if (v->reverb)
                {
                    rl += vl;
                    rr += vr;
                }
            }

            v->counter += v->pitch > 0x3FFF ? 0x3FFF : v->pitch;
            while ((v->counter >> 12) >= 28)
            {
                v->counter -= 28 << 12;
                v->hist[0] = v->block[25];
                v->hist[1] = v->block[26];
                v->hist[2] = v->block[27];
                next_block(v);
            }
        }

        /* reverb: a step every other sample, on the two samples' input; its
         * output between steps is interpolated */
        if (rev_on)
        {
            rev_in_l += rl;
            rev_in_r += rr;
            if (rev_odd)
            {
                reverb_step(rev_in_l >> 1, rev_in_r >> 1);
                rev_in_l = rev_in_r = 0;
                l += MUL(rev_out_l, rev_depth_l);
                r += MUL(rev_out_r, rev_depth_r);
            }
            else
            {
                l += MUL((rev_prev_l + rev_out_l) >> 1, rev_depth_l);
                r += MUL((rev_prev_r + rev_out_r) >> 1, rev_depth_r);
            }
            rev_odd ^= 1;
        }

        /* CD input */
        if (cd_read != cd_write)
        {
            uint32_t p = cd_read % CD_RING, q = (cd_read + 1) % CD_RING;
            int32_t fr = cd_frac >> 4; /* 12-bit */
            int32_t cl = cd_ring[p][0], cr = cd_ring[p][1];
            if (cd_read + 1 != cd_write)
            {
                cl += ((cd_ring[q][0] - cl) * fr) >> 12;
                cr += ((cd_ring[q][1] - cr) * fr) >> 12;
            }
            if (!cd_mute)
            {
                l += (cl * cd_vol_l >> 15) * cd_mix_l >> 7;
                r += (cr * cd_vol_r >> 15) * cd_mix_r >> 7;
            }
            cd_frac += (cd_rate << 16) / 44100;
            cd_read += cd_frac >> 16;
            cd_frac &= 0xFFFF;
            if ((int32_t)(cd_write - cd_read) < 0)
            {
                cd_read = cd_write;
            }
        }

        limit((int32_t)((int64_t)l * master_l >> 14), (int32_t)((int64_t)r * master_r >> 14), &out[f * 2]);
    }
    UNLOCK();
}

/* ---- voice registers ---------------------------------------------------------- */

#define VOICE(v) if ((v) < 0 || (v) >= SPU_VOICES) return; lock_init(); LOCK();

void spu_voice_set_start(int v, uint32_t addr)
{
    VOICE(v)
    voices[v].start = addr & ~15u;
    UNLOCK();
}

void spu_voice_set_pitch(int v, uint16_t pitch)
{
    VOICE(v)
    voices[v].pitch = pitch;
    UNLOCK();
}

void spu_voice_set_volume(int v, int16_t l, int16_t r)
{
    VOICE(v)
    voices[v].vol_l = l;
    voices[v].vol_r = r;
    UNLOCK();
}

void spu_voice_set_adsr(int v, uint16_t a1, uint16_t a2)
{
    VOICE(v)
    voices[v].adsr1 = a1;
    voices[v].adsr2 = a2;
    UNLOCK();
}

void spu_voice_set_reverb(int v, int on)
{
    VOICE(v)
    voices[v].reverb = on;
    UNLOCK();
}

void spu_voice_set_noise(int v, int on)
{
    VOICE(v)
    voices[v].noise = on;
    UNLOCK();
}

void spu_set_noise_clock(int clock)
{
    noise_clock = clock & 0x3F;
}

void spu_voice_key_on(int v)
{
    Voice *p;

    VOICE(v)
    p = &voices[v];
    p->addr = p->start;
    p->repeat = p->start;
    p->counter = 0;
    p->prev[0] = p->prev[1] = 0;
    memset(p->hist, 0, sizeof(p->hist));
    p->level = 0;
    p->env_counter = 0;
    p->phase = ENV_ATTACK;
    p->fresh = 1;
    decode_block(p);
    UNLOCK();
}

void spu_voice_key_off(int v)
{
    VOICE(v)
    if (voices[v].phase != ENV_OFF)
    {
        voices[v].phase = ENV_RELEASE;
        voices[v].env_counter = 0;
    }
    UNLOCK();
}

int spu_voice_active(int v)
{
    return v >= 0 && v < SPU_VOICES && voices[v].phase != ENV_OFF;
}

/* Audio is rendered in blocks, so a voice can wait for its first sample past the
 * next vertical blank. The console's would be sounding by then; at level 0 the
 * game would take it for a finished one and give it to another sound. */
int spu_voice_level(int v)
{
    if (v < 0 || v >= SPU_VOICES)
    {
        return 0;
    }
    return voices[v].fresh && voices[v].phase == ENV_ATTACK ? 0x7FFF : voices[v].level;
}

void spu_set_master_volume(int16_t l, int16_t r)
{
    master_l = l;
    master_r = r;
}

void spu_set_reverb_registers(const uint16_t *registers, uint32_t start)
{
    lock_init();
    LOCK();
    memcpy(rev, registers, sizeof(rev));
    if (start != rev_base)
    {
        rev_base = start;
        rev_addr = start;
        memset(rev_ram, 0, sizeof(rev_ram));
        rev_in_l = rev_in_r = 0;
        rev_out_l = rev_out_r = rev_prev_l = rev_prev_r = 0;
    }
    UNLOCK();
}

void spu_set_reverb_enable(int on)
{
    lock_init();
    LOCK();
    rev_on = on;
    UNLOCK();
}

void spu_set_reverb_depth(int16_t l, int16_t r)
{
    lock_init();
    LOCK();
    rev_depth_l = l;
    rev_depth_r = r;
    UNLOCK();
}

/* ---- CD input ----------------------------------------------------------------- */

void spu_cd_input(const int16_t *frames, int count, int rate)
{
    int i;

    lock_init();
    LOCK();
    cd_rate = (uint32_t)rate;
    /* drop the oldest audio if the ring overflows (the game paused the
     * audio thread, for example) */
    if (cd_write - cd_read + (uint32_t)count > CD_RING)
    {
        cd_read = cd_write + count - CD_RING;
    }
    for (i = 0; i < count; i++)
    {
        cd_ring[cd_write % CD_RING][0] = frames[i * 2];
        cd_ring[cd_write % CD_RING][1] = frames[i * 2 + 1];
        cd_write++;
    }
    UNLOCK();
}

void spu_cd_flush(void)
{
    lock_init();
    LOCK();
    cd_read = cd_write;
    UNLOCK();
}

void spu_set_cd_volume(int16_t l, int16_t r)
{
    cd_vol_l = l;
    cd_vol_r = r;
}

void spu_set_cd_mix(int l, int r)
{
    cd_mix_l = l;
    cd_mix_r = r;
}

void spu_set_cd_mute(int mute)
{
    cd_mute = mute;
}
