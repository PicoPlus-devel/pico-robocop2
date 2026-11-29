/*
 * RoboCop 2: the sound board, after MAME's dataeast/cninja.cpp (sound_map,
 * sound_bankswitch_w and the robocop2 machine config; license BSD-3-Clause,
 * Bryan McPhail) and deco146.cpp's sound latch (David Haywood, Charles
 * MacDonald).
 *
 * Sound CPU (HuC6280, 32.22 MHz / 8 = 4.03 MHz), its physical map:
 *   000000-00ffff  ROM
 *   100000-100001  YM2203 (4.03 MHz)
 *   110000-110001  YM2151 (3.58 MHz); its CT1 pin banks the second OKI6295
 *   120000-120001  OKI6295 (1.007 MHz, pin 7 high)
 *   130000-130001  OKI6295 (2.01 MHz, pin 7 high), 256 KB of its 512 KB
 *   140000  (r)    the sound latch the DECO 146 holds; the read takes its
 *                  interrupt back
 *   1f0000-1f1fff  RAM
 * Interrupts: IRQ1 while the latch holds a byte not read yet, IRQ2 from the
 * YM2151's timers (the YM2203's is not wired).
 *
 * The main CPU only ever reaches this board through the latch, so the board
 * runs a frame at a time after the main CPU, from that frame's writes,
 * timestamped in main CPU cycles (5600 of the 68000's to 1611 of the
 * HuC6280's). That is exact, and lets the board run on core1 a frame
 * behind.
 *
 * The chips are rendered up to the HuC6280's current cycle before each
 * write. The YM2151's status changes by itself only at its timers'
 * overflows (ym2151_status_horizon), and a write to its timer registers
 * moves that point: a run of the HuC6280 ends at the one or after the other,
 * with the chips rendered up to its end, so the interrupt comes at the right
 * cycle and within a run the status reads the same. (The music driver runs
 * on timer B, at 500 Hz.) A waiting loop (h6280.c's
 * loop_check: the same turn over and over, with no effect) has its turns to
 * the end of the run passed at once; a read of an OKI6295's status counts as
 * an effect (its voices end as they are rendered), so a loop polling it runs.
 *
 * MAME's mix into one speaker: the YM2203 at 0.60, the YM2151's two outputs
 * at 0.45 each, the first OKI6295 at 0.75, the second at 0.60.
 *
 * The output keeps the chips' pitch: a frame of the board (1 / 57.80 s) is
 * played in a frame of the display (1 / 60 s), so the music is 3.8% faster
 * in tempo, not in pitch.
 *
 * From pico-robocop's rc_sound.c and pico-system16's s16_sound.c.
 */
#include "r2_internal.h"

#include "h6280.h"
#include "oki6295.h"
#include "ym2151.h"
#include "ym2203.h"

#define YM2203_CLOCK 4027500
#define YM2151_CLOCK 3580000
#define OKI1_CLOCK 1006875
#define OKI2_CLOCK 2013750

/* MAME's levels, of the chips' own full scale: fm.cpp's 16 bits for the
 * YM2203's FM, 16382 for an SSG channel at full volume, the YM2151's 16 bits,
 * the OKI6295 as oki6295_render gives it (x 32768) */
#define FM_GAIN_Q8 154      /* 0.60 */
#define SSG_GAIN_Q15 19661  /* 0.60 */
#define YM2151_GAIN_Q8 115  /* 0.45 */
#define OKI1_GAIN_Q8 192    /* 0.75 */
#define OKI2_GAIN_Q8 154    /* 0.60 */

/* the whole mix, in Q8 */
#define MASTER_Q8 256

#define MAX_CHUNK 64

typedef struct
{
    h6280_t cpu;
    uint8_t ram[0x2000];
    const uint8_t *rom;
    uint8_t latch;
    uint8_t latch_full; /* written and not read yet: IRQ1 */

    ym2203_t ym2203;
    ym2151_t ym2151;
    oki6295_t oki1, oki2;
    uint8_t ym2151_addr;
    uint8_t oki2_bank;

    /* the HuC6280's clock: the cycle its last run was given up to; it is at
     * base - icount */
    uint32_t base;
    /* a waiting loop found in the current run: its turn's length */
    int32_t loop_period;
    uint8_t waiting;

    /* the frame being made */
    uint32_t frame_base; /* the HuC6280's cycle at the start of the frame */
    int16_t *out;        /* the frame's output (stereo, the same twice) */
    int nout, pos;       /* samples in the frame, and made so far */
} sound_t;

