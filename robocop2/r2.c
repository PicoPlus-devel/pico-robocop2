/*
 * RoboCop 2: the 68000's side of the board and the frame, after MAME's
 * dataeast/cninja.cpp (robocop2_map, the robocop2 machine config; license
 * BSD-3-Clause, Bryan McPhail), deco16ic.cpp (control_w), deco_irq.cpp
 * (license BSD-3-Clause, Dirk Best) and video/bufsprite.h.
 *
 * The 68000's memory map (robocop2_map):
 *   000000-0fffff  ROM
 *   140000-14000f  the first DECO 55's registers; 144000/146000 its two
 *                  playfields' VRAM; 14c000/14e000 their row scroll RAM
 *   150000-15e7ff  the second DECO 55, the same
 *   180000-1807ff  sprite RAM
 *   18c000-18ffff  the DECO 146 (r2_deco146.c)
 *   198000         sprite DMA: the sprite RAM copied to the chip's buffer
 *   1a8000-1a9fff  palette, 2048 colours of xBGR_888 in two words
 *   1b0000-1b0007  the interrupt controller (deco_irq), the low bytes
 *   1b8000-1bbfff  work RAM
 *   1f0000         the priority register; 1f8000 DIP switches 3
 * Interrupts: 5 at the start of vblank (line 248), held until acknowledged;
 * 3 or 4 at the start of a line the game chooses (the raster interrupt),
 * held until acknowledged or masked.
 *
 * The raster interrupts let the game change the playfields' registers
 * during the picture (a status bar over a scrolling scene). The picture is
 * drawn after the frame, from the registers as they were at its first line
 * (m.ctrl_top) and the changes after (m.changes), each with the first line
 * it applies to: MAME's update_partial in deco16ic_device::control_w.
 *
 * From pico-robocop's rc.c (from pico-system16's s16.c, pico-tmnt's,
 * pico-rastan's and pico-salamander's).
 */
#include "r2_internal.h"
#include "r2_bus.h"
#include "m68k.h"

r2_t m = {.set = -1};

r2_page_t r2_rd[256];
r2_wpage_t r2_wr[256];
const uint16_t *r2_fetch_page[256];

/* what is not mapped executes as zeros */
static const uint16_t zero_page[2048];

/* The 4 KB pages of the program ROM kept in SRAM, by their offset in the
 * ROM, in order of how much they are read: the host harness's --profile of
 * attract mode and scripted play, the six read most in both, then the five
 * read most in play: 87% of play's instructions (robocop2, Euro/Asia v0.10;
 * another version laid out differently only runs slower). */
#define NHOT_MAX 12
static const uint8_t hot_pages[NHOT_MAX] = {2, 96, 17, 12, 29, 4, 6, 30, 68, 31, 7};
static const uint8_t nhot = 11;
static uint16_t *hot_copy[256]; /* by ROM offset / 4 KB: the SRAM copy, or NULL */

#if R2_FRAME_STATS
uint32_t r2_prof[R2_NPROF];
#endif

/* the 68000's cycles of this frame run so far (the last frame's overshoot
 * included) */
static int32_t done;
static int32_t debt;
/* the 68000's interrupt lines (bit n: level n), held until cleared */
static uint8_t irq_lines;

/* the interrupt controller (deco_irq) */
static struct
{
    uint8_t target;   /* 0: the raster interrupt is IRQ 3, 1: IRQ 4 */
    uint8_t masked;   /* the raster interrupt masked */
    uint8_t scanline; /* the line it comes at */
    uint8_t raster;   /* raised, not yet acknowledged */
    uint8_t vblank;
} irq;

/* the frame's cycle of the next raster interrupt, or a cycle past the frame */
static int32_t raster_at;

uint32_t R2_HOT(r2_main_cycle_now)(void)
{
    int32_t cycle = done + m68k_cycles_run();
    if (cycle < 0)
        cycle = 0;
    return (uint32_t)cycle;
}

