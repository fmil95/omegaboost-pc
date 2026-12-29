/*
 * spu_regs.c: the sound registers, for the game's own sound driver.
 *
 * The driver (sound.c in the decomp) does not use libspu or libsnd: it writes the
 * SPU's registers. Here they are a block of memory in the game, and what changed
 * in it goes to spu.h at the places where the driver waits for the chip
 * (func_800862B8) and at each vertical blank, after the driver has run. That
 * needs no emulation, only spu.h: a native mixer can take its place.
 */
#include <string.h>

#include "libapi.h"
#include "libetc.h"
#include "psx_internal.h"
#include "spu.h"

/* offsets in 16-bit registers */
enum
{
    V_LEFT, V_RIGHT, V_PITCH, V_START, V_ATTACK, V_RELEASE, V_LEVEL, V_REPEAT,
    MAIN_L = 0xC0, MAIN_R, REV_L, REV_R, ON_LO, ON_HI, OFF_LO, OFF_HI,
    NOISE_LO = 0xCA, NOISE_HI, REV_ON_LO, REV_ON_HI,
    REV_START = 0xD1, CONTROL = 0xD5, CD_L = 0xD8, CD_R, NOW_L = 0xDC, NOW_R, REVERB = 0xE0,
    REGS = 0x100
};

#define CONTROL_ON     0x8000
#define CONTROL_UNMUTE 0x4000
#define CONTROL_REVERB 0x0080
#define CONTROL_CD     0x0001

static volatile uint16_t *regs;
static uint16_t was[REGS]; /* what spu.h has */
static int synced;

static double transfer_done;
static volatile int transferring;
static void (*dma_cb)(void);

/* The volume registers hold half of a signed 16-bit volume. (Bit 15 would make it slide: not used.) */
static int16_t volume(uint16_t v)
{
    return (int16_t)((int16_t)(v << 1) >> 1);
}

static int changed(int r, int count)
{
    int i, any = !synced;

    for (i = r; i < r + count; i++)
    {
        any |= was[i] != regs[i];
        was[i] = regs[i];
    }
    return any;
}

static uint32_t bits(int r)
{
    return regs[r] | (uint32_t)regs[r + 1] << 16;
}

PSXAPI void psx_spu_sync(void)
{
    uint32_t on, off;
    int i;

    if (regs == NULL)
    {
        return;
    }
    if (changed(NOISE_LO, 4))
    {
        for (i = 0; i < SPU_VOICES; i++)
        {
            spu_voice_set_noise(i, bits(NOISE_LO) >> i & 1);
            spu_voice_set_reverb(i, bits(REV_ON_LO) >> i & 1);
        }
    }
    for (i = 0; i < SPU_VOICES; i++)
    {
        int v = i * 8;

        if (changed(v + V_LEFT, 2))
        {
            spu_voice_set_volume(i, volume(regs[v + V_LEFT]), volume(regs[v + V_RIGHT]));
        }
        if (changed(v + V_PITCH, 1))
        {
            spu_voice_set_pitch(i, regs[v + V_PITCH]);
        }
        if (changed(v + V_START, 1))
        {
            spu_voice_set_start(i, regs[v + V_START] * 8u);
        }
        if (changed(v + V_ATTACK, 2))
        {
            spu_voice_set_adsr(i, regs[v + V_ATTACK], regs[v + V_RELEASE]);
        }
    }
    if (changed(CONTROL, 1) | changed(MAIN_L, 2) | changed(CD_L, 2))
    {
        int loud = (regs[CONTROL] & (CONTROL_ON | CONTROL_UNMUTE)) == (CONTROL_ON | CONTROL_UNMUTE);

        spu_set_master_volume(loud ? volume(regs[MAIN_L]) : 0, loud ? volume(regs[MAIN_R]) : 0);
        spu_set_cd_volume((int16_t)regs[CD_L], (int16_t)regs[CD_R]);
        spu_set_cd_mute(!(regs[CONTROL] & CONTROL_CD));
        spu_set_reverb_enable((regs[CONTROL] & CONTROL_REVERB) != 0);
        spu_set_noise_clock(regs[CONTROL] >> 8 & 0x3F);
    }
    if (changed(REV_L, 2))
    {
        spu_set_reverb_depth((int16_t)regs[REV_L], (int16_t)regs[REV_R]);
    }
    if (changed(REV_START, 1) | changed(REVERB, 32))
    {
        spu_set_reverb_registers(&was[REVERB], regs[REV_START] * 8u);
    }
    synced = 1;
    off = bits(OFF_LO);
    on = bits(ON_LO);
    regs[OFF_LO] = regs[OFF_HI] = regs[ON_LO] = regs[ON_HI] = 0;
    for (i = 0; i < SPU_VOICES; i++)
    {
        if (off >> i & 1)
        {
            spu_voice_key_off(i);
        }
        if (on >> i & 1)
        {
            spu_voice_key_on(i);
        }
    }
}

/* before the driver runs: what the chip tells it */
void psx_spu_read_back(void)
{
    int i;

    if (regs == NULL)
    {
        return;
    }
    psx_spu_sync(); /* the keys that the game wrote just now: the driver writes its own over them */
    psx_audio_vblank();
    for (i = 0; i < SPU_VOICES; i++)
    {
        regs[i * 8 + V_LEVEL] = (uint16_t)spu_voice_level(i);
    }
    regs[NOW_L] = (uint16_t)(regs[MAIN_L] << 1);
    regs[NOW_R] = (uint16_t)(regs[MAIN_R] << 1);
}

/* The game has nothing else that turns the CD's audio on. */
void psx_spu_open_cd(void)
{
    if (regs == NULL)
    {
        return;
    }
    if (regs[NOW_L] == 0 && regs[NOW_R] == 0)
    {
        regs[MAIN_L] = regs[MAIN_R] = 0x3FFF;
    }
    regs[CD_L] = regs[CD_R] = 0x3FFF;
    regs[CONTROL] = CONTROL_ON | CONTROL_UNMUTE | CONTROL_CD;
    psx_spu_sync();
}

PSXAPI void psx_spu_attach(void *registers)
{
    regs = registers;
    synced = 0;
    spu_init();
}

/* ---- transfers ----------------------------------------------------------- */

/* Between the game's memory and the sound RAM, in blocks of 64 bytes. */
PSXAPI void psx_spu_transfer(int to_game, void *ram, unsigned int size, unsigned int addr)
{
    size = (size + 63) & ~63u;
    if (to_game)
    {
        spu_download(addr, ram, size);
    }
    else
    {
        spu_upload(addr, ram, size);
    }
    transfer_done = psx_time() + 0.0005;
    transferring = 1;
    psx_irq_raise();
}

int psx_spu_irq_pending(void)
{
    return transferring && psx_time() >= transfer_done;
}

void psx_spu_irq(void)
{
    if (psx_spu_irq_pending())
    {
        transferring = 0;
        psx_events_deliver(HwSPU, EvSpCOMP);
        if (dma_cb != NULL)
        {
            dma_cb();
        }
    }
}

/* Channel 4 is the sound chip's, the only one that the game asks for. */
void *DMACallback(int channel, void (*func)(PSX_ANYARGS))
{
    void (*old)(void) = dma_cb;

    if (channel == 4)
    {
        dma_cb = (void (*)(void))func;
    }
    return (void *)old;
}