static sound_t snd; /* .bss: SRAM */

/* the host harness: which chips are heard (bit 0 the YM2203's SSG, 1 its FM,
 * 2 the YM2151, 3 the first OKI6295, 4 the second), and a count of the
 * writes to each */
int r2_snd_mask = 0x1f;
uint32_t r2_snd_writes[4];

/* R2_SND_HASH: a checksum of each chip's output and of the commands, printed
 * every 60 frames, to compare the board with the host harness */
#ifndef R2_SND_HASH
#define R2_SND_HASH 0
#endif
#if R2_SND_HASH
#include <stdio.h>
static uint32_t hash_ev, hash_ym2203, hash_ym2151, hash_oki;
#define SND_HASH(h, v) ((h) = ((h) ^ (uint32_t)(v)) * 16777619u)
#else
#define SND_HASH(h, v) ((void)0)
#endif
static uint32_t frames_made;

static inline uint32_t R2_HOT(now)(void)
{
    return snd.base - (uint32_t)snd.cpu.icount;
}

/* ---------------------------------------------------------------------------
 * Audio
 * ------------------------------------------------------------------------ */

/* Renders the chips up to sample `upto` of the frame, into the output. */
static void R2_HOT(render_upto)(int upto)
{
    if (upto > snd.nout)
        upto = snd.nout;
    while (snd.pos < upto)
    {
        int n = upto - snd.pos;
        if (n > MAX_CHUNK)
            n = MAX_CHUNK;
        int32_t acc[MAX_CHUNK];

        R2_PROF_START(t0);
        {
            int16_t ssg[MAX_CHUNK];
            int32_t fm[MAX_CHUNK];
            for (int j = 0; j < n; j++)
            {
                ssg[j] = 0;
                fm[j] = 0;
            }
            ym2203_render_ssg(&snd.ym2203, ssg, n, (r2_snd_mask & 1) ? SSG_GAIN_Q15 : 0);
            ym2203_render_fm(&snd.ym2203, fm, n, (r2_snd_mask & 2) ? FM_GAIN_Q8 : 0);
            for (int j = 0; j < n; j++)
            {
                SND_HASH(hash_ym2203, ssg[j] + fm[j]);
                acc[j] = ssg[j] + fm[j];
            }
        }
        R2_PROF_ADD(2, t0);

        R2_PROF_START(t1);
        {
            int32_t l[MAX_CHUNK], r[MAX_CHUNK];
            for (int j = 0; j < n; j++)
                l[j] = r[j] = 0;
            ym2151_render(&snd.ym2151, l, r, n);
            const int g = (r2_snd_mask & 4) ? YM2151_GAIN_Q8 : 0;
            for (int j = 0; j < n; j++)
            {
                SND_HASH(hash_ym2151, l[j] + r[j]);
                acc[j] += ((l[j] + r[j]) * g) >> 8;
            }
        }
        R2_PROF_ADD(3, t1);

        R2_PROF_START(t2);
        {
            int32_t a[MAX_CHUNK], b[MAX_CHUNK];
            for (int j = 0; j < n; j++)
                a[j] = b[j] = 0;
            oki6295_render(&snd.oki1, a, n);
            oki6295_render(&snd.oki2, b, n);
            const int g1 = (r2_snd_mask & 8) ? OKI1_GAIN_Q8 : 0, g2 = (r2_snd_mask & 16) ? OKI2_GAIN_Q8 : 0;
            for (int j = 0; j < n; j++)
            {
                SND_HASH(hash_oki, a[j] + 3 * b[j]);
                acc[j] += (a[j] * g1 + b[j] * g2) >> 8;
            }
        }
        R2_PROF_ADD(5, t2);

        int16_t *out = snd.out + 2 * snd.pos;
        for (int j = 0; j < n; j++)
        {
            int32_t v = (acc[j] * MASTER_Q8) >> 8;
            if (v > 32767)
                v = 32767;
            else if (v < -32768)
                v = -32768;
            out[2 * j] = out[2 * j + 1] = (int16_t)v;
        }
        snd.pos += n;
    }
}

/* The sample of the frame the HuC6280 is at now. */
static inline int R2_HOT(sample_now)(void)
{
    const uint32_t cycle = now() - snd.frame_base;
    if ((int32_t)cycle <= 0)
        return 0;
    /* 69680 * 735 fits in 32 bits */
    return (int)((cycle * (uint32_t)snd.nout) / R2_SOUND_PER_FRAME);
}