static void R2_HOT(update_irq)(void)
{
    int level = 0;
    for (int l = 7; l > 0; l--)
        if (irq_lines & (1 << l))
        {
            level = l;
            break;
        }
    m68k_set_irq((unsigned)level);
}

/* MAME's ASSERT_LINE: taking the interrupt leaves the line as it is */
int R2_HOT(r2_m68k_int_ack)(int level)
{
    (void)level;
    return M68K_INT_ACK_AUTOVECTOR;
}

static void R2_HOT(raster_ack)(void)
{
    irq.raster = 0;
    irq_lines &= (uint8_t) ~((1 << 3) | (1 << 4));
    update_irq();
}

/* The next raster interrupt of this frame: at the start of the line chosen,
 * a line of the picture, if that is still to come (`now`: the frame's cycle
 * now). */
static void R2_HOT(plan_raster)(int32_t now)
{
    raster_at = R2_MAIN_PER_FRAME + 1;
    if (irq.masked || irq.scanline < R2_PIC_TOP || irq.scanline >= R2_VBLANK_START)
        return;
    const int32_t c = r2_line_cycle(irq.scanline);
    if (c >= now)
        raster_at = c;
}

static void R2_HOT(add_event)(uint8_t kind, uint8_t value)
{
    if (m.nevents >= R2_MAX_EVENTS)
    {
        m.stats.events_dropped++;
        return;
    }
    r2_event_t *e = &m.events[m.nevents++];
    e->cycle = r2_main_cycle_now();
    if (e->cycle >= R2_MAIN_PER_FRAME)
        e->cycle = R2_MAIN_PER_FRAME - 1;
    e->kind = kind;
    e->value = value;
}

void R2_HOT(r2_sound_latch_w)(uint8_t value)
{
    add_event(R2_EV_LATCH, value);
    m.stats.latch_writes++;
}

/* --- The inputs (r2_deco146.c reads them) -------------------------------- */

uint16_t R2_HOT(r2_port_a)(void)
{
    const uint32_t in = m.inputs;
    unsigned v = 0;
    for (int p = 0; p < 2; p++)
    {
        const uint32_t b = in >> (8 * p);
        unsigned w = 0;
        if (b & R2_IN_UP)
            w |= 0x01;
        if (b & R2_IN_DOWN)
            w |= 0x02;
        if (b & R2_IN_LEFT)
            w |= 0x04;
        if (b & R2_IN_RIGHT)
            w |= 0x08;
        if (b & R2_IN_B1)
            w |= 0x10;
        if (b & R2_IN_B2)
            w |= 0x20;
        if (b & R2_IN_B3)
            w |= 0x40;
        v |= w << (8 * p);
    }
    if (in & R2_IN_START1)
        v |= 0x0080;
    if (in & R2_IN_START2)
        v |= 0x8000;
    return (uint16_t)~v;
}

uint16_t R2_HOT(r2_port_b)(void)
{
    unsigned v = 0x07;
    if (m.inputs & R2_IN_COIN1)
        v &= ~0x01u;
    if (m.inputs & R2_IN_COIN2)
        v &= ~0x02u;
    if (m.inputs & R2_IN_SERVICE)
        v &= ~0x04u;
    /* vblank, active high: a run of the 68000 ends where it changes (see
     * r2_run_frame), so within a run it reads the same */
    if (r2_main_cycle_now() < R2_VBLANK_CYCLES)
        v |= 0x08;
    return (uint16_t)v;
}

uint16_t R2_HOT(r2_port_c)(void)
{
    return (uint16_t)(m.dsw[R2_DIP_DSW2] << 8 | m.dsw[R2_DIP_DSW1]);
}

/* ---------------------------------------------------------------------------
 * The page tables: the map is fixed
 * ------------------------------------------------------------------------ */

