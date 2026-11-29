/*
 * OKI MSM6295 ADPCM, after MAME's src/devices/sound/okim6295.cpp and
 * okiadpcm.cpp (license BSD-3-Clause, copyright-holders Mirko Buffoni, Aaron
 * Giles), in plain C: four voices playing 4-bit ADPCM from up to 256 KB of
 * ROM, at clock / 132 (pin 7 high) or clock / 165 (low).
 *
 * Rendered at the output rate, by linear interpolation between the chip's
 * own samples.
 */
#ifndef R2_OKI6295_H
#define R2_OKI6295_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    uint8_t playing;
    uint32_t base_offset; /* pointer to the base memory location */
    uint32_t sample;      /* current sample number */
    uint32_t count;       /* total samples to play */
    int32_t volume;       /* 0..32 (MAME's table x 32) */
    int32_t signal, step; /* the ADPCM state */
} oki6295_voice_t;

typedef struct
{
    const uint8_t *rom;
    uint32_t rom_mask; /* the ROM's size - 1, a power of two */
    oki6295_voice_t voice[4];
    int32_t command;   /* the sample of a command's first byte, or -1 */
    uint32_t step_add; /* chip samples per output sample, 16.16 */
    uint32_t pos;      /* 16.16, between prev and cur */
    int32_t prev, cur; /* the last two chip samples */
} oki6295_t;

void oki6295_init(oki6295_t *chip, const uint8_t *rom, uint32_t rom_size, uint32_t clock, int pin7_high,
                  uint32_t samplerate);
void oki6295_reset(oki6295_t *chip);
uint8_t oki6295_read(oki6295_t *chip);
void oki6295_write(oki6295_t *chip, uint8_t command);

/* n output samples added to out, at MAME's level x 32768 (each voice at most
 * full scale). */
void oki6295_render(oki6295_t *chip, int32_t *out, int n);

#ifdef __cplusplus
}
#endif

#endif