/* the cycle of the frame's sample s */
static inline uint32_t R2_HOT(sample_cycle)(uint32_t s)
{
    return snd.frame_base + (s * R2_SOUND_PER_FRAME + (uint32_t)snd.nout - 1) / (uint32_t)snd.nout;
}

/* Ends the HuC6280's current run after the instruction being run: the
 * clocks it has left are given back (now() stays where it is). */
static inline void R2_HOT(stop_run)(void)
{
#ifndef PICO_ON_DEVICE
    /* the host harness's --subprofile counts an instruction's clocks as
     * icount before it less icount after it: not the clocks given back */
    extern uint32_t *h6280_pc_clocks;
    if (h6280_pc_clocks && snd.cpu.icount > 0)
        h6280_pc_clocks[snd.cpu.ppc] -= (uint32_t)snd.cpu.icount;
#endif
    snd.base = now();
    snd.cpu.icount = 0;
}

static void R2_HOT(update_ym2151_irq)(void)
{
    static int was;
    const int irq = ym2151_irq(&snd.ym2151);
    if (irq && !was)
        m.stats.sound_irqs++;
    was = irq;
    h6280_set_irq_line(&snd.cpu, H6280_IRQ2_LINE, irq);
}

static void R2_HOT(oki2_set_bank)(uint8_t bank)
{
    snd.oki2_bank = bank & 1;
    snd.oki2.rom = m.part[R2_P_OKI2] + (uint32_t)snd.oki2_bank * 0x40000;
}

/* ---------------------------------------------------------------------------
 * The HuC6280's memory
 * ------------------------------------------------------------------------ */

static uint8_t R2_HOT(s_read)(void *user, uint32_t addr)
{
    (void)user;
    switch (addr >> 16)
    {
    case 0x10: /* the YM2203's status: never busy, no timers wired */
        return 0;
    case 0x11:
        return ym2151_read(&snd.ym2151, (int)(addr & 1));
    case 0x12:
        render_upto(sample_now());
        snd.cpu.effects++; /* its voices end as they are rendered */
        return oki6295_read(&snd.oki1);
    case 0x13:
        render_upto(sample_now());
        snd.cpu.effects++;
        return oki6295_read(&snd.oki2);
    case 0x14:
        /* the latch: the read takes IRQ1 back */
        if (snd.latch_full)
        {
            snd.latch_full = 0;
            h6280_set_irq_line(&snd.cpu, H6280_IRQ1_LINE, 0);
            snd.cpu.effects++;
        }
        return snd.latch;
    }
    return 0;
}

static void R2_HOT(s_write)(void *user, uint32_t addr, uint8_t value)
{
    (void)user;
    switch (addr >> 16)
    {
    case 0x10:
        if (addr & 1)
        {
            r2_snd_writes[0]++;
            render_upto(sample_now()); /* a register: up to now with the old value */
        }
        ym2203_write(&snd.ym2203, (int)(addr & 1), value);
        break;
    case 0x11:
        if (!(addr & 1))
        {
            snd.ym2151_addr = value;
            ym2151_write(&snd.ym2151, 0, value);
            break;
        }
        r2_snd_writes[1]++;
        render_upto(sample_now());
        ym2151_write(&snd.ym2151, 1, value);
        if (snd.ym2151_addr == 0x1b)
            oki2_set_bank(snd.ym2151.ct & 1); /* CT1: sound_bankswitch_w */
        update_ym2151_irq();
        /* the timers and their flags: the status's horizon changes, so the
         * run ends here (after this instruction) and the next one is planned
         * up to the new horizon */
        if (snd.ym2151_addr >= 0x10 && snd.ym2151_addr <= 0x14)
            stop_run();
        break;
    case 0x12:
        r2_snd_writes[2]++;
        render_upto(sample_now());
        oki6295_write(&snd.oki1, value);
        break;
    case 0x13:
        r2_snd_writes[3]++;
        render_upto(sample_now());
        oki6295_write(&snd.oki2, value);
        break;
    }
}

static int R2_HOT(loop_found)(void *user, int period)
{
    (void)user;
    snd.loop_period = period;
    snd.waiting = 1;
    return 1;
}

/* ---------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------ */

uint32_t r2_sound_pc(void)
{
    return h6280_get_pc(&snd.cpu);
}

