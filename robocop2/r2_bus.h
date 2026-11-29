/*
 * The 68000's bus: what Musashi reads and writes, inline, through page
 * tables (r2.c). Included by m68kconf.h, so every file of Musashi sees it.
 *
 *   - r2_rd and r2_wr: a page of 64 KB each, with a pointer to the words
 *     it reaches (ROM, RAM, with its mirroring as an address mask) for the
 *     offsets lo..lo+span-1, or NULL; the rest goes to the slow side of
 *     r2.c (the playfields' chips, the DECO 146, the palette, the interrupt
 *     controller, writes to ROM). RoboCop 2 has RAM and I/O in one page:
 *     the sprite RAM beside the DECO 146, the work RAM beside the interrupt
 *     controller.
 *   - r2_fetch_page: for instruction fetches in the first megabyte (where
 *     the game has its ROM), a page of 4 KB each: the ROM (its pages read
 *     most copied into SRAM), a page of zeros for the rest. Above it,
 *     fetches go through r2_rd.
 * The memory is 16-bit words in the host's byte order, so a byte at address
 * A is at byte A ^ 1 of its word (both the host and the board are
 * little-endian).
 *
 * From pico-robocop's rc_bus.h (from pico-system16's, pico-tmnt's,
 * pico-rastan's and pico-salamander's).
 */
#ifndef R2_BUS_H
#define R2_BUS_H

#include <stdint.h>

#include "r2_internal.h"

extern r2_page_t r2_rd[256];
extern r2_wpage_t r2_wr[256];
extern const uint16_t *r2_fetch_page[256];

/* musashi/m68kcpu.c: for the polling loop detector, the I/O changes and the
 * words of RAM written since its last check, with what they held then */
extern uint32_t r2_m68k_changes;
typedef struct
{
    uint16_t *p[16];
    uint16_t old[16];
    uint8_t n, overflow;
} r2_m68k_wlog_t;
extern r2_m68k_wlog_t r2_m68k_wlog;

/* a word about to change */
static inline R2_INLINE_HOT void r2_m68k_log(uint16_t *p)
{
    if (r2_m68k_wlog.overflow)
        return;
    for (int i = 0; i < r2_m68k_wlog.n; i++)
        if (r2_m68k_wlog.p[i] == p)
            return;
    if (r2_m68k_wlog.n == 16)
    {
        r2_m68k_wlog.overflow = 1;
        return;
    }
    r2_m68k_wlog.p[r2_m68k_wlog.n] = p;
    r2_m68k_wlog.old[r2_m68k_wlog.n++] = *p;
}

/* r2.c: the interrupt acknowledge, and the slow side of the bus */
int r2_m68k_int_ack(int level);
unsigned r2_m68k_read16_slow(unsigned a);
unsigned r2_m68k_read8_slow(unsigned a);
void r2_m68k_write16_slow(unsigned a, unsigned v);
void r2_m68k_write8_slow(unsigned a, unsigned v);

static inline R2_INLINE_HOT unsigned r2_m68k_fetch16(unsigned a)
{
    a &= 0xffffff;
    if (a < 0x100000)
        return r2_fetch_page[a >> 12][(a & 0xfff) >> 1];
    const r2_page_t *p = &r2_rd[a >> 16];
    return p->ptr && (a & 0xffff) - p->lo < p->span ? p->ptr[(a & p->mask) >> 1] : 0;
}

static inline R2_INLINE_HOT unsigned r2_m68k_fetch32(unsigned a)
{
    return (r2_m68k_fetch16(a) << 16) | r2_m68k_fetch16(a + 2);
}

static inline R2_INLINE_HOT unsigned r2_m68k_read16(unsigned a)
{
    const r2_page_t *p = &r2_rd[(a >> 16) & 0xff];
    if (p->ptr && (a & 0xffff) - p->lo < p->span)
        return p->ptr[(a & p->mask) >> 1];
    return r2_m68k_read16_slow(a & 0xffffff);
}

static inline R2_INLINE_HOT unsigned r2_m68k_read8(unsigned a)
{
    const r2_page_t *p = &r2_rd[(a >> 16) & 0xff];
    if (p->ptr && (a & 0xffff) - p->lo < p->span)
        return ((const uint8_t *)p->ptr)[(a & p->mask) ^ 1];
    return r2_m68k_read8_slow(a & 0xffffff);
}

static inline R2_INLINE_HOT unsigned r2_m68k_read32(unsigned a)
{
    return (r2_m68k_read16(a) << 16) | r2_m68k_read16(a + 2);
}

static inline R2_INLINE_HOT void r2_m68k_write16(unsigned a, unsigned v)
{
    const r2_wpage_t *w = &r2_wr[(a >> 16) & 0xff];
    if (w->ptr && (a & 0xffff) - w->lo < w->span)
    {
        uint16_t *p = &w->ptr[(a & w->mask) >> 1];
        if (*p != (uint16_t)v)
        {
            r2_m68k_log(p);
            *p = (uint16_t)v;
        }
        return;
    }
    r2_m68k_write16_slow(a & 0xffffff, v);
}

static inline R2_INLINE_HOT void r2_m68k_write8(unsigned a, unsigned v)
{
    const r2_wpage_t *w = &r2_wr[(a >> 16) & 0xff];
    if (w->ptr && (a & 0xffff) - w->lo < w->span)
    {
        uint16_t *p = &w->ptr[(a & w->mask) >> 1];
        uint8_t *b = &((uint8_t *)p)[(a & 1) ^ 1];
        if (*b != (uint8_t)v)
        {
            r2_m68k_log(p);
            *b = (uint8_t)v;
        }
        return;
    }
    r2_m68k_write8_slow(a & 0xffffff, v);
}

static inline R2_INLINE_HOT void r2_m68k_write32(unsigned a, unsigned v)
{
    r2_m68k_write16(a, v >> 16);
    r2_m68k_write16(a + 2, v & 0xffff);
}

#endif