static void map_page(int p, const uint16_t *rd, uint16_t *wr, uint32_t mask, uint32_t lo, uint32_t span,
                     uint8_t type)
{
    r2_rd[p].ptr = rd;
    r2_rd[p].mask = mask;
    r2_rd[p].lo = lo;
    r2_rd[p].span = span;
    r2_rd[p].type = type;
    r2_wr[p].ptr = wr;
    r2_wr[p].mask = mask;
    r2_wr[p].lo = lo;
    r2_wr[p].span = span;
    r2_wr[p].type = type;
}

static void map_pages(void)
{
    for (int p = 0; p < 256; p++)
        map_page(p, NULL, NULL, 0xffff, 0, 0x10000, R2_PG_NONE);
    const uint16_t *rom = (const uint16_t *)m.part[R2_P_MAIN];
    const uint32_t rom_size = m.part_size[R2_P_MAIN];
    for (uint32_t p = 0; p < rom_size >> 16; p++)
        map_page((int)p, rom + (p << 15), NULL, 0xffff, 0, 0x10000, R2_PG_ROM);
    map_page(0x14, NULL, NULL, 0xffff, 0, 0, R2_PG_VIDEO);
    map_page(0x15, NULL, NULL, 0xffff, 0, 0, R2_PG_VIDEO);
    map_page(0x18, m.spr, m.spr, 0x7ff, 0, 0x800, R2_PG_IO);
    map_page(0x19, NULL, NULL, 0xffff, 0, 0, R2_PG_IO);
    /* the palette: read directly, written on the slow side (its cache) */
    map_page(0x1a, m.pal, NULL, 0x1fff, 0x8000, 0x2000, R2_PG_PAL);
    map_page(0x1b, m.ram, m.ram, 0x3fff, 0x8000, 0x4000, R2_PG_RAM);
    map_page(0x1f, NULL, NULL, 0xffff, 0, 0, R2_PG_MISC);

    /* instruction fetches in the first megabyte: 4 KB pages */
    for (int page = 0; page < 256; page++)
    {
        const uint32_t ro = (uint32_t)page << 12;
        if (ro < rom_size)
            r2_fetch_page[page] = hot_copy[page] ? hot_copy[page] : rom + ro / 2;
        else
            r2_fetch_page[page] = zero_page;
    }
}

/* ---------------------------------------------------------------------------
 * The slow side of the bus
 * ------------------------------------------------------------------------ */

static inline void combine(uint16_t *r, unsigned v, unsigned mask)
{
    *r = (uint16_t)((*r & ~mask) | (v & mask));
}

/* a DECO 55's register written: during the picture, a change from the line
 * it is seen on (the next one when written in the hblank) */
static void R2_HOT(control_w)(int chip, unsigned reg, unsigned v, unsigned mask)
{
    r2_deco16_t *c = &m.deco[chip];
    const uint16_t old = c->ctrl[reg];
    combine(&c->ctrl[reg], v, mask);
    if (c->ctrl[reg] == old)
        return;
    const int32_t now = (int32_t)r2_main_cycle_now();
    if (now < R2_VBLANK_CYCLES)
        return; /* before the picture: in m.ctrl_top */
    int row = now / R2_LINE_CYCLES - R2_VBLANK_LINES;
    if (now % R2_LINE_CYCLES >= R2_HBLANK_CYCLE)
        row++;
    if (row < 0)
        row = 0;
    if (row >= R2_H)
        return;
    if (m.nchanges >= R2_MAX_CTRL_CHANGES)
        return;
    r2_ctrl_change_t *e = &m.changes[m.nchanges++];
    e->row = (uint8_t)row;
    e->chip = (uint8_t)chip;
    e->reg = (uint8_t)reg;
    e->value = c->ctrl[reg];
    m.stats.control_splits++;
}

