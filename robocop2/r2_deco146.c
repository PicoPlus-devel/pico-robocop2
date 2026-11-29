/*
 * RoboCop 2's DECO 75, a DECO 146: the inputs, the DIP switches, the sound
 * latch and the protection, after MAME's src/mame/dataeast/deco146.cpp
 * (license BSD-3-Clause, copyright-holders David Haywood, Charles
 * MacDonald) and cninja.cpp's ioprot_r/ioprot_w (Bryan McPhail).
 *
 * The chip has two banks of 0x80 words of RAM. A write stores its word in
 * the current bank (at the address's low byte); the XOR, mask and sound
 * latch ports are also registers. Each of 0x400 read addresses returns one
 * RAM word or input port with its bits moved about (nibble by nibble, some
 * rotated), XORed and masked as its table entry says (r2_deco146_table.h);
 * RoboCop 2's board XORs the read address with 0x44a first. Reading the
 * address just written returns the written word, once. Reading the
 * bankswitch location (0x78) swaps the banks.
 *
 * RoboCop 2 maps it at 0x18c000-0x18ffff with no address scrambling: the
 * chip sees the low 11 bits of the offset (cninja.cpp's bitswap drops bits
 * 11-13), all in its first chip select, the protection area.
 */
#include "r2_internal.h"
#include "r2_bus.h" /* r2_m68k_changes */

typedef struct
{
    int16_t location;   /* RAM byte offset, or -1/-2/-3: input port A/B/C */
    uint8_t code[4];    /* per input nibble: 0 dropped, 1 + 4 * nibble + rotation */
    uint8_t flags;      /* bit 0: XOR applied, bit 1: mask (NAND) applied */
} r2_d146_entry_t;

#include "r2_deco146_table.h"

#define BANKSWAP_LOCATION 0x78
#define MAGIC_READ_XOR 0x44a
#define XOR_PORT 0x2c
#define MASK_PORT 0x36
#define SOUND_PORT 0x64

static struct
{
    uint16_t rambank[2][0x80];
    uint8_t bank;
    uint16_t nand, xor_;
    uint16_t latchaddr, latchdata;
    uint8_t latchflag;
} d;

/* the output bits of a nibble's value for each code (deco146.h's NIBxRy:
 * input bit j of the nibble to output bit 4 * x + (j + y) mod 4, as MAME's
 * weights lists) */
static uint16_t R2_RAM_DATA nibtab[17][16];

static void build_nibtab(void)
{
    for (int c = 0; c < 17; c++)
        for (int v = 0; v < 16; v++)
        {
            uint16_t out = 0;
            if (c)
            {
                const int x = (c - 1) / 4, r = (c - 1) % 4;
                for (int j = 0; j < 4; j++)
                    if (v & (1 << j))
                        out |= (uint16_t)(1u << (4 * x + ((j + r) & 3)));
            }
            nibtab[c][v] = out;
        }
}

void r2_deco146_reset(void)
{
    static int built;
    if (!built)
    {
        build_nibtab();
        built = 1;
    }
    memset(d.rambank, 0xff, sizeof(d.rambank)); /* device_start: 0xffff */
    d.bank = 0;
    d.latchaddr = 0xffff;
    d.latchdata = 0;
    d.latchflag = 0;
    d.xor_ = 0;
    d.nand = 0;
}

static uint16_t R2_HOT(getloc)(uint16_t address, int *location)
{
    const r2_d146_entry_t *e = &d146_table[(address >> 1) & 0x3ff];
    *location = e->location;
    uint16_t v;
    switch (e->location)
    {
    case -1:
        v = r2_port_a();
        break;
    case -2:
        v = r2_port_b();
        break;
    case -3:
        v = r2_port_c();
        break;
    default:
        v = d.rambank[d.bank][(e->location >> 1) & 0x7f];
        break;
    }
    uint16_t r = (uint16_t)(nibtab[e->code[0]][v & 15] | nibtab[e->code[1]][(v >> 4) & 15] |
                            nibtab[e->code[2]][(v >> 8) & 15] | nibtab[e->code[3]][v >> 12]);
    if (e->flags & 1)
        r ^= d.xor_;
    if (e->flags & 2)
        r &= (uint16_t)~d.nand;
    return r;
}

uint16_t R2_HOT(r2_deco146_read)(uint32_t offset)
{
    uint16_t address = (uint16_t)(offset & 0x7ff);
    if (address == d.latchaddr && d.latchflag)
    {
        d.latchflag = 0;
        r2_m68k_changes++;
        return d.latchdata;
    }
    if (d.latchflag)
    {
        d.latchflag = 0;
        r2_m68k_changes++;
    }
    address ^= MAGIC_READ_XOR;
    int location;
    const uint16_t r = getloc(address, &location);
    if (location == BANKSWAP_LOCATION)
    {
        d.bank ^= 1;
        r2_m68k_changes++;
    }
    return r;
}

void R2_HOT(r2_deco146_write)(uint32_t offset, uint16_t data, uint16_t mask)
{
    const uint16_t address = (uint16_t)(offset & 0x7ff);
    d.latchaddr = address;
    d.latchdata = data;
    d.latchflag = 1;
    const unsigned port = address & 0xff;
    if (port == XOR_PORT)
        d.xor_ = (uint16_t)((d.xor_ & ~mask) | (data & mask));
    else if (port == MASK_PORT)
        d.nand = (uint16_t)((d.nand & ~mask) | (data & mask));
    else if (port == SOUND_PORT)
        r2_sound_latch_w((uint8_t)data);
    uint16_t *w = &d.rambank[d.bank][port >> 1];
    *w = (uint16_t)((*w & ~mask) | (data & mask));
    r2_m68k_changes++;
}
