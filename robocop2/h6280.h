// license:BSD-3-Clause
// copyright-holders:Bryan McPhail
/*
 * Hudson Soft HuC6280 CPU core: the 65C02-derived CPU with the 8 memory
 * mapper registers (MPR0-7, a 21-bit physical bus), the block transfer
 * instructions, the T flag, the two speed modes, the interrupt controller
 * (IRQ1, IRQ2, timer, NMI), the internal timer and the 8-bit I/O port.
 *
 * A port of MAME's src/devices/cpu/h6280/h6280.cpp (MAME commit
 * ea0662dec1316990a89ded890d4f6a11bb24797e) to plain C. MAME's core is
 * Copyright Bryan McPhail, based (with permission) on the 6502 emulator by
 * Juergen Buchmueller. Instruction semantics, flags (T flag, decimal mode),
 * cycle counts (including the VDC/VCE penalty cycle and the block
 * transfers), the speed modes, the interrupt logic with MAME's one-instruction
 * delays, the timer and the I/O page registers are MAME's h6280_device.
 * Dropped: the device framework, save states, the debugger, the PSG (writes
 * to it only set the I/O buffer, as MAME's psg_w does besides driving the
 * c6280) and HOLD_LINE (the interrupt acknowledge that clears a held line).
 *
 * Cycles are clocks of the CPU's input clock, as MAME's icount counts them:
 * an instruction cycle costs 4 clocks in low speed mode (after reset) and 1
 * after CSH. An instruction always runs to its end (a block transfer runs
 * whole), the budget is checked between instructions, and the overshoot is
 * carried into the next h6280_run() through icount.
 *
 * Memory: every access goes to the 21-bit physical address after the MPR
 * mapping. Physical 1FE800-1FF7FF is the internal I/O page (PSG, timer, I/O
 * port, interrupt registers); the rest goes to read/write. Whole 8 KB
 * physical banks of plain memory (ROM, RAM) can be mapped with h6280_map():
 * they are then read and/or written directly, without a callback. Bank FF
 * (1FE000-1FFFFF, the VDC area and the I/O page) cannot be mapped.
 * ST0/ST1/ST2 write MAME's separate I/O space (offsets 0, 2, 3) through
 * io_w.
 *
 * Use: h6280_init(), h6280_map() for the plain memory, fill in the callbacks
 * and user, then h6280_reset() (the reset reads the vector at FFFE/FFFF).
 *
 * pico-robocop adds the loop skip (h6280.c's loop_check, off unless the
 * board gives loop_found; off with H6280_NO_LOOP_SKIP).
 */
#ifndef H6280_H
#define H6280_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The board build may define H6280_HOT to place the hot code in SRAM, and
 * H6280_RODATA for the core's tables (it has none at present). Building
 * h6280.c with H6280_SMALL inlines fewer helpers: smaller code, more calls. */
#ifndef H6280_HOT
#define H6280_HOT(f) f
#endif
#ifndef H6280_RODATA
#define H6280_RODATA
#endif

/* Input lines (MAME's numbering). */
enum
{
    H6280_IRQ1_LINE = 0,  /* vector FFF8, disabled by bit 1 of the IRQ disable register */
    H6280_IRQ2_LINE = 1,  /* vector FFF6 (shared with BRK), disabled by bit 0 */
    H6280_TIMER_LINE = 2, /* vector FFFA, disabled by bit 2; normally raised by the timer */
    H6280_NMI_LINE = 64   /* vector FFFC; MAME's INPUT_LINE_NMI */
};