/* a DECO 55's RAM at offset o of its page, or NULL */
static inline uint16_t *R2_HOT(deco_ram)(r2_deco16_t *c, unsigned o)
{
    if (o >= 0x4000 && o < 0x5000)
        return &c->vram[0][(o - 0x4000) >> 1];
    if (o >= 0x6000 && o < 0x7000)
        return &c->vram[1][(o - 0x6000) >> 1];
    if (o >= 0xc000 && o < 0xc800)
        return &c->rowscroll[0][(o - 0xc000) >> 1];
    if (o >= 0xe000 && o < 0xe800)
        return &c->rowscroll[1][(o - 0xe000) >> 1];
    return NULL;
}

static unsigned R2_HOT(irq_read)(unsigned reg)
{
    switch (reg)
    {
    case 1:
        return irq.scanline;
    case 2: /* the raster interrupt acknowledged */
        raster_ack();
        r2_m68k_changes++;
        return 0xff;
    case 3:
    {
        const int32_t now = (int32_t)r2_main_cycle_now();
        unsigned v = 0x80;
        if (irq.raster)
            v |= 0x20;
        if (irq.vblank)
            v |= 0x10;
        if (now < R2_VBLANK_CYCLES)
            v |= 0x02;
        if (now % R2_LINE_CYCLES >= R2_HBLANK_CYCLE)
            v |= 0x01;
        r2_m68k_changes++; /* the hblank bit changes within a run */
        return v;
    }
    }
    return 0;
}

static void R2_HOT(irq_write)(unsigned reg, unsigned v)
{
    switch (reg)
    {
    case 0:
        irq.target = (v >> 4) & 1;
        irq.masked = (v >> 1) & 1;
        if (irq.masked)
            raster_ack();
        break;
    case 1:
        irq.scanline = (uint8_t)v;
        break;
    case 2: /* vblank acknowledged */
        irq.vblank = 0;
        irq_lines &= (uint8_t) ~(1 << 5);
        update_irq();
        break;
    }
    plan_raster((int32_t)r2_main_cycle_now());
    m68k_end_timeslice(); /* the run loop sees the raster interrupt again */
}

#ifndef PICO_ON_DEVICE
uint32_t r2_slow_count[256][2]; /* host harness: slow reads, writes per page */
#endif

static unsigned R2_HOT(read_word)(unsigned a)
{
#ifndef PICO_ON_DEVICE
    r2_slow_count[(a >> 16) & 0xff][0]++;
#endif
    const unsigned o = a & 0xffff;
    switch (r2_rd[a >> 16].type)
    {
    case R2_PG_VIDEO:
    {
        r2_deco16_t *c = &m.deco[(a >> 16) & 1];
        if (o < 0x10)
            return c->ctrl[o >> 1];
        const uint16_t *p = deco_ram(c, o);
        return p ? *p : 0;
    }
    case R2_PG_IO:
        if ((a >> 16) == 0x18 && o >= 0xc000)
            return r2_deco146_read(o - 0xc000);
        return 0;
    case R2_PG_RAM:
        if (o < 8)
            return irq_read(o >> 1);
        return 0;
    case R2_PG_MISC:
        if (o == 0x8000)
            return m.dsw[R2_DIP_DSW3];
        return 0;
    }
    return 0;
}

unsigned R2_HOT(r2_m68k_read16_slow)(unsigned a)
{
    R2_PROF_START(t0);
    const unsigned w = read_word(a);
    R2_PROF_ADD(12, t0);
    return w;
}

unsigned R2_HOT(r2_m68k_read8_slow)(unsigned a)
{
    R2_PROF_START(t0);
    const unsigned w = read_word(a & ~1u);
    const unsigned r = (a & 1) ? (w & 0xff) : (w >> 8);
    R2_PROF_ADD(12, t0);
    return r;
}

