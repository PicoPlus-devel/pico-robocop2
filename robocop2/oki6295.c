/*
 * OKI MSM6295 ADPCM, after MAME's src/devices/sound/okim6295.cpp and
 * okiadpcm.cpp (license BSD-3-Clause, copyright-holders Mirko Buffoni, Aaron
 * Giles); see oki6295.h.
 */
#include "oki6295.h"

#include <math.h>

#include "r2_port.h"

/* volume lookup table, MAME's s_volume_table x 32 (0x20 = 0 dB) */
static const int32_t volume_table[16] = {
    0x20, 0x16, 0x10, 0x0b, 0x08, 0x06, 0x04, 0x03, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

/* oki_adpcm_state's tables */
static const int8_t index_shift[8] = {-1, -1, -1, -1, 2, 4, 6, 8};
static int16_t R2_RAM_DATA diff_lookup[49 * 16];
static int tables_done = 0;

static void compute_tables(void)
{
    /* nibble to bit map */
    static const int8_t nbl2bit[16][4] = {
        {1, 0, 0, 0},  {1, 0, 0, 1},  {1, 0, 1, 0},  {1, 0, 1, 1},  {1, 1, 0, 0},  {1, 1, 0, 1},
        {1, 1, 1, 0},  {1, 1, 1, 1},  {-1, 0, 0, 0}, {-1, 0, 0, 1}, {-1, 0, 1, 0}, {-1, 0, 1, 1},
        {-1, 1, 0, 0}, {-1, 1, 0, 1}, {-1, 1, 1, 0}, {-1, 1, 1, 1}};

    if (tables_done)
        return;
    tables_done = 1;
    /* loop over all possible steps */
    for (int step = 0; step <= 48; step++)
    {
        /* compute the step value */
        int stepval = (int)floor(16.0 * pow(11.0 / 10.0, (double)step));

        /* loop over all nibbles and compute the difference */
        for (int nib = 0; nib < 16; nib++)
        {
            diff_lookup[step * 16 + nib] =
                (int16_t)(nbl2bit[nib][0] * (stepval * nbl2bit[nib][1] + stepval / 2 * nbl2bit[nib][2] +
                                             stepval / 4 * nbl2bit[nib][3] + stepval / 8));
        }
    }
}

static inline uint8_t read_byte(const oki6295_t *chip, uint32_t offset)
{
    return chip->rom[offset & chip->rom_mask];
}

void oki6295_init(oki6295_t *chip, const uint8_t *rom, uint32_t rom_size, uint32_t clock, int pin7_high,
                  uint32_t samplerate)
{
    compute_tables();
    chip->rom = rom;
    uint32_t mask = 1;
    while (mask < rom_size)
        mask <<= 1;
    chip->rom_mask = mask - 1;
    const uint32_t divisor = pin7_high ? 132 : 165;
    chip->step_add = (uint32_t)(((uint64_t)clock << 16) / ((uint64_t)divisor * samplerate));
    oki6295_reset(chip);
}

void oki6295_reset(oki6295_t *chip)
{
    for (int v = 0; v < 4; v++)
        chip->voice[v].playing = 0;
    chip->command = -1;
    chip->pos = 0;
    chip->prev = chip->cur = 0;
}

uint8_t oki6295_read(oki6295_t *chip)
{
    uint8_t result = 0xf0; /* naname expects bits 4-7 to be 1 */

    /* set the bit to 1 if something is playing on a given channel */
    for (int voicenum = 0; voicenum < 4; voicenum++)
        if (chip->voice[voicenum].playing)
            result |= 1 << voicenum;

    return result;
}

void oki6295_write(oki6295_t *chip, uint8_t command)
{
    /* if a command is pending, process the second half */
    if (chip->command != -1)
    {
        int voicemask = command >> 4;

        /* determine which voice(s) (voice is set by a 1 bit in the upper 4 bits of the second byte) */
        for (int voicenum = 0; voicenum < 4; voicenum++, voicemask >>= 1)
            if (voicemask & 1)
            {
                oki6295_voice_t *voice = &chip->voice[voicenum];

                if (!voice->playing) /* fixes Got-cha and Steel Force */
                {
                    /* determine the start/stop positions */
                    uint32_t base = (uint32_t)chip->command * 8;

                    uint32_t start = (uint32_t)read_byte(chip, base + 0) << 16;
                    start |= (uint32_t)read_byte(chip, base + 1) << 8;
                    start |= read_byte(chip, base + 2);
                    start &= 0x3ffff;

                    uint32_t stop = (uint32_t)read_byte(chip, base + 3) << 16;
                    stop |= (uint32_t)read_byte(chip, base + 4) << 8;
                    stop |= read_byte(chip, base + 5);
                    stop &= 0x3ffff;

                    if (start < stop)
                    {
                        /* set up the voice to play this sample */
                        voice->playing = 1;
                        voice->base_offset = start;
                        voice->sample = 0;
                        voice->count = 2 * (stop - start + 1);

                        /* also reset the ADPCM parameters */
                        voice->signal = 0;
                        voice->step = 0;
                        voice->volume = volume_table[command & 0x0f];
                    }
                }
            }

        /* reset the command */
        chip->command = -1;
    }
    /* if this is the start of a command, remember the sample number for next time */
    else if (command & 0x80)
    {
        chip->command = command & 0x7f;
    }
    /* otherwise, see if this is a silence command */
    else
    {
        /* determine which voice(s) (voice is set by a 1 bit in bits 3-6 of the command */
        int voicemask = command >> 3;

        for (int voicenum = 0; voicenum < 4; voicenum++, voicemask >>= 1)
            if (voicemask & 1)
                chip->voice[voicenum].playing = 0;
    }
}

/* One sample of the chip: the voices summed, at MAME's level x 32768. */
static int32_t R2_HOT(chip_sample)(oki6295_t *chip)
{
    int32_t sum = 0;
    for (int v = 0; v < 4; v++)
    {
        oki6295_voice_t *voice = &chip->voice[v];
        if (!voice->playing)
            continue;

        /* fetch the next sample byte */
        int nibble = read_byte(chip, voice->base_offset + voice->sample / 2) >> (((voice->sample & 1) << 2) ^ 4);

        /* oki_adpcm_state::clock */
        voice->signal += diff_lookup[voice->step * 16 + (nibble & 15)];
        if (voice->signal > 2047)
            voice->signal = 2047;
        else if (voice->signal < -2048)
            voice->signal = -2048;
        voice->step += index_shift[nibble & 7];
        if (voice->step > 48)
            voice->step = 48;
        else if (voice->step < 0)
            voice->step = 0;

        /* signal in range -2048..2047, scaled by the volume (x 32) */
        sum += voice->signal * voice->volume / 2;

        /* next! */
        if (++voice->sample >= voice->count)
            voice->playing = 0;
    }
    return sum;
}

void R2_HOT(oki6295_render)(oki6295_t *chip, int32_t *out, int n)
{
    for (int i = 0; i < n; i++)
    {
        chip->pos += chip->step_add;
        while (chip->pos >= 0x10000u)
        {
            chip->pos -= 0x10000u;
            chip->prev = chip->cur;
            chip->cur = chip_sample(chip);
        }
        const int32_t f = (int32_t)(chip->pos >> 4); /* 0..4095 */
        out[i] += chip->prev + (((chip->cur - chip->prev) * f) >> 12);
    }
}