typedef struct h6280
{
    /* registers */
    uint16_t pc;
    uint16_t ppc; /* the PC of the last instruction */
    uint8_t a, x, y, p;
    uint8_t s;       /* stack pointer; the stack is 0x100-0x1FF of the MPR1 bank */
    uint8_t mmr[8];  /* MPR0-7: bank of each 8 KB of the logical space */
    uint16_t ea;     /* scratch: the current instruction's effective address (MAME's m_ea) */

    /* interrupts, timer, I/O page */
    uint8_t irq_mask;         /* IRQ disable register: bit 0 IRQ2, bit 1 IRQ1, bit 2 timer */
    uint8_t timer_status;     /* timer running */
    uint8_t clocks_per_cycle; /* 4 = low speed, 1 = high speed */
    uint8_t nmi_state;
    uint8_t irq_state[3]; /* IRQ1, IRQ2, timer: 0 clear, 1 asserted */
    uint8_t irq_pending;  /* MAME's m_irq_pending: 2/1 = take an interrupt after 2/1 instructions */
    uint8_t io_buffer;    /* last value written to the I/O page */
    uint8_t timer_scale;  /* MAME's set_timer_scale(); 1 */
    int32_t timer_value;  /* clocks to the next timer interrupt; counts down even when stopped */
    int32_t timer_load;   /* reload value, in clocks */

    int32_t icount; /* clocks left in the current run; may end negative */

    /* directly mapped 8 KB physical banks (h6280_map()); NULL: the callback */
    const uint8_t *read_bank[256];
    uint8_t *write_bank[256];

    /* the board: physical addresses (21 bits) outside the I/O page; a NULL
     * read callback reads 0 (MAME's unmapped value), a NULL write drops */
    uint8_t (*read)(void *user, uint32_t addr);
    void (*write)(void *user, uint32_t addr, uint8_t data);
    /* ST0/ST1/ST2: MAME's I/O space, offset 0, 2 or 3; NULL drops */
    void (*io_w)(void *user, int offset, uint8_t data);
    /* the I/O port at 1FF000 (K0-7 in, O0-7 out); a NULL port_r reads the
     * I/O buffer, as MAME's unhooked port does */
    uint8_t (*port_r)(void *user);
    void (*port_w)(void *user, uint8_t data);
    void *user;

    /* pico-robocop: the loop skip (see h6280.c). The CPU adds 1 to effects
     * for every write, every access to the I/O page and every interrupt
     * taken; the board adds 1 for a read with a side effect. loop_found is
     * called when the CPU is back at the target of a backward branch with
     * its state as it was and no effect in between, `period` clocks later:
     * returning 1 has h6280_run() return at once. */
    uint32_t effects;
    int (*loop_found)(void *user, int period);
    uint8_t loop_valid, loop_off;
    uint16_t loop_pc;
    int32_t loop_icount;
    uint32_t loop_effects;
    uint8_t loop_regs[24];
} h6280_t;

/* Clears the whole state, bank map and callbacks included; timer_scale is
 * set to 1. */
void h6280_init(h6280_t *cpu);

/* Maps physical [start, start + size) to memory: reads come from read[],
 * writes go to write[] (either may be NULL to keep the callback for that
 * direction). start and size must be multiples of 8 KB (0x2000); bank FF
 * is left alone. Use it for plain memory only: a mapped access has no side
 * effect and no callback. Returns 0, or -1 if start/size are not aligned
 * or out of range. */
int h6280_map(h6280_t *cpu, uint32_t start, uint32_t size, const uint8_t *read, uint8_t *write);

/* MAME's device_reset(): registers and MPRs to 0, P = I|B, S = FF, the PC
 * from FFFE/FFFF (physical 1FFE/1FFF), low speed, timer stopped, preload
 * 128 * 1024 * timer_scale. The input line states and icount are kept. */
void h6280_reset(h6280_t *cpu);

/* MAME's execute_run() for a budget of `cycles` clocks added to icount: if
 * icount is then positive, instructions run until it is no longer; the
 * overshoot stays in icount. Interrupt lines set between two runs are seen
 * after the first instruction of the next run, as in MAME. */
void h6280_run(h6280_t *cpu, int cycles);

/* MAME's execute_run() with a budget that ends after one instruction: the
 * pending-interrupt countdown, one instruction, the interrupt it lets in,
 * the timer check. Returns the clocks used, which are also taken off
 * icount. */
int h6280_step(h6280_t *cpu);

/* Input line `line` (H6280_*_LINE), state 0 = clear, else asserted. As
 * MAME's execute_set_input(): IRQ1/IRQ2/timer are level lines; NMI takes
 * effect on every assert, and a clear is ignored. Call it between runs. */
void h6280_set_irq_line(h6280_t *cpu, int line, int state);

/* pico-robocop: up to `turns` turns of `period` clocks pass at once, as
 * instructions that change nothing but the time would (the loop skip),
 * fewer where the running timer would run out in them. Returns the turns
 * taken. */
int h6280_burn_turns(h6280_t *cpu, int period, int turns);

/* debugging */
static inline uint16_t h6280_get_pc(const h6280_t *cpu)
{
    return cpu->pc;
}
/* physical address of a logical one, through the MPRs */
static inline uint32_t h6280_translate(const h6280_t *cpu, uint16_t addr)
{
    return ((uint32_t)cpu->mmr[addr >> 13] << 13) | (addr & 0x1fffu);
}

#ifdef __cplusplus
}
#endif

#endif
