/*
 * spu.h: the voice-level sound interface.
 *
 * The game's sound driver (through spu_regs.c) and the CD's audio (cd.c) reach
 * the sound hardware only through these calls. spu.c implements them by emulating the PS1 SPU (sound RAM,
 * ADPCM voices, ADSR, reverb); a native mixer could implement the same calls
 * without touching anything else.
 *
 * Units are the PS1's: addresses are byte offsets in the 512 KB sound RAM,
 * pitch is 0x1000 = 44100 Hz, volumes are 0..0x3FFF, ADSR words are the
 * SPU register format.
 */
#ifndef PSX_SPU_H
#define PSX_SPU_H

#include <stdint.h>

#define SPU_VOICES   24
#define SPU_RAM_SIZE 0x80000

void spu_init(void);
/* Copies ADPCM data into sound RAM. */
void spu_upload(uint32_t addr, const void *data, uint32_t size);
/* And back. */
void spu_download(uint32_t addr, void *data, uint32_t size);

void spu_voice_set_start(int voice, uint32_t addr);
void spu_voice_set_pitch(int voice, uint16_t pitch);
void spu_voice_set_volume(int voice, int16_t left, int16_t right);
void spu_voice_set_adsr(int voice, uint16_t adsr1, uint16_t adsr2);
void spu_voice_set_reverb(int voice, int on);
void spu_voice_set_noise(int voice, int on);
void spu_voice_key_on(int voice);
void spu_voice_key_off(int voice);
/* Nonzero while the voice is sounding (envelope not finished). */
int spu_voice_active(int voice);
/* Its envelope, 0..0x7FFF. */
int spu_voice_level(int voice);

void spu_set_master_volume(int16_t left, int16_t right);
/* The noise generator's shift and step, 6 bits as in the SPU's control register. */
void spu_set_noise_clock(int clock);
/* Reverb: its 32 registers and the start of its work area, in bytes;
 * on/off (the SPU's reverb master enable); the output depth, 0..0x7FFF. */
void spu_set_reverb_registers(const uint16_t *registers, uint32_t start);
void spu_set_reverb_enable(int on);
void spu_set_reverb_depth(int16_t left, int16_t right);

/* CD audio input (decoded XA, later CD-DA): stereo frames at `rate` Hz. */
void spu_cd_input(const int16_t *frames, int count, int rate);
void spu_cd_flush(void);
void spu_set_cd_volume(int16_t left, int16_t right); /* 0..0x7FFF */
void spu_set_cd_mute(int mute);
void spu_set_cd_mix(int left, int right); /* the drive's own volume: 0x80 is all of it */

/* Output: renders stereo 16-bit frames at 44100 Hz. */
void spu_render(int16_t *out, int frames);

#endif /* PSX_SPU_H */