void r2_sound_start(void)
{
    snd.rom = m.part[R2_P_SOUND];
    ym2203_init(&snd.ym2203, YM2203_CLOCK, (uint32_t)m.samplerate, (uint32_t)m.samplerate);
    ym2151_init(&snd.ym2151, YM2151_CLOCK, (uint32_t)m.samplerate);
    oki6295_init(&snd.oki1, m.part[R2_P_OKI1], m.part_size[R2_P_OKI1], OKI1_CLOCK, 1, (uint32_t)m.samplerate);
    oki6295_init(&snd.oki2, m.part[R2_P_OKI2], 0x40000, OKI2_CLOCK, 1, (uint32_t)m.samplerate);
    r2_sound_reset();
}

void r2_sound_reset(void)
{
    memset(snd.ram, 0, sizeof(snd.ram));
    snd.latch = 0;
    snd.latch_full = 0;
    h6280_t *cpu = &snd.cpu;
    h6280_init(cpu);
    cpu->read = s_read;
    cpu->write = s_write;
    cpu->user = NULL;
    cpu->loop_found = loop_found;
    h6280_map(cpu, 0x000000, 0x10000, snd.rom, NULL);
    h6280_map(cpu, 0x1f0000, 0x2000, snd.ram, snd.ram);
    h6280_reset(cpu);
    snd.base = 0;
    snd.waiting = 0;
    snd.frame_base = 0;
    ym2203_reset(&snd.ym2203);
    ym2151_reset(&snd.ym2151);
    oki6295_reset(&snd.oki1);
    oki6295_reset(&snd.oki2);
    snd.ym2151_addr = 0;
    oki2_set_bank(0);
}

/* ---------------------------------------------------------------------------
 * A frame
 * ------------------------------------------------------------------------ */

/* The HuC6280 up to its cycle `target`, each run ending where the YM2151's
 * status would change, with the chips rendered up to its start. */
static void R2_HOT(run_until)(uint32_t target)
{
    h6280_t *cpu = &snd.cpu;
    while ((int32_t)(target - now()) > 0)
    {
        uint32_t end = target;
        render_upto(sample_now());
        const int h = ym2151_status_horizon(&snd.ym2151);
        if (h >= 0 && snd.pos + h <= snd.nout)
        {
            uint32_t t = sample_cycle((uint32_t)(snd.pos + h));
            if ((int32_t)(t - now()) <= 0)
                t = now() + 1;
            if ((int32_t)(t - end) < 0)
                end = t;
        }
        const int32_t n = (int32_t)(end - snd.base);
        snd.base = end;
        snd.waiting = 0;
        h6280_run(cpu, n);
        if (snd.waiting)
        {
            /* a waiting loop: its turns to the run's end at once (where the
             * timer lets), the rest run */
            snd.waiting = 0;
            const int turns = (cpu->icount - 1) / snd.loop_period;
            if (turns > 0)
                h6280_burn_turns(cpu, snd.loop_period, turns);
            cpu->loop_off = 1;
            h6280_run(cpu, 0);
            cpu->loop_off = 0;
        }
        /* at the horizon: the status changes as the chip is rendered to it */
        render_upto(sample_now());
        update_ym2151_irq();
    }
}

void R2_HOT(r2_sound_frame)(const r2_event_t *events, int nevents, int16_t *audio, int n)
{
    R2_PROF_START(t0);
    snd.out = audio;
    snd.nout = n;
    snd.pos = 0;

    if (m.set >= 0)
    {
        for (int e = 0; e < nevents; e++)
        {
            const uint32_t at = snd.frame_base + events[e].cycle * R2_SOUND_NUM / R2_SOUND_DEN;
            SND_HASH(hash_ev, events[e].cycle);
            SND_HASH(hash_ev, events[e].kind);
            SND_HASH(hash_ev, events[e].value);
            run_until(at);
            if (events[e].kind == R2_EV_LATCH)
            {
                snd.latch = events[e].value;
                snd.latch_full = 1;
                h6280_set_irq_line(&snd.cpu, H6280_IRQ1_LINE, 1);
            }
        }
        run_until(snd.frame_base + R2_SOUND_PER_FRAME);
        render_upto(n);
        snd.frame_base += R2_SOUND_PER_FRAME;
        frames_made++;
#if R2_SND_HASH
        if (frames_made % 60 == 0)
        {
            printf("sndhash %lu ev %08lx ym2203 %08lx ym2151 %08lx oki %08lx\n", (unsigned long)frames_made,
                   (unsigned long)hash_ev, (unsigned long)hash_ym2203, (unsigned long)hash_ym2151,
                   (unsigned long)hash_oki);
            hash_ev = hash_ym2203 = hash_ym2151 = hash_oki = 0;
        }
#endif
    }
    else
        memset(audio, 0, sizeof(int16_t) * 2 * (size_t)n);
    R2_PROF_ADD(1, t0);
}