/* a write of 16 bits or 8 (mask: the byte lanes, 0xff00 the high one) */
static void R2_HOT(write_slow)(unsigned a, unsigned v, unsigned mask)
{
#ifndef PICO_ON_DEVICE
    r2_slow_count[(a >> 16) & 0xff][1]++;
#endif
    const unsigned o = a & 0xffff;
    switch (r2_wr[a >> 16].type)
    {
    case R2_PG_VIDEO:
    {
        const int chip = (a >> 16) & 1;
        if (o < 0x10)
            control_w(chip, o >> 1, v, mask);
        else
        {
            uint16_t *p = deco_ram(&m.deco[chip], o);
            if (p)
                combine(p, v, mask);
        }
        r2_m68k_changes++;
        break;
    }
    case R2_PG_IO:
        if ((a >> 16) == 0x18 && o >= 0xc000)
            r2_deco146_write(o - 0xc000, (uint16_t)v, (uint16_t)mask);
        else if ((a >> 16) == 0x19 && o == 0x8000) /* sprite DMA */
            memcpy(m.sprbuf, m.spr, sizeof(m.sprbuf));
        r2_m68k_changes++;
        break;
    case R2_PG_PAL:
        if (o >= 0x8000 && o < 0xa000)
        {
            uint16_t *p = &m.pal[(o - 0x8000) >> 1];
            const uint16_t old = *p;
            combine(p, v, mask);
            if (*p != old)
                m.palette_dirty = 1;
        }
        break;
    case R2_PG_RAM:
        if (o < 8 && (mask & 0xff))
            irq_write(o >> 1, v & 0xff);
        r2_m68k_changes++;
        break;
    case R2_PG_MISC:
        if (o == 0x0000)
            combine(&m.pri, v, mask);
        r2_m68k_changes++;
        break;
    default:
        break;
    }
}

void R2_HOT(r2_m68k_write16_slow)(unsigned a, unsigned v)
{
    R2_PROF_START(t0);
    write_slow(a, v & 0xffff, 0xffff);
    R2_PROF_ADD(12, t0);
}

void R2_HOT(r2_m68k_write8_slow)(unsigned a, unsigned v)
{
    R2_PROF_START(t0);
    v &= 0xff;
    if (a & 1)
        write_slow(a & ~1u, v, 0x00ff);
    else
        write_slow(a, v << 8, 0xff00);
    R2_PROF_ADD(12, t0);
}

/* ---------------------------------------------------------------------------
 * Life cycle
 * ------------------------------------------------------------------------ */

void r2_init(r2_fmt_t fmt, int samplerate)
{
    m.fmt = fmt;
    m.samplerate = samplerate;
    m.set = -1;
    for (int p = 0; p < 256; p++)
        r2_fetch_page[p] = zero_page;
    r2_video_init();
}

int r2_start(r2_set_id_t set, int variant, const uint8_t *const *parts, const uint32_t *part_sizes,
             r2_alloc_fn fast, r2_alloc_fn slow)
{
    (void)slow;
    if ((int)set < 0 || set >= R2_SET_COUNT || variant < 0 || variant >= r2_sets[set].nvariants)
        return 0;
    m.set = -1;
    m.fast_bytes = 0;
    for (int p = 0; p < R2_P_COUNT; p++)
    {
        m.part[p] = parts[p];
        m.part_size[p] = part_sizes[p];
    }

    /* the hottest pages of the program ROM, copied into SRAM */
    for (int i = 0; i < 256; i++)
        hot_copy[i] = NULL;
    for (int i = 0; i < nhot; i++)
    {
        const uint32_t ro = (uint32_t)hot_pages[i] << 12;
        if (ro + 4096 > part_sizes[R2_P_MAIN])
            continue;
        uint16_t *copy = fast ? (uint16_t *)fast(4096) : NULL;
        if (!copy)
            break;
        memcpy(copy, parts[R2_P_MAIN] + ro, 4096);
        hot_copy[ro >> 12] = copy;
        m.fast_bytes += 4096;
    }

    uint8_t dips[R2_DIP_PORTS];
    r2_dip_defaults(set, variant, dips);
    r2_set_dips(dips);
    m.set = set;
    m.variant = variant;

    static int cpu_done;
    if (!cpu_done)
    {
        m68k_init();
        m68k_set_cpu_type(M68K_CPU_TYPE_68000);
        cpu_done = 1;
    }
    r2_sound_start();
    r2_reset();
    return 1;
}

int r2_running(void)
{
    return m.set;
}

uint32_t r2_fast_bytes(void)
{
    return m.fast_bytes;
}

const r2_stats_t *r2_stats(void)
{
    m.stats.main_pc = m68k_get_reg(NULL, M68K_REG_PC);
    m.stats.sound_pc = r2_sound_pc();
    extern uint32_t r2_m68k_spins;
    m.stats.m68k_spins = r2_m68k_spins;
    return &m.stats;
}

void r2_set_dips(const uint8_t *ports)
{
    for (int p = 0; p < R2_DIP_PORTS; p++)
        m.dsw[p] = ports[p];
}

void r2_reset(void)
{
    if (m.set < 0)
        return;
    memset(m.ram, 0, sizeof(m.ram));
    memset(m.spr, 0, sizeof(m.spr));
    memset(m.sprbuf, 0, sizeof(m.sprbuf));
    memset(m.pal, 0, sizeof(m.pal));
    memset(m.deco, 0, sizeof(m.deco));
    memset(m.ctrl_top, 0, sizeof(m.ctrl_top));
    m.nchanges = 0;
    m.pri = 0;
    m.palette_dirty = 1;
    m.nevents = 0;
    m.frame = 0;
    done = debt = 0;
    irq_lines = 0;
    memset(&irq, 0, sizeof(irq));
    irq.masked = 1;
    raster_at = R2_MAIN_PER_FRAME + 1;
    memset(&m.stats, 0, sizeof(m.stats));
    map_pages();
    r2_deco146_reset();
    r2_video_reset();
    m68k_set_irq(0);
    m68k_pulse_reset();
}

/* ---------------------------------------------------------------------------
 * Running
 * ------------------------------------------------------------------------ */

/* The 68000 up to cycle `target` of the frame, raising the raster
 * interrupt at its line. */
static void R2_HOT(run_to)(int32_t target)
{
    while (done < target)
    {
        int32_t next = target;
        if (raster_at > done && raster_at < next)
            next = raster_at;
        if (raster_at <= done)
        {
            /* its line has begun: raised now */
            raster_at = R2_MAIN_PER_FRAME + 1;
            irq.raster = 1;
            irq_lines |= (uint8_t)(1 << (irq.target ? 4 : 3));
            update_irq();
            m.stats.raster_irqs++;
            continue;
        }
        R2_PROF_START(t0);
        done += m68k_execute(next - done);
        R2_PROF_ADD(11, t0);
    }
}

void R2_HOT(r2_run_frame)(uint32_t inputs)
{
    if (m.set < 0)
        return;
    m.inputs = inputs;
    m.nevents = 0;
    m.nchanges = 0;
    R2_PROF_START(t0);

    /* the start of vblank: IRQ 5, held until acknowledged */
    irq.vblank = 1;
    irq_lines |= 1 << 5;
    update_irq();
    m.stats.main_irqs++;

    done = debt;
    plan_raster(done);
    /* the end of vblank ends a run: the vblank bits read the same within
     * one; the registers there are the picture's first line's */
    run_to(R2_VBLANK_CYCLES);
    memcpy(m.ctrl_top[0], m.deco[0].ctrl, sizeof(m.ctrl_top[0]));
    memcpy(m.ctrl_top[1], m.deco[1].ctrl, sizeof(m.ctrl_top[1]));
    plan_raster(done);
    run_to(R2_MAIN_PER_FRAME);
    debt = done - R2_MAIN_PER_FRAME;
    m.frame++;
    R2_PROF_ADD(0, t0);
    if (m.nevents > (int)m.stats.max_events)
        m.stats.max_events = (uint32_t)m.nevents;
}

int r2_take_events(const r2_event_t **events)
{
    *events = m.events;
    return m.nevents;
}
