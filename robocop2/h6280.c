// license:BSD-3-Clause
// copyright-holders:Bryan McPhail
/*
 * Hudson Soft HuC6280 CPU core, ported from MAME's
 * src/devices/cpu/h6280/h6280.cpp (commit ea0662de). See h6280.h.
 *
 * MAME's h6280.cpp: "Copyright Bryan McPhail, mish@tendril.co.uk. This
 * source code is based (with permission!) on the 6502 emulator by Juergen
 * Buchmueller."
 *
 * Function names follow MAME's, and so does the order of every memory
 * access and every cycle charge inside an instruction (the timer counter can
 * be read in the middle of one). MAME's comments are kept where they explain
 * something. MAME's H6280_LAZY_FLAGS is 0; only that variant is ported.
 */
#include "r2_port.h" /* pico-robocop: H6280_HOT, H6280_RODATA on the board */
#include "h6280.h"

#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t s8;
typedef int32_t s32;

/* 6280 flags */
enum
{
    fC = 0x01,
    fZ = 0x02,
    fI = 0x04,
    fD = 0x08,
    fB = 0x10,
    fT = 0x20,
    fV = 0x40,
    fN = 0x80
};

enum
{
    H6280_RESET_VEC = 0xfffe,
    H6280_NMI_VEC = 0xfffc,
    H6280_TIMER_VEC = 0xfffa,
    H6280_IRQ1_VEC = 0xfff8,
    H6280_IRQ2_VEC = 0xfff6 /* Aka BRK vector */
};

/* the internal I/O page (MAME's internal_map): 1FE800-1FEBFF PSG,
 * 1FEC00-1FEFFF timer, 1FF000-1FF3FF I/O port, 1FF400-1FF7FF interrupts */
#define IO_PAGE_START 0x1fe800u
#define IO_PAGE_SIZE 0x1000u

#define H6280_INLINE static inline __attribute__((always_inline))
#define H6280_NOINLINE static __attribute__((noinline))
/* H6280_SMALL: operand fetches and zero page accesses out of line too
 * (smaller, more calls); the default inlines them */
#ifdef H6280_SMALL
#define H6280_FETCH H6280_NOINLINE
#else
#define H6280_FETCH H6280_INLINE
#endif

#define PCL_SET(v) (cpu->pc = (u16)((cpu->pc & 0xff00) | (v)))
#define PCH_SET(v) (cpu->pc = (u16)((cpu->pc & 0x00ff) | ((v) << 8)))
#define PCL ((u8)cpu->pc)
#define PCH ((u8)(cpu->pc >> 8))

static void set_irq_line(h6280_t *cpu, int irqline, int state);

/* ---------------------------------------------------------------------------
 * The I/O page
 * ------------------------------------------------------------------------ */

H6280_INLINE void check_irq_lines(h6280_t *cpu)
{
    if (!cpu->irq_pending)
        cpu->irq_pending = 2;
}

static u8 H6280_HOT(irq_status_r)(h6280_t *cpu, u32 offset)
{
    int status;

    switch (offset & 3)
    {
    default:
        return cpu->io_buffer;
    case 3:
        status = 0;
        if (cpu->irq_state[1])
            status |= 1; /* IRQ 2 */
        if (cpu->irq_state[0])
            status |= 2; /* IRQ 1 */
        if (cpu->irq_state[2])
            status |= 4; /* TIMER */
        /* MAME masks with ~H6280_IRQ_MASK, its register enumeration value 7 */
        return (u8)(status | (cpu->io_buffer & ~7));
    case 2:
        return (u8)(cpu->irq_mask | (cpu->io_buffer & ~7));
    }
}

static void H6280_HOT(irq_status_w)(h6280_t *cpu, u32 offset, u8 data)
{
    cpu->io_buffer = data;
    switch (offset & 3)
    {
    default:
        cpu->io_buffer = data;
        break;

    case 2: /* Write irq mask */
        cpu->irq_mask = data & 0x7;
        check_irq_lines(cpu);
        break;

    case 3: /* Timer irq ack */
        set_irq_line(cpu, 2, 0);
        break;
    }
}

static u8 H6280_HOT(timer_r)(h6280_t *cpu)
{
    /* only returns countdown */
    return (u8)((((u32)cpu->timer_value >> 10) & 0x7f) | (cpu->io_buffer & 0x80));
}

static void H6280_HOT(timer_w)(h6280_t *cpu, u32 offset, u8 data)
{
    cpu->io_buffer = data;
    switch (offset & 1)
    {
    case 0: /* Counter preload */
        // matches HW behaviour, value is latched only with 0->1 counter enable transition
        cpu->timer_load = ((data & 127) + 1) * 1024 * cpu->timer_scale;
        return;

    case 1: /* Counter enable */
        if (data & 1)
        { /* stop -> start causes reload */
            if (cpu->timer_status == 0)
                cpu->timer_value = cpu->timer_load;
        }
        cpu->timer_status = data & 1;
        return;
    }
}

static u8 H6280_HOT(io_page_r)(h6280_t *cpu, u32 a)
{
    cpu->effects++; /* pico-robocop: the timer changes with the time */
    switch ((a - IO_PAGE_START) >> 10)
    {
    case 0: /* io_buffer_r: the PSG area reads the buffer */
        return cpu->io_buffer;
    case 1:
        return timer_r(cpu);
    case 2: /* port_r */
        return cpu->port_r ? cpu->port_r(cpu->user) : cpu->io_buffer;
    default:
        return irq_status_r(cpu, a);
    }
}

static void H6280_HOT(io_page_w)(h6280_t *cpu, u32 a, u8 data)
{
    switch ((a - IO_PAGE_START) >> 10)
    {
    case 0: /* psg_w: the PSG is not emulated */
        cpu->io_buffer = data;
        break;
    case 1:
        timer_w(cpu, a, data);
        break;
    case 2: /* port_w */
        cpu->io_buffer = data;
        if (cpu->port_w)
            cpu->port_w(cpu->user, data);
        break;
    default:
        irq_status_w(cpu, a, data);
        break;
    }
}

/* ---------------------------------------------------------------------------
 * Memory
 * ------------------------------------------------------------------------ */

/* the physical bus: mapped banks (never bank FF) inline, the I/O page and
 * the board's callbacks out of line */
H6280_NOINLINE u8 H6280_HOT(bus_r_slow)(h6280_t *cpu, u32 a)
{
    if (a - IO_PAGE_START < IO_PAGE_SIZE)
        return io_page_r(cpu, a);
    return cpu->read ? cpu->read(cpu->user, a) : 0;
}

H6280_NOINLINE void H6280_HOT(bus_w_slow)(h6280_t *cpu, u32 a, u8 data)
{
    if (a - IO_PAGE_START < IO_PAGE_SIZE)
        io_page_w(cpu, a, data);
    else if (cpu->write)
        cpu->write(cpu->user, a, data);
}

H6280_INLINE u8 bus_r(h6280_t *cpu, u32 a)
{
    const u8 *m = cpu->read_bank[a >> 13];
    if (m)
        return m[a & 0x1fff];
    return bus_r_slow(cpu, a);
}

H6280_INLINE void bus_w(h6280_t *cpu, u32 a, u8 data)
{
    cpu->effects++; /* pico-robocop: the loop skip */
    u8 *m = cpu->write_bank[a >> 13];
    if (m)
        m[a & 0x1fff] = data;
    else
        bus_w_slow(cpu, a, data);
}

H6280_INLINE u32 translated(const h6280_t *cpu, u16 addr)
{
    return ((u32)cpu->mmr[addr >> 13] << 13) | (addr & 0x1fffu);
}

H6280_INLINE void h6280_cycles(h6280_t *cpu, int cyc)
{
    int n = cyc * cpu->clocks_per_cycle;
    cpu->icount -= n;
    /* the timer counts down even while stopped and wraps after 2^31 clocks;
     * unsigned arithmetic gives MAME's (two's complement) wrap without UB */
    cpu->timer_value = (s32)((u32)cpu->timer_value - (u32)n);
}

H6280_INLINE void set_nz(h6280_t *cpu, u8 n)
{
    cpu->p = (u8)((cpu->p & ~(fN | fT | fZ)) | (n & fN) | ((n == 0) ? fZ : 0));
}

H6280_INLINE void clear_t(h6280_t *cpu)
{
    cpu->p &= (u8)~fT;
}

/***************************************************************
 *  CHECK_VDC_VCE_PENALTY
 * The CPU inserts 1 clock delay when accessing the VDC or VCE
 * area.
 ***************************************************************/
H6280_INLINE void check_vdc_vce_penalty(h6280_t *cpu, u16 addr)
{
    if ((translated(cpu, addr) & 0x1ff800) == 0x1fe000)
        h6280_cycles(cpu, 1);
}

/* MAME passes offs_t; translated() takes the low 16 bits */
H6280_NOINLINE u8 H6280_HOT(program_read8)(h6280_t *cpu, u32 addr)
{
    check_vdc_vce_penalty(cpu, (u16)addr);
    return bus_r(cpu, translated(cpu, (u16)addr));
}

H6280_NOINLINE void H6280_HOT(program_write8)(h6280_t *cpu, u32 addr, u8 data)
{
    check_vdc_vce_penalty(cpu, (u16)addr);
    bus_w(cpu, translated(cpu, (u16)addr), data);
}

/* zero page: offset 0x00-0xFF of the MPR1 bank, no penalty */
H6280_FETCH u8 H6280_HOT(program_read8z)(h6280_t *cpu, u32 addr)
{
    return bus_r(cpu, ((u32)cpu->mmr[1] << 13) | (addr & 0x1fff));
}

H6280_FETCH void H6280_HOT(program_write8z)(h6280_t *cpu, u32 addr, u8 data)
{
    bus_w(cpu, ((u32)cpu->mmr[1] << 13) | (addr & 0x1fff), data);
}

/* MAME writes `read(a) | (read(a + 1) << 8)`, whose order C++ leaves
 * unspecified; GCC reads the low byte first, and so does the port */
H6280_INLINE u16 program_read16(h6280_t *cpu, u32 addr)
{
    u8 lo = bus_r(cpu, translated(cpu, (u16)addr));
    u8 hi = bus_r(cpu, translated(cpu, (u16)(addr + 1)));
    return (u16)(lo | (hi << 8));
}

H6280_NOINLINE u16 H6280_HOT(program_read16z)(h6280_t *cpu, u32 addr)
{
    u32 bank = (u32)cpu->mmr[1] << 13;
    u8 lo = bus_r(cpu, bank | (addr & 0x1fff));
    u8 hi;
    if ((addr & 0xff) == 0xff)
        hi = bus_r(cpu, bank | ((addr - 0xff) & 0x1fff));
    else
        hi = bus_r(cpu, bank | ((addr + 1) & 0x1fff));
    return (u16)(lo | (hi << 8));
}

/* the stack: 0x100-0x1FF of the MPR1 bank (MAME's m_sp.d is 0x100 | S) */
H6280_INLINE void push(h6280_t *cpu, u8 value)
{
    bus_w(cpu, ((u32)cpu->mmr[1] << 13) | 0x100u | cpu->s, value);
    cpu->s--;
}

H6280_INLINE u8 pull(h6280_t *cpu)
{
    cpu->s++;
    return bus_r(cpu, ((u32)cpu->mmr[1] << 13) | 0x100u | cpu->s);
}

H6280_INLINE u8 read_opcode(h6280_t *cpu)
{
    return bus_r(cpu, translated(cpu, cpu->pc));
}

H6280_INLINE u8 read_opcode_arg(h6280_t *cpu)
{
    return bus_r(cpu, translated(cpu, cpu->pc));
}

/* ---------------------------------------------------------------------------
 * Interrupts
 * ------------------------------------------------------------------------ */

H6280_INLINE void compose_p(h6280_t *cpu, u8 set, u8 clr)
{
    cpu->p = (u8)((cpu->p & ~clr) | set);
}

static void H6280_HOT(do_interrupt)(h6280_t *cpu, u16 vector)
{
    cpu->effects++; /* pico-robocop: the loop skip */
    h6280_cycles(cpu, 7); /* 7 cycles for an int */
    push(cpu, PCH);
    push(cpu, PCL);
    compose_p(cpu, 0, fB);
    push(cpu, cpu->p);
    cpu->p = (u8)((cpu->p & ~fD) | fI); /* knock out D and set I flag */
    PCL_SET(program_read8(cpu, vector));
    PCH_SET(program_read8(cpu, vector + 1u));
}

/* MAME calls standard_irq_callback() for IRQ1 and IRQ2 here (the framework's
 * acknowledge, which only matters for HOLD_LINE) */
static void H6280_HOT(check_and_take_irq_lines)(h6280_t *cpu)
{
    if (cpu->nmi_state)
    {
        cpu->nmi_state = 0;
        do_interrupt(cpu, H6280_NMI_VEC);
    }
    else if (!(cpu->p & fI))
    {
        if (cpu->irq_state[2] && !(cpu->irq_mask & 0x4))
            do_interrupt(cpu, H6280_TIMER_VEC);
        else if (cpu->irq_state[0] && !(cpu->irq_mask & 0x2))
            do_interrupt(cpu, H6280_IRQ1_VEC);
        else if (cpu->irq_state[1] && !(cpu->irq_mask & 0x1))
            do_interrupt(cpu, H6280_IRQ2_VEC);
    }
}

static void H6280_HOT(set_irq_line)(h6280_t *cpu, int irqline, int state)
{
    if (irqline == H6280_NMI_LINE)
    {
        if (!state)
            return;
        cpu->nmi_state = 1;
        check_irq_lines(cpu);
    }
    else if (irqline >= 0 && irqline < 3)
    {
        /* If the state has not changed, just return */
        if (cpu->irq_state[irqline] == state)
            return;

        cpu->irq_state[irqline] = (u8)state;

        check_irq_lines(cpu);
    }
}

void H6280_HOT(h6280_set_irq_line)(h6280_t *cpu, int line, int state)
{
    set_irq_line(cpu, line, state ? 1 : 0);
}

/* ---------------------------------------------------------------------------
 * Effective addresses
 * ------------------------------------------------------------------------ */

/***************************************************************
 *  BRA  branch relative
 ***************************************************************/
H6280_INLINE void bra(h6280_t *cpu, int cond)
{
    clear_t(cpu);
    if (cond)
    {
        h6280_cycles(cpu, 4);
        u8 tmp = read_opcode_arg(cpu);
        cpu->pc++;
        cpu->ea = (u16)(cpu->pc + (s8)tmp);
        cpu->pc = cpu->ea;
    }
    else
    {
        cpu->pc++;
        h6280_cycles(cpu, 2);
    }
}

/* EA = zero page address */
H6280_FETCH void H6280_HOT(ea_zpg)(h6280_t *cpu)
{
    cpu->ea = read_opcode_arg(cpu);
    cpu->pc++;
}

/* EA = zero page address - T flag */
H6280_INLINE void ea_tflg(h6280_t *cpu)
{
    cpu->ea = cpu->x;
}

/* EA = zero page address + X */
H6280_FETCH void H6280_HOT(ea_zpx)(h6280_t *cpu)
{
    cpu->ea = (u8)(read_opcode_arg(cpu) + cpu->x);
    cpu->pc++;
}

/* EA = zero page address + Y */
H6280_FETCH void H6280_HOT(ea_zpy)(h6280_t *cpu)
{
    cpu->ea = (u8)(read_opcode_arg(cpu) + cpu->y);
    cpu->pc++;
}

/* EA = absolute address */
H6280_FETCH void H6280_HOT(ea_abs)(h6280_t *cpu)
{
    u8 lo = read_opcode_arg(cpu);
    cpu->pc++;
    u8 hi = read_opcode_arg(cpu);
    cpu->pc++;
    cpu->ea = (u16)(lo | (hi << 8));
}

/* EA = absolute address + X */
H6280_INLINE void ea_abx(h6280_t *cpu)
{
    ea_abs(cpu);
    cpu->ea = (u16)(cpu->ea + cpu->x);
}

/* EA = absolute address + Y */
H6280_INLINE void ea_aby(h6280_t *cpu)
{
    ea_abs(cpu);
    cpu->ea = (u16)(cpu->ea + cpu->y);
}

/* EA = zero page indirect (65c02 pre indexed w/o X) */
H6280_NOINLINE void H6280_HOT(ea_zpi)(h6280_t *cpu)
{
    u8 zp = read_opcode_arg(cpu);
    cpu->pc++;
    cpu->ea = program_read16z(cpu, zp);
}

/* EA = zero page + X indirect (pre indexed) */
H6280_NOINLINE void H6280_HOT(ea_idx)(h6280_t *cpu)
{
    u8 zp = (u8)(read_opcode_arg(cpu) + cpu->x);
    cpu->pc++;
    cpu->ea = program_read16z(cpu, zp);
}

/* EA = zero page indirect + Y (post indexed) */
H6280_NOINLINE void H6280_HOT(ea_idy)(h6280_t *cpu)
{
    u8 zp = read_opcode_arg(cpu);
    cpu->pc++;
    cpu->ea = (u16)(program_read16z(cpu, zp) + cpu->y);
}

/* EA = indirect (only used by JMP); MAME's 32-bit EA carries past FFFF,
 * which the 16-bit translation drops again */
H6280_NOINLINE void H6280_HOT(ea_ind)(h6280_t *cpu)
{
    ea_abs(cpu);
    u8 tmp = program_read8(cpu, cpu->ea);
    cpu->ea++;
    u8 hi = program_read8(cpu, cpu->ea);
    cpu->ea = (u16)(tmp | (hi << 8));
}

/* EA = indirect plus x (only used by JMP) */
H6280_NOINLINE void H6280_HOT(ea_iax)(h6280_t *cpu)
{
    ea_abs(cpu);
    cpu->ea = (u16)(cpu->ea + cpu->x);
    u8 tmp = program_read8(cpu, cpu->ea);
    cpu->ea++;
    u8 hi = program_read8(cpu, cpu->ea);
    cpu->ea = (u16)(tmp | (hi << 8));
}

H6280_FETCH u8 H6280_HOT(rd_imm)(h6280_t *cpu)
{
    u8 tmp = read_opcode_arg(cpu);
    cpu->pc++;
    return tmp;
}

H6280_INLINE u8 rd_zpg(h6280_t *cpu)
{
    ea_zpg(cpu);
    return program_read8z(cpu, cpu->ea);
}

H6280_INLINE u8 rd_zpx(h6280_t *cpu)
{
    ea_zpx(cpu);
    return program_read8z(cpu, cpu->ea);
}

H6280_INLINE u8 rd_zpy(h6280_t *cpu)
{
    ea_zpy(cpu);
    return program_read8z(cpu, cpu->ea);
}

H6280_INLINE u8 rd_abs(h6280_t *cpu)
{
    ea_abs(cpu);
    return program_read8(cpu, cpu->ea);
}

H6280_INLINE u8 rd_abx(h6280_t *cpu)
{
    ea_abx(cpu);
    return program_read8(cpu, cpu->ea);
}

H6280_INLINE u8 rd_aby(h6280_t *cpu)
{
    ea_aby(cpu);
    return program_read8(cpu, cpu->ea);
}

H6280_INLINE u8 rd_zpi(h6280_t *cpu)
{
    ea_zpi(cpu);
    return program_read8(cpu, cpu->ea);
}

H6280_INLINE u8 rd_idx(h6280_t *cpu)
{
    ea_idx(cpu);
    return program_read8(cpu, cpu->ea);
}

H6280_INLINE u8 rd_idy(h6280_t *cpu)
{
    ea_idy(cpu);
    return program_read8(cpu, cpu->ea);
}

H6280_INLINE u8 rd_tfl(h6280_t *cpu)
{
    ea_tflg(cpu);
    return program_read8z(cpu, cpu->ea);
}

H6280_INLINE void wb_ea(h6280_t *cpu, u8 tmp)
{
    program_write8(cpu, cpu->ea, tmp);
}

H6280_INLINE void wb_eaz(h6280_t *cpu, u8 tmp)
{
    program_write8z(cpu, cpu->ea, tmp);
}

H6280_INLINE void wr_zpg(h6280_t *cpu, u8 tmp)
{
    ea_zpg(cpu);
    wb_eaz(cpu, tmp);
}

H6280_INLINE void wr_zpx(h6280_t *cpu, u8 tmp)
{
    ea_zpx(cpu);
    wb_eaz(cpu, tmp);
}

H6280_INLINE void wr_zpy(h6280_t *cpu, u8 tmp)
{
    ea_zpy(cpu);
    wb_eaz(cpu, tmp);
}

H6280_INLINE void wr_abs(h6280_t *cpu, u8 tmp)
{
    ea_abs(cpu);
    wb_ea(cpu, tmp);
}

H6280_INLINE void wr_abx(h6280_t *cpu, u8 tmp)
{
    ea_abx(cpu);
    wb_ea(cpu, tmp);
}

H6280_INLINE void wr_aby(h6280_t *cpu, u8 tmp)
{
    ea_aby(cpu);
    wb_ea(cpu, tmp);
}

H6280_INLINE void wr_zpi(h6280_t *cpu, u8 tmp)
{
    ea_zpi(cpu);
    wb_ea(cpu, tmp);
}

H6280_INLINE void wr_idx(h6280_t *cpu, u8 tmp)
{
    ea_idx(cpu);
    wb_ea(cpu, tmp);
}

H6280_INLINE void wr_idy(h6280_t *cpu, u8 tmp)
{
    ea_idy(cpu);
    wb_ea(cpu, tmp);
}

/* ---------------------------------------------------------------------------
 * Instructions
 * ------------------------------------------------------------------------ */

/* ADC Add with carry; with T set, the operation is on the zero page byte at
 * X instead of A (3 more cycles) */
static void H6280_HOT(tadc)(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    int tflagtemp = rd_tfl(cpu);
    if (cpu->p & fD)
    {
        int c = (cpu->p & fC);
        int lo = (tflagtemp & 0x0f) + (tmp & 0x0f) + c;
        int hi = (tflagtemp & 0xf0) + (tmp & 0xf0);
        cpu->p &= (u8)~fC;
        if (lo > 0x09)
        {
            hi += 0x10;
            lo += 0x06;
        }
        if (hi > 0x90)
            hi += 0x60;
        if (hi & 0xff00)
            cpu->p |= fC;
        tflagtemp = (lo & 0x0f) + (hi & 0xf0);
        h6280_cycles(cpu, 1);
    }
    else
    {
        int c = (cpu->p & fC);
        int sum = tflagtemp + tmp + c;
        cpu->p &= (u8)~(fV | fC);
        if (~(tflagtemp ^ tmp) & (tflagtemp ^ sum) & fN)
            cpu->p |= fV;
        if (sum & 0xff00)
            cpu->p |= fC;
        tflagtemp = (u8)sum;
    }
    set_nz(cpu, (u8)tflagtemp);
    wb_eaz(cpu, (u8)tflagtemp);
    h6280_cycles(cpu, 3);
}

H6280_NOINLINE void H6280_HOT(adc)(h6280_t *cpu, u8 tmp)
{
    if (cpu->p & fT)
        tadc(cpu, tmp);
    else
    {
        if (cpu->p & fD)
        {
            int c = (cpu->p & fC);
            int lo = (cpu->a & 0x0f) + (tmp & 0x0f) + c;
            int hi = (cpu->a & 0xf0) + (tmp & 0xf0);
            cpu->p &= (u8)~fC;
            if (lo > 0x09)
            {
                hi += 0x10;
                lo += 0x06;
            }
            if (hi > 0x90)
                hi += 0x60;
            if (hi & 0xff00)
                cpu->p |= fC;
            cpu->a = (u8)((lo & 0x0f) + (hi & 0xf0));
            h6280_cycles(cpu, 1);
        }
        else
        {
            int c = (cpu->p & fC);
            int sum = cpu->a + tmp + c;
            cpu->p &= (u8)~(fV | fC);
            if (~(cpu->a ^ tmp) & (cpu->a ^ sum) & fN)
                cpu->p |= fV;
            if (sum & 0xff00)
                cpu->p |= fC;
            cpu->a = (u8)sum;
        }
        set_nz(cpu, cpu->a);
    }
}

/* AND Logical and */
static void tand(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    u8 tflagtemp = rd_tfl(cpu);
    tflagtemp = (u8)(tflagtemp & tmp);
    wb_eaz(cpu, tflagtemp);
    set_nz(cpu, tflagtemp);
    h6280_cycles(cpu, 3);
}

H6280_INLINE void and_a(h6280_t *cpu, u8 tmp)
{
    if (cpu->p & fT)
        tand(cpu, tmp);
    else
    {
        cpu->a = (u8)(cpu->a & tmp);
        set_nz(cpu, cpu->a);
    }
}

/* ASL Arithmetic shift left */
H6280_INLINE u8 asl(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p = (u8)((cpu->p & ~fC) | ((tmp >> 7) & fC));
    tmp = (u8)(tmp << 1);
    set_nz(cpu, tmp);
    return tmp;
}

/* BBR Branch if bit is reset */
H6280_INLINE void bbr(h6280_t *cpu, int bit, u8 tmp)
{
    bra(cpu, !(tmp & (1 << bit)));
}

/* BBS Branch if bit is set */
H6280_INLINE void bbs(h6280_t *cpu, int bit, u8 tmp)
{
    bra(cpu, tmp & (1 << bit));
}

H6280_INLINE void bcc(h6280_t *cpu) { bra(cpu, !(cpu->p & fC)); }
H6280_INLINE void bcs(h6280_t *cpu) { bra(cpu, cpu->p & fC); }
H6280_INLINE void beq(h6280_t *cpu) { bra(cpu, cpu->p & fZ); }
H6280_INLINE void bmi(h6280_t *cpu) { bra(cpu, cpu->p & fN); }
H6280_INLINE void bne(h6280_t *cpu) { bra(cpu, !(cpu->p & fZ)); }
H6280_INLINE void bpl(h6280_t *cpu) { bra(cpu, !(cpu->p & fN)); }
H6280_INLINE void bvc(h6280_t *cpu) { bra(cpu, !(cpu->p & fV)); }
H6280_INLINE void bvs(h6280_t *cpu) { bra(cpu, cpu->p & fV); }

/* BIT Bit test */
H6280_INLINE void bit(h6280_t *cpu, u8 tmp)
{
    cpu->p = (u8)((cpu->p & ~(fN | fV | fT | fZ)) | ((tmp & 0x80) ? fN : 0) | ((tmp & 0x40) ? fV : 0) |
                  ((tmp & cpu->a) ? 0 : fZ));
}

/* BRK Break
 * increment PC, push PC hi, PC lo, flags (with B bit set),
 * set I flag, reset D flag and jump via IRQ vector
 * (MAME also logs "BRK %04x") */
static void brk(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->pc++;
    push(cpu, PCH);
    push(cpu, PCL);
    push(cpu, cpu->p);
    cpu->p = (u8)((cpu->p & ~fD) | fI);
    PCL_SET(program_read8(cpu, H6280_IRQ2_VEC));
    PCH_SET(program_read8(cpu, H6280_IRQ2_VEC + 1));
}

/* BSR Branch to subroutine */
H6280_INLINE void bsr(h6280_t *cpu)
{
    push(cpu, PCH);
    push(cpu, PCL);
    h6280_cycles(cpu, 4); /* 4 cycles here, 4 in BRA */
    bra(cpu, 1);
}

H6280_INLINE void cla(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->a = 0;
}

H6280_INLINE void clc(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->p &= (u8)~fC;
}

H6280_INLINE void cld(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->p &= (u8)~fD;
}

H6280_INLINE void cli(h6280_t *cpu)
{
    clear_t(cpu);
    if (cpu->p & fI)
    {
        cpu->p &= (u8)~fI;
        check_irq_lines(cpu);
    }
}

H6280_INLINE void clv(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->p &= (u8)~fV;
}

H6280_INLINE void clx(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->x = 0;
}

H6280_INLINE void cly(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->y = 0;
}

H6280_INLINE void cmp(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p &= (u8)~fC;
    if (cpu->a >= tmp)
        cpu->p |= fC;
    set_nz(cpu, (u8)(cpu->a - tmp));
}

H6280_INLINE void cpx(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p &= (u8)~fC;
    if (cpu->x >= tmp)
        cpu->p |= fC;
    set_nz(cpu, (u8)(cpu->x - tmp));
}

H6280_INLINE void cpy(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p &= (u8)~fC;
    if (cpu->y >= tmp)
        cpu->p |= fC;
    set_nz(cpu, (u8)(cpu->y - tmp));
}

H6280_INLINE u8 dec(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    tmp = (u8)(tmp - 1);
    set_nz(cpu, tmp);
    return tmp;
}

H6280_INLINE void dex(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->x = (u8)(cpu->x - 1);
    set_nz(cpu, cpu->x);
}

H6280_INLINE void dey(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->y = (u8)(cpu->y - 1);
    set_nz(cpu, cpu->y);
}

/* EOR Logical exclusive or */
static void teor(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    u8 tflagtemp = rd_tfl(cpu);
    tflagtemp = (u8)(tflagtemp ^ tmp);
    wb_eaz(cpu, tflagtemp);
    set_nz(cpu, tflagtemp);
    h6280_cycles(cpu, 3);
}

H6280_INLINE void eor(h6280_t *cpu, u8 tmp)
{
    if (cpu->p & fT)
        teor(cpu, tmp);
    else
    {
        cpu->a = (u8)(cpu->a ^ tmp);
        set_nz(cpu, cpu->a);
    }
}

H6280_INLINE u8 inc(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    tmp = (u8)(tmp + 1);
    set_nz(cpu, tmp);
    return tmp;
}

H6280_INLINE void inx(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->x = (u8)(cpu->x + 1);
    set_nz(cpu, cpu->x);
}

H6280_INLINE void iny(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->y = (u8)(cpu->y + 1);
    set_nz(cpu, cpu->y);
}

H6280_INLINE void jmp(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->pc = cpu->ea;
}

/* JSR Jump to subroutine
 * decrement PC (sic!) push PC hi, push PC lo and set
 * PC to the effective address */
H6280_INLINE void jsr(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->pc--;
    push(cpu, PCH);
    push(cpu, PCL);
    cpu->pc = cpu->ea;
}

H6280_INLINE void lda(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->a = tmp;
    set_nz(cpu, cpu->a);
}

H6280_INLINE void ldx(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->x = tmp;
    set_nz(cpu, cpu->x);
}

H6280_INLINE void ldy(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->y = tmp;
    set_nz(cpu, cpu->y);
}

/* LSR Logic shift right
 * 0 -> [7][6][5][4][3][2][1][0] -> C */
H6280_INLINE u8 lsr(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p = (u8)((cpu->p & ~fC) | (tmp & fC));
    tmp = (u8)(tmp >> 1);
    set_nz(cpu, tmp);
    return tmp;
}

H6280_INLINE void nop(h6280_t *cpu)
{
    clear_t(cpu);
}

/* ORA Logical inclusive or */
static void tora(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    u8 tflagtemp = rd_tfl(cpu);
    tflagtemp = (u8)(tflagtemp | tmp);
    wb_eaz(cpu, tflagtemp);
    set_nz(cpu, tflagtemp);
    h6280_cycles(cpu, 3);
}

H6280_INLINE void ora(h6280_t *cpu, u8 tmp)
{
    if (cpu->p & fT)
        tora(cpu, tmp);
    else
    {
        cpu->a = (u8)(cpu->a | tmp);
        set_nz(cpu, cpu->a);
    }
}

H6280_INLINE void pha(h6280_t *cpu)
{
    clear_t(cpu);
    push(cpu, cpu->a);
}

H6280_INLINE void php(h6280_t *cpu)
{
    clear_t(cpu);
    compose_p(cpu, 0, 0);
    push(cpu, cpu->p);
}

H6280_INLINE void phx(h6280_t *cpu)
{
    clear_t(cpu);
    push(cpu, cpu->x);
}

H6280_INLINE void phy(h6280_t *cpu)
{
    clear_t(cpu);
    push(cpu, cpu->y);
}

H6280_INLINE void pla(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->a = pull(cpu);
    set_nz(cpu, cpu->a);
}

/* PLP: T comes from the stack like the other flags */
H6280_INLINE void plp(h6280_t *cpu)
{
    cpu->p = pull(cpu);
    cpu->p |= fB;
    check_irq_lines(cpu);
}

H6280_INLINE void plx(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->x = pull(cpu);
    set_nz(cpu, cpu->x);
}

H6280_INLINE void ply(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->y = pull(cpu);
    set_nz(cpu, cpu->y);
}

H6280_INLINE u8 rmb(h6280_t *cpu, int bit, u8 tmp)
{
    clear_t(cpu);
    tmp = (u8)(tmp & ~(1 << bit));
    return tmp;
}

/* ROL Rotate left
 * new C <- [7][6][5][4][3][2][1][0] <- C */
H6280_INLINE u8 rol(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    int tmp9 = (tmp << 1) | (cpu->p & fC);
    cpu->p = (u8)((cpu->p & ~fC) | ((tmp9 >> 8) & fC));
    tmp = (u8)tmp9;
    set_nz(cpu, tmp);
    return tmp;
}

/* ROR Rotate right
 * C -> [7][6][5][4][3][2][1][0] -> new C */
H6280_INLINE u8 ror(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    int tmp9 = tmp | (cpu->p & fC) << 8;
    cpu->p = (u8)((cpu->p & ~fC) | (tmp & fC));
    tmp = (u8)(tmp9 >> 1);
    set_nz(cpu, tmp);
    return tmp;
}

/* RTI Return from interrupt
 * pull flags, pull PC lo, pull PC hi and increment PC */
H6280_INLINE void rti(h6280_t *cpu)
{
    cpu->p = pull(cpu);
    cpu->p |= fB;
    PCL_SET(pull(cpu));
    PCH_SET(pull(cpu));
    check_irq_lines(cpu);
}

/* RTS Return from subroutine
 * pull PC lo, PC hi and increment PC */
H6280_INLINE void rts(h6280_t *cpu)
{
    clear_t(cpu);
    PCL_SET(pull(cpu));
    PCH_SET(pull(cpu));
    cpu->pc++;
}

H6280_INLINE void sax(h6280_t *cpu)
{
    clear_t(cpu);
    u8 tmp = cpu->x;
    cpu->x = cpu->a;
    cpu->a = tmp;
}

H6280_INLINE void say(h6280_t *cpu)
{
    clear_t(cpu);
    u8 tmp = cpu->y;
    cpu->y = cpu->a;
    cpu->a = tmp;
}

/* SBC Subtract with carry */
static void H6280_HOT(tsbc)(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    int tflagtemp = rd_tfl(cpu);
    if (cpu->p & fD)
    {
        int c = (cpu->p & fC) ^ fC;
        int sum = tflagtemp - tmp - c;
        int lo = (tflagtemp & 0x0f) - (tmp & 0x0f) - c;
        int hi = (tflagtemp & 0xf0) - (tmp & 0xf0);
        cpu->p &= (u8)~fC;
        if (lo & 0xf0)
            lo -= 6;
        if (lo & 0x80)
            hi -= 0x10;
        if (hi & 0x0f00)
            hi -= 0x60;
        if ((sum & 0xff00) == 0)
            cpu->p |= fC;
        tflagtemp = (lo & 0x0f) + (hi & 0xf0);
        h6280_cycles(cpu, 1);
    }
    else
    {
        int c = (cpu->p & fC) ^ fC;
        int sum = tflagtemp - tmp - c;
        cpu->p &= (u8)~(fV | fC);
        if ((tflagtemp ^ tmp) & (tflagtemp ^ sum) & fN)
            cpu->p |= fV;
        if ((sum & 0xff00) == 0)
            cpu->p |= fC;
        tflagtemp = (u8)sum;
    }
    set_nz(cpu, (u8)tflagtemp);
    wb_eaz(cpu, (u8)tflagtemp);
    h6280_cycles(cpu, 3);
}

H6280_NOINLINE void H6280_HOT(sbc)(h6280_t *cpu, u8 tmp)
{
    if (cpu->p & fT)
        tsbc(cpu, tmp);
    else
    {
        if (cpu->p & fD)
        {
            int c = (cpu->p & fC) ^ fC;
            int sum = cpu->a - tmp - c;
            int lo = (cpu->a & 0x0f) - (tmp & 0x0f) - c;
            int hi = (cpu->a & 0xf0) - (tmp & 0xf0);
            cpu->p &= (u8)~fC;
            if (lo & 0xf0)
                lo -= 6;
            if (lo & 0x80)
                hi -= 0x10;
            if (hi & 0x0f00)
                hi -= 0x60;
            if ((sum & 0xff00) == 0)
                cpu->p |= fC;
            cpu->a = (u8)((lo & 0x0f) + (hi & 0xf0));
            h6280_cycles(cpu, 1);
        }
        else
        {
            int c = (cpu->p & fC) ^ fC;
            int sum = cpu->a - tmp - c;
            cpu->p &= (u8)~(fV | fC);
            if ((cpu->a ^ tmp) & (cpu->a ^ sum) & fN)
                cpu->p |= fV;
            if ((sum & 0xff00) == 0)
                cpu->p |= fC;
            cpu->a = (u8)sum;
        }
        set_nz(cpu, cpu->a);
    }
}

H6280_INLINE void sec(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->p |= fC;
}

H6280_INLINE void sed(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->p |= fD;
}

/* SEI: no check_irq_lines() (MAME) */
H6280_INLINE void sei(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->p |= fI;
}

/* SET Set t flag */
H6280_INLINE void set(h6280_t *cpu)
{
    cpu->p |= fT;
}

H6280_INLINE u8 smb(h6280_t *cpu, int bit, u8 tmp)
{
    clear_t(cpu);
    tmp = (u8)(tmp | (1 << bit));
    return tmp;
}

/* ST0/ST1/ST2 Store at hardware address 0/2/3 (MAME's I/O space) */
H6280_INLINE void st_n(h6280_t *cpu, int offset, u8 tmp)
{
    clear_t(cpu);
    if (cpu->io_w)
        cpu->io_w(cpu->user, offset, tmp);
}
#define st0(cpu, tmp) st_n(cpu, 0, tmp)
#define st1(cpu, tmp) st_n(cpu, 2, tmp)
#define st2(cpu, tmp) st_n(cpu, 3, tmp)

H6280_INLINE u8 sta(h6280_t *cpu)
{
    clear_t(cpu);
    return cpu->a;
}

H6280_INLINE u8 stx(h6280_t *cpu)
{
    clear_t(cpu);
    return cpu->x;
}

H6280_INLINE u8 sty(h6280_t *cpu)
{
    clear_t(cpu);
    return cpu->y;
}

H6280_INLINE u8 stz(h6280_t *cpu)
{
    clear_t(cpu);
    return 0;
}

H6280_INLINE void sxy(h6280_t *cpu)
{
    clear_t(cpu);
    u8 tmp = cpu->x;
    cpu->x = cpu->y;
    cpu->y = tmp;
}

/* Block transfers: source, destination and length follow the opcode. A
 * length of 0 means 65536. All the cycles (6 per byte + 17) are charged
 * before the first byte moves; the VDC/VCE penalty is charged per access. */

/* TAI Transfer Alternate Increment */
static void H6280_HOT(tai)(h6280_t *cpu)
{
    clear_t(cpu);
    int from = program_read16(cpu, cpu->pc);
    int to = program_read16(cpu, cpu->pc + 2u);
    int length = program_read16(cpu, cpu->pc + 4u);
    cpu->pc += 6;
    int alternate = 0;
    if (!length)
        length = 0x10000;
    h6280_cycles(cpu, ((6 * length) + 17));
    while ((length--) != 0)
    {
        program_write8(cpu, (u32)to, program_read8(cpu, (u32)(from + alternate)));
        to++;
        alternate ^= 1;
    }
}

/* TAM Transfer accumulator to memory mapper register(s) */
H6280_INLINE void tam(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    for (int i = 0; i < 8; i++)
        if (tmp & (1 << i))
            cpu->mmr[i] = cpu->a;
}

H6280_INLINE void tax(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->x = cpu->a;
    set_nz(cpu, cpu->x);
}

H6280_INLINE void tay(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->y = cpu->a;
    set_nz(cpu, cpu->y);
}

/* TDD Transfer Decrement Decrement */
static void tdd(h6280_t *cpu)
{
    clear_t(cpu);
    int from = program_read16(cpu, cpu->pc);
    int to = program_read16(cpu, cpu->pc + 2u);
    int length = program_read16(cpu, cpu->pc + 4u);
    cpu->pc += 6;
    if (!length)
        length = 0x10000;
    h6280_cycles(cpu, ((6 * length) + 17));
    while ((length--) != 0)
    {
        program_write8(cpu, (u32)to, program_read8(cpu, (u32)from));
        to--;
        from--;
    }
}

/* TIA Transfer Increment Alternate */
static void tia(h6280_t *cpu)
{
    clear_t(cpu);
    int from = program_read16(cpu, cpu->pc);
    int to = program_read16(cpu, cpu->pc + 2u);
    int length = program_read16(cpu, cpu->pc + 4u);
    cpu->pc += 6;
    int alternate = 0;
    if (!length)
        length = 0x10000;
    h6280_cycles(cpu, ((6 * length) + 17));
    while ((length--) != 0)
    {
        program_write8(cpu, (u32)(to + alternate), program_read8(cpu, (u32)from));
        from++;
        alternate ^= 1;
    }
}

/* TII Transfer Increment Increment */
static void tii(h6280_t *cpu)
{
    clear_t(cpu);
    int from = program_read16(cpu, cpu->pc);
    int to = program_read16(cpu, cpu->pc + 2u);
    int length = program_read16(cpu, cpu->pc + 4u);
    cpu->pc += 6;
    if (!length)
        length = 0x10000;
    h6280_cycles(cpu, ((6 * length) + 17));
    while ((length--) != 0)
    {
        program_write8(cpu, (u32)to, program_read8(cpu, (u32)from));
        to++;
        from++;
    }
}

/* TIN Transfer block, source increments every loop */
static void tin(h6280_t *cpu)
{
    clear_t(cpu);
    int from = program_read16(cpu, cpu->pc);
    int to = program_read16(cpu, cpu->pc + 2u);
    int length = program_read16(cpu, cpu->pc + 4u);
    cpu->pc += 6;
    if (!length)
        length = 0x10000;
    h6280_cycles(cpu, ((6 * length) + 17));
    while ((length--) != 0)
    {
        program_write8(cpu, (u32)to, program_read8(cpu, (u32)from));
        from++;
    }
}

/* TMA Transfer memory mapper register(s) to accumulator
 * the highest bit set in tmp is the one that counts */
H6280_INLINE void tma(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    for (int i = 0; i < 8; i++)
        if (tmp & (1 << i))
            cpu->a = cpu->mmr[i];
}

/* TRB Test and reset bits */
H6280_INLINE u8 trb(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p = (u8)((cpu->p & ~(fN | fV | fT | fZ)) | ((tmp & 0x80) ? fN : 0) | ((tmp & 0x40) ? fV : 0) |
                  ((tmp & ~cpu->a) ? 0 : fZ));
    tmp = (u8)(tmp & ~cpu->a);
    return tmp;
}

/* TSB Test and set bits */
H6280_INLINE u8 tsb(h6280_t *cpu, u8 tmp)
{
    clear_t(cpu);
    cpu->p = (u8)((cpu->p & ~(fN | fV | fT | fZ)) | ((tmp & 0x80) ? fN : 0) | ((tmp & 0x40) ? fV : 0) |
                  ((tmp | cpu->a) ? 0 : fZ));
    tmp = (u8)(tmp | cpu->a);
    return tmp;
}

H6280_INLINE void tsx(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->x = cpu->s;
    set_nz(cpu, cpu->x);
}

H6280_INLINE void tst(h6280_t *cpu, u8 imm, u8 tmp)
{
    cpu->p = (u8)((cpu->p & ~(fN | fV | fT | fZ)) | ((tmp & 0x80) ? fN : 0) | ((tmp & 0x40) ? fV : 0) |
                  ((tmp & imm) ? 0 : fZ));
}

H6280_INLINE void txa(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->a = cpu->x;
    set_nz(cpu, cpu->a);
}

/* TXS Transfer index X to stack LSB
 * no flags changed (sic!) */
H6280_INLINE void txs(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->s = cpu->x;
}

H6280_INLINE void tya(h6280_t *cpu)
{
    clear_t(cpu);
    cpu->a = cpu->y;
    set_nz(cpu, cpu->a);
}

/* CSH/CSL: set the CPU in high/low speed mode; T is left alone (MAME) */
H6280_INLINE void csh(h6280_t *cpu)
{
    cpu->clocks_per_cycle = 1;
}

H6280_INLINE void csl(h6280_t *cpu)
{
    cpu->clocks_per_cycle = 4;
}

/* ---------------------------------------------------------------------------
 * The opcodes, in MAME's order; the comments are MAME's (op cycles opc)
 * ------------------------------------------------------------------------ */

/* pico-robocop2: the opcodes split in two, so that the ones RoboCop 2's sound
 * program runs (107 of them, from the host harness's --subprofile over
 * attract and play) are in SRAM on the board (H6280_HOT), the rest in flash.
 * The sound CPU runs on core1, and from flash its code would evict from the
 * XIP cache the PSRAM data core0 draws from. */
H6280_NOINLINE void execute_op_cold(h6280_t *cpu, u8 op)
{
    switch (op)
    {
    case 0x00: h6280_cycles(cpu, 8); brk(cpu); break; /* 8 BRK */
    case 0x50: bvc(cpu); break; /* 2/4 BVC  REL */
    case 0x70: bvs(cpu); break; /* 2/4 BVS  REL */
    case 0x01: h6280_cycles(cpu, 7); ora(cpu, rd_idx(cpu)); break; /* 7 ORA  IDX */
    case 0x21: h6280_cycles(cpu, 7); and_a(cpu, rd_idx(cpu)); break; /* 7 AND  IDX */
    case 0x41: h6280_cycles(cpu, 7); eor(cpu, rd_idx(cpu)); break; /* 7 EOR  IDX */
    case 0x61: h6280_cycles(cpu, 7); adc(cpu, rd_idx(cpu)); break; /* 7 ADC  IDX */
    case 0x81: h6280_cycles(cpu, 7); wr_idx(cpu, sta(cpu)); break; /* 7 STA  IDX */
    case 0xa1: h6280_cycles(cpu, 7); lda(cpu, rd_idx(cpu)); break; /* 7 LDA  IDX */
    case 0xc1: h6280_cycles(cpu, 7); cmp(cpu, rd_idx(cpu)); break; /* 7 CMP  IDX */
    case 0xe1: h6280_cycles(cpu, 7); sbc(cpu, rd_idx(cpu)); break; /* 7 SBC  IDX */
    case 0x11: h6280_cycles(cpu, 7); ora(cpu, rd_idy(cpu)); break; /* 7 ORA  IDY */
    case 0x31: h6280_cycles(cpu, 7); and_a(cpu, rd_idy(cpu)); break; /* 7 AND  IDY */
    case 0x51: h6280_cycles(cpu, 7); eor(cpu, rd_idy(cpu)); break; /* 7 EOR  IDY */
    case 0x71: h6280_cycles(cpu, 7); adc(cpu, rd_idy(cpu)); break; /* 7 ADC  AZP */
    case 0xd1: h6280_cycles(cpu, 7); cmp(cpu, rd_idy(cpu)); break; /* 7 CMP  IDY */
    case 0xf1: h6280_cycles(cpu, 7); sbc(cpu, rd_idy(cpu)); break; /* 7 SBC  IDY */
    case 0x02: h6280_cycles(cpu, 3); sxy(cpu); break; /* 3 SXY */
    case 0x42: h6280_cycles(cpu, 3); say(cpu); break; /* 3 SAY */
    case 0xe2: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x12: h6280_cycles(cpu, 7); ora(cpu, rd_zpi(cpu)); break; /* 7 ORA  ZPI */
    case 0x32: h6280_cycles(cpu, 7); and_a(cpu, rd_zpi(cpu)); break; /* 7 AND  ZPI */
    case 0x52: h6280_cycles(cpu, 7); eor(cpu, rd_zpi(cpu)); break; /* 7 EOR  ZPI */
    case 0x72: h6280_cycles(cpu, 7); adc(cpu, rd_zpi(cpu)); break; /* 7 ADC  ZPI */
    case 0x92: h6280_cycles(cpu, 7); wr_zpi(cpu, sta(cpu)); break; /* 7 STA  ZPI */
    case 0xb2: h6280_cycles(cpu, 7); lda(cpu, rd_zpi(cpu)); break; /* 7 LDA  ZPI */
    case 0xd2: h6280_cycles(cpu, 7); cmp(cpu, rd_zpi(cpu)); break; /* 7 CMP  ZPI */
    case 0xf2: h6280_cycles(cpu, 7); sbc(cpu, rd_zpi(cpu)); break; /* 7 SBC  ZPI */
    case 0x03: h6280_cycles(cpu, 5); st0(cpu, rd_imm(cpu)); break; /* 4 + 1 penalty cycle ST0  IMM */
    case 0x23: h6280_cycles(cpu, 5); st2(cpu, rd_imm(cpu)); break; /* 4 + 1 penalty cycle ST2  IMM */
    case 0x63: h6280_cycles(cpu, 4); nop(cpu); break; /* 2 NOP */
    case 0x83: h6280_cycles(cpu, 7); { u8 imm = rd_imm(cpu); tst(cpu, imm, rd_zpg(cpu)); } break; /* 7 TST  IMM,ZPG */
    case 0xa3: h6280_cycles(cpu, 7); { u8 imm = rd_imm(cpu); tst(cpu, imm, rd_zpx(cpu)); } break; /* 7 TST  IMM,ZPX */
    case 0xc3: tdd(cpu); break; /* 6*l+17 TDD  XFER */
    case 0xe3: tia(cpu); break; /* 6*l+17 TIA  XFER */
    case 0x13: h6280_cycles(cpu, 5); st1(cpu, rd_imm(cpu)); break; /* 4 + 1 penalty cycle ST1 */
    case 0x33: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x73: tii(cpu); break; /* 6*l+17 TII  XFER */
    case 0x93: h6280_cycles(cpu, 8); { u8 imm = rd_imm(cpu); tst(cpu, imm, rd_abs(cpu)); } break; /* 8 TST  IMM,ABS */
    case 0xd3: tin(cpu); break; /* 6*l+17 TIN  XFER */
    case 0x04: h6280_cycles(cpu, 6); wb_eaz(cpu, tsb(cpu, rd_zpg(cpu))); break; /* 6 TSB  ZPG */
    case 0x24: h6280_cycles(cpu, 4); bit(cpu, rd_zpg(cpu)); break; /* 4 BIT  ZPG */
    case 0xc4: h6280_cycles(cpu, 4); cpy(cpu, rd_zpg(cpu)); break; /* 4 CPY  ZPG */
    case 0xe4: h6280_cycles(cpu, 4); cpx(cpu, rd_zpg(cpu)); break; /* 4 CPX  ZPG */
    case 0x14: h6280_cycles(cpu, 6); wb_eaz(cpu, trb(cpu, rd_zpg(cpu))); break; /* 6 TRB  ZPG */
    case 0x34: h6280_cycles(cpu, 4); bit(cpu, rd_zpx(cpu)); break; /* 4 BIT  ZPX */
    case 0x54: h6280_cycles(cpu, 3); csl(cpu); break; /* 3 CSL */
    case 0xf4: h6280_cycles(cpu, 2); set(cpu); break; /* 2 SET */
    case 0x45: h6280_cycles(cpu, 4); eor(cpu, rd_zpg(cpu)); break; /* 4 EOR  ZPG */
    case 0x15: h6280_cycles(cpu, 4); ora(cpu, rd_zpx(cpu)); break; /* 4 ORA  ZPX */
    case 0x35: h6280_cycles(cpu, 4); and_a(cpu, rd_zpx(cpu)); break; /* 4 AND  ZPX */
    case 0x55: h6280_cycles(cpu, 4); eor(cpu, rd_zpx(cpu)); break; /* 4 EOR  ZPX */
    case 0x75: h6280_cycles(cpu, 4); adc(cpu, rd_zpx(cpu)); break; /* 4 ADC  ZPX */
    case 0x16: h6280_cycles(cpu, 6); wb_eaz(cpu, asl(cpu, rd_zpx(cpu))); break; /* 6 ASL  ZPX */
    case 0x36: h6280_cycles(cpu, 6); wb_eaz(cpu, rol(cpu, rd_zpx(cpu))); break; /* 6 ROL  ZPX */
    case 0x56: h6280_cycles(cpu, 6); wb_eaz(cpu, lsr(cpu, rd_zpx(cpu))); break; /* 6 LSR  ZPX */
    case 0x76: h6280_cycles(cpu, 6); wb_eaz(cpu, ror(cpu, rd_zpx(cpu))); break; /* 6 ROR  ZPX */
    case 0x96: h6280_cycles(cpu, 4); wr_zpy(cpu, stx(cpu)); break; /* 4 STX  ZPY */
    case 0xb6: h6280_cycles(cpu, 4); ldx(cpu, rd_zpy(cpu)); break; /* 4 LDX  ZPY */
    case 0xd6: h6280_cycles(cpu, 6); wb_eaz(cpu, dec(cpu, rd_zpx(cpu))); break; /* 6 DEC  ZPX */
    case 0x07: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 0, rd_zpg(cpu))); break; /* 7 RMB0 ZPG */
    case 0x27: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 2, rd_zpg(cpu))); break; /* 7 RMB2 ZPG */
    case 0x47: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 4, rd_zpg(cpu))); break; /* 7 RMB4 ZPG */
    case 0x67: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 6, rd_zpg(cpu))); break; /* 7 RMB6 ZPG */
    case 0x87: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 0, rd_zpg(cpu))); break; /* 7 SMB0 ZPG */
    case 0xa7: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 2, rd_zpg(cpu))); break; /* 7 SMB2 ZPG */
    case 0xc7: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 4, rd_zpg(cpu))); break; /* 7 SMB4 ZPG */
    case 0xe7: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 6, rd_zpg(cpu))); break; /* 7 SMB6 ZPG */
    case 0x17: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 1, rd_zpg(cpu))); break; /* 7 RMB1 ZPG */
    case 0x37: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 3, rd_zpg(cpu))); break; /* 7 RMB3 ZPG */
    case 0x57: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 5, rd_zpg(cpu))); break; /* 7 RMB5 ZPG */
    case 0x77: h6280_cycles(cpu, 7); wb_eaz(cpu, rmb(cpu, 7, rd_zpg(cpu))); break; /* 7 RMB7 ZPG */
    case 0x97: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 1, rd_zpg(cpu))); break; /* 7 SMB1 ZPG */
    case 0xb7: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 3, rd_zpg(cpu))); break; /* 7 SMB3 ZPG */
    case 0xd7: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 5, rd_zpg(cpu))); break; /* 7 SMB5 ZPG */
    case 0xf7: h6280_cycles(cpu, 7); wb_eaz(cpu, smb(cpu, 7, rd_zpg(cpu))); break; /* 7 SMB7 ZPG */
    case 0xb8: h6280_cycles(cpu, 2); clv(cpu); break; /* 2 CLV */
    case 0x89: h6280_cycles(cpu, 2); bit(cpu, rd_imm(cpu)); break; /* 2 BIT  IMM */
    case 0x19: h6280_cycles(cpu, 5); ora(cpu, rd_aby(cpu)); break; /* 5 ORA  ABY */
    case 0x39: h6280_cycles(cpu, 5); and_a(cpu, rd_aby(cpu)); break; /* 5 AND  ABY */
    case 0x59: h6280_cycles(cpu, 5); eor(cpu, rd_aby(cpu)); break; /* 5 EOR  ABY */
    case 0x79: h6280_cycles(cpu, 5); adc(cpu, rd_aby(cpu)); break; /* 5 ADC  ABY */
    case 0xd9: h6280_cycles(cpu, 5); cmp(cpu, rd_aby(cpu)); break; /* 5 CMP  ABY */
    case 0xf9: h6280_cycles(cpu, 5); sbc(cpu, rd_aby(cpu)); break; /* 5 SBC  ABY */
    case 0x2a: h6280_cycles(cpu, 2); cpu->a = rol(cpu, cpu->a); break; /* 2 ROL  A */
    case 0xba: h6280_cycles(cpu, 2); tsx(cpu); break; /* 2 TSX */
    case 0x0b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x2b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x4b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x6b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x8b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xab: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xcb: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xeb: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x1b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x3b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x5b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x7b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x9b: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xbb: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xdb: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xfb: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x0c: h6280_cycles(cpu, 7); wb_ea(cpu, tsb(cpu, rd_abs(cpu))); break; /* 7 TSB  ABS */
    case 0x2c: h6280_cycles(cpu, 5); bit(cpu, rd_abs(cpu)); break; /* 5 BIT  ABS */
    case 0x8c: h6280_cycles(cpu, 5); wr_abs(cpu, sty(cpu)); break; /* 5 STY  ABS */
    case 0xac: h6280_cycles(cpu, 5); ldy(cpu, rd_abs(cpu)); break; /* 5 LDY  ABS */
    case 0xcc: h6280_cycles(cpu, 5); cpy(cpu, rd_abs(cpu)); break; /* 5 CPY  ABS */
    case 0xec: h6280_cycles(cpu, 5); cpx(cpu, rd_abs(cpu)); break; /* 5 CPX  ABS */
    case 0x1c: h6280_cycles(cpu, 7); wb_ea(cpu, trb(cpu, rd_abs(cpu))); break; /* 7 TRB  ABS */
    case 0x3c: h6280_cycles(cpu, 5); bit(cpu, rd_abx(cpu)); break; /* 5 BIT  ABX */
    case 0x5c: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x7c: h6280_cycles(cpu, 7); ea_iax(cpu); jmp(cpu); break; /* 7 JMP  IAX */
    case 0xdc: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0xfc: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x0d: h6280_cycles(cpu, 5); ora(cpu, rd_abs(cpu)); break; /* 5 ORA  ABS */
    case 0x2d: h6280_cycles(cpu, 5); and_a(cpu, rd_abs(cpu)); break; /* 5 AND  ABS */
    case 0x4d: h6280_cycles(cpu, 5); eor(cpu, rd_abs(cpu)); break; /* 5 EOR  ABS */
    case 0x6d: h6280_cycles(cpu, 5); adc(cpu, rd_abs(cpu)); break; /* 5 ADC  ABS */
    case 0xed: h6280_cycles(cpu, 5); sbc(cpu, rd_abs(cpu)); break; /* 5 SBC  ABS */
    case 0x5d: h6280_cycles(cpu, 5); eor(cpu, rd_abx(cpu)); break; /* 5 EOR  ABX */
    case 0x0e: h6280_cycles(cpu, 7); wb_ea(cpu, asl(cpu, rd_abs(cpu))); break; /* 7 ASL  ABS */
    case 0x2e: h6280_cycles(cpu, 7); wb_ea(cpu, rol(cpu, rd_abs(cpu))); break; /* 7 ROL  ABS */
    case 0x4e: h6280_cycles(cpu, 7); wb_ea(cpu, lsr(cpu, rd_abs(cpu))); break; /* 7 LSR  ABS */
    case 0x6e: h6280_cycles(cpu, 7); wb_ea(cpu, ror(cpu, rd_abs(cpu))); break; /* 7 ROR  ABS */
    case 0x8e: h6280_cycles(cpu, 5); wr_abs(cpu, stx(cpu)); break; /* 5 STX  ABS */
    case 0xae: h6280_cycles(cpu, 5); ldx(cpu, rd_abs(cpu)); break; /* 5 LDX  ABS */
    case 0xce: h6280_cycles(cpu, 7); wb_ea(cpu, dec(cpu, rd_abs(cpu))); break; /* 7 DEC  ABS */
    case 0xee: h6280_cycles(cpu, 7); wb_ea(cpu, inc(cpu, rd_abs(cpu))); break; /* 7 INC  ABS */
    case 0x1e: h6280_cycles(cpu, 7); wb_ea(cpu, asl(cpu, rd_abx(cpu))); break; /* 7 ASL  ABX */
    case 0x3e: h6280_cycles(cpu, 7); wb_ea(cpu, rol(cpu, rd_abx(cpu))); break; /* 7 ROL  ABX */
    case 0x5e: h6280_cycles(cpu, 7); wb_ea(cpu, lsr(cpu, rd_abx(cpu))); break; /* 7 LSR  ABX */
    case 0x7e: h6280_cycles(cpu, 7); wb_ea(cpu, ror(cpu, rd_abx(cpu))); break; /* 7 ROR  ABX */
    case 0xbe: h6280_cycles(cpu, 5); ldx(cpu, rd_aby(cpu)); break; /* 5 LDX  ABY */
    case 0x0f: h6280_cycles(cpu, 4); bbr(cpu, 0, rd_zpg(cpu)); break; /* 6/8 BBR0 ZPG,REL */
    case 0x2f: h6280_cycles(cpu, 4); bbr(cpu, 2, rd_zpg(cpu)); break; /* 6/8 BBR2 ZPG,REL */
    case 0x4f: h6280_cycles(cpu, 4); bbr(cpu, 4, rd_zpg(cpu)); break; /* 6/8 BBR4 ZPG,REL */
    case 0x6f: h6280_cycles(cpu, 4); bbr(cpu, 6, rd_zpg(cpu)); break; /* 6/8 BBR6 ZPG,REL */
    case 0x8f: h6280_cycles(cpu, 4); bbs(cpu, 0, rd_zpg(cpu)); break; /* 6/8 BBS0 ZPG,REL */
    case 0xaf: h6280_cycles(cpu, 4); bbs(cpu, 2, rd_zpg(cpu)); break; /* 6/8 BBS2 ZPG,REL */
    case 0xcf: h6280_cycles(cpu, 4); bbs(cpu, 4, rd_zpg(cpu)); break; /* 6/8 BBS4 ZPG,REL */
    case 0xef: h6280_cycles(cpu, 4); bbs(cpu, 6, rd_zpg(cpu)); break; /* 6/8 BBS6 ZPG,REL */
    case 0x1f: h6280_cycles(cpu, 4); bbr(cpu, 1, rd_zpg(cpu)); break; /* 6/8 BBR1 ZPG,REL */
    case 0x3f: h6280_cycles(cpu, 4); bbr(cpu, 3, rd_zpg(cpu)); break; /* 6/8 BBR3 ZPG,REL */
    case 0x5f: h6280_cycles(cpu, 4); bbr(cpu, 5, rd_zpg(cpu)); break; /* 6/8 BBR5 ZPG,REL */
    case 0x7f: h6280_cycles(cpu, 4); bbr(cpu, 7, rd_zpg(cpu)); break; /* 6/8 BBR7 ZPG,REL */
    case 0x9f: h6280_cycles(cpu, 4); bbs(cpu, 1, rd_zpg(cpu)); break; /* 6/8 BBS1 ZPG,REL */
    case 0xbf: h6280_cycles(cpu, 4); bbs(cpu, 3, rd_zpg(cpu)); break; /* 6/8 BBS3 ZPG,REL */
    case 0xdf: h6280_cycles(cpu, 4); bbs(cpu, 5, rd_zpg(cpu)); break; /* 6/8 BBS5 ZPG,REL */
    case 0xff: h6280_cycles(cpu, 4); bbs(cpu, 7, rd_zpg(cpu)); break; /* 6/8 BBS7 ZPG,REL */
    }
}

static void H6280_HOT(execute_op)(h6280_t *cpu, u8 op)
{
    switch (op)
    {
    case 0x20: h6280_cycles(cpu, 7); ea_abs(cpu); jsr(cpu); break; /* 7 JSR  ABS */
    case 0x40: h6280_cycles(cpu, 7); rti(cpu); break; /* 7 RTI */
    case 0x60: h6280_cycles(cpu, 7); rts(cpu); break; /* 7 RTS */
    case 0x80: bra(cpu, 1); break; /* 4 BRA  REL */
    case 0xa0: h6280_cycles(cpu, 2); ldy(cpu, rd_imm(cpu)); break; /* 2 LDY  IMM */
    case 0xc0: h6280_cycles(cpu, 2); cpy(cpu, rd_imm(cpu)); break; /* 2 CPY  IMM */
    case 0xe0: h6280_cycles(cpu, 2); cpx(cpu, rd_imm(cpu)); break; /* 2 CPX  IMM */
    case 0x10: bpl(cpu); break; /* 2/4 BPL  REL */
    case 0x30: bmi(cpu); break; /* 2/4 BMI  REL */
    case 0x90: bcc(cpu); break; /* 2/4 BCC  REL */
    case 0xb0: bcs(cpu); break; /* 2/4 BCS  REL */
    case 0xd0: bne(cpu); break; /* 2/4 BNE  REL */
    case 0xf0: beq(cpu); break; /* 2/4 BEQ  REL */
    case 0x91: h6280_cycles(cpu, 7); wr_idy(cpu, sta(cpu)); break; /* 7 STA  IDY */
    case 0xb1: h6280_cycles(cpu, 7); lda(cpu, rd_idy(cpu)); break; /* 7 LDA  IDY */
    case 0x22: h6280_cycles(cpu, 3); sax(cpu); break; /* 3 SAX */
    case 0x62: h6280_cycles(cpu, 2); cla(cpu); break; /* 2 CLA */
    case 0x82: h6280_cycles(cpu, 2); clx(cpu); break; /* 2 CLX */
    case 0xa2: h6280_cycles(cpu, 2); ldx(cpu, rd_imm(cpu)); break; /* 2 LDX  IMM */
    case 0xc2: h6280_cycles(cpu, 2); cly(cpu); break; /* 2 CLY */
    case 0x43: h6280_cycles(cpu, 4); tma(cpu, rd_imm(cpu)); break; /* 4 TMA */
    case 0x53: h6280_cycles(cpu, 5); tam(cpu, rd_imm(cpu)); break; /* 5 TAM  IMM */
    case 0xb3: h6280_cycles(cpu, 8); { u8 imm = rd_imm(cpu); tst(cpu, imm, rd_abx(cpu)); } break; /* 8 TST  IMM,ABX */
    case 0xf3: tai(cpu); break; /* 6*l+17 TAI  XFER */
    case 0x44: bsr(cpu); break; /* 8 BSR  REL */
    case 0x64: h6280_cycles(cpu, 4); wr_zpg(cpu, stz(cpu)); break; /* 4 STZ  ZPG */
    case 0x84: h6280_cycles(cpu, 4); wr_zpg(cpu, sty(cpu)); break; /* 4 STY  ZPG */
    case 0xa4: h6280_cycles(cpu, 4); ldy(cpu, rd_zpg(cpu)); break; /* 4 LDY  ZPG */
    case 0x74: h6280_cycles(cpu, 4); wr_zpx(cpu, stz(cpu)); break; /* 4 STZ  ZPX */
    case 0x94: h6280_cycles(cpu, 4); wr_zpx(cpu, sty(cpu)); break; /* 4 STY  ZPX */
    case 0xb4: h6280_cycles(cpu, 4); ldy(cpu, rd_zpx(cpu)); break; /* 4 LDY  ZPX */
    case 0xd4: h6280_cycles(cpu, 3); csh(cpu); break; /* 3 CSH */
    case 0x05: h6280_cycles(cpu, 4); ora(cpu, rd_zpg(cpu)); break; /* 4 ORA  ZPG */
    case 0x25: h6280_cycles(cpu, 4); and_a(cpu, rd_zpg(cpu)); break; /* 4 AND  ZPG */
    case 0x65: h6280_cycles(cpu, 4); adc(cpu, rd_zpg(cpu)); break; /* 4 ADC  ZPG */
    case 0x85: h6280_cycles(cpu, 4); wr_zpg(cpu, sta(cpu)); break; /* 4 STA  ZPG */
    case 0xa5: h6280_cycles(cpu, 4); lda(cpu, rd_zpg(cpu)); break; /* 4 LDA  ZPG */
    case 0xc5: h6280_cycles(cpu, 4); cmp(cpu, rd_zpg(cpu)); break; /* 4 CMP  ZPG */
    case 0xe5: h6280_cycles(cpu, 4); sbc(cpu, rd_zpg(cpu)); break; /* 4 SBC  ZPG */
    case 0x95: h6280_cycles(cpu, 4); wr_zpx(cpu, sta(cpu)); break; /* 4 STA  ZPX */
    case 0xb5: h6280_cycles(cpu, 4); lda(cpu, rd_zpx(cpu)); break; /* 4 LDA  ZPX */
    case 0xd5: h6280_cycles(cpu, 4); cmp(cpu, rd_zpx(cpu)); break; /* 4 CMP  ZPX */
    case 0xf5: h6280_cycles(cpu, 4); sbc(cpu, rd_zpx(cpu)); break; /* 4 SBC  ZPX */
    case 0x06: h6280_cycles(cpu, 6); wb_eaz(cpu, asl(cpu, rd_zpg(cpu))); break; /* 6 ASL  ZPG */
    case 0x26: h6280_cycles(cpu, 6); wb_eaz(cpu, rol(cpu, rd_zpg(cpu))); break; /* 6 ROL  ZPG */
    case 0x46: h6280_cycles(cpu, 6); wb_eaz(cpu, lsr(cpu, rd_zpg(cpu))); break; /* 6 LSR  ZPG */
    case 0x66: h6280_cycles(cpu, 6); wb_eaz(cpu, ror(cpu, rd_zpg(cpu))); break; /* 6 ROR  ZPG */
    case 0x86: h6280_cycles(cpu, 4); wr_zpg(cpu, stx(cpu)); break; /* 4 STX  ZPG */
    case 0xa6: h6280_cycles(cpu, 4); ldx(cpu, rd_zpg(cpu)); break; /* 4 LDX  ZPG */
    case 0xc6: h6280_cycles(cpu, 6); wb_eaz(cpu, dec(cpu, rd_zpg(cpu))); break; /* 6 DEC  ZPG */
    case 0xe6: h6280_cycles(cpu, 6); wb_eaz(cpu, inc(cpu, rd_zpg(cpu))); break; /* 6 INC  ZPG */
    case 0xf6: h6280_cycles(cpu, 6); wb_eaz(cpu, inc(cpu, rd_zpx(cpu))); break; /* 6 INC  ZPX */
    case 0x08: h6280_cycles(cpu, 3); php(cpu); break; /* 3 PHP */
    case 0x28: h6280_cycles(cpu, 4); plp(cpu); break; /* 4 PLP */
    case 0x48: h6280_cycles(cpu, 3); pha(cpu); break; /* 3 PHA */
    case 0x68: h6280_cycles(cpu, 4); pla(cpu); break; /* 4 PLA */
    case 0x88: h6280_cycles(cpu, 2); dey(cpu); break; /* 2 DEY */
    case 0xa8: h6280_cycles(cpu, 2); tay(cpu); break; /* 2 TAY */
    case 0xc8: h6280_cycles(cpu, 2); iny(cpu); break; /* 2 INY */
    case 0xe8: h6280_cycles(cpu, 2); inx(cpu); break; /* 2 INX */
    case 0x18: h6280_cycles(cpu, 2); clc(cpu); break; /* 2 CLC */
    case 0x38: h6280_cycles(cpu, 2); sec(cpu); break; /* 2 SEC */
    case 0x58: h6280_cycles(cpu, 2); cli(cpu); break; /* 2 CLI */
    case 0x78: h6280_cycles(cpu, 2); sei(cpu); break; /* 2 SEI */
    case 0x98: h6280_cycles(cpu, 2); tya(cpu); break; /* 2 TYA */
    case 0xd8: h6280_cycles(cpu, 2); cld(cpu); break; /* 2 CLD */
    case 0xf8: h6280_cycles(cpu, 2); sed(cpu); break; /* 2 SED */
    case 0x09: h6280_cycles(cpu, 2); ora(cpu, rd_imm(cpu)); break; /* 2 ORA  IMM */
    case 0x29: h6280_cycles(cpu, 2); and_a(cpu, rd_imm(cpu)); break; /* 2 AND  IMM */
    case 0x49: h6280_cycles(cpu, 2); eor(cpu, rd_imm(cpu)); break; /* 2 EOR  IMM */
    case 0x69: h6280_cycles(cpu, 2); adc(cpu, rd_imm(cpu)); break; /* 2 ADC  IMM */
    case 0xa9: h6280_cycles(cpu, 2); lda(cpu, rd_imm(cpu)); break; /* 2 LDA  IMM */
    case 0xc9: h6280_cycles(cpu, 2); cmp(cpu, rd_imm(cpu)); break; /* 2 CMP  IMM */
    case 0xe9: h6280_cycles(cpu, 2); sbc(cpu, rd_imm(cpu)); break; /* 2 SBC  IMM */
    case 0x99: h6280_cycles(cpu, 5); wr_aby(cpu, sta(cpu)); break; /* 5 STA  ABY */
    case 0xb9: h6280_cycles(cpu, 5); lda(cpu, rd_aby(cpu)); break; /* 5 LDA  ABY */
    case 0x0a: h6280_cycles(cpu, 2); cpu->a = asl(cpu, cpu->a); break; /* 2 ASL  A */
    case 0x4a: h6280_cycles(cpu, 2); cpu->a = lsr(cpu, cpu->a); break; /* 2 LSR  A */
    case 0x6a: h6280_cycles(cpu, 2); cpu->a = ror(cpu, cpu->a); break; /* 2 ROR  A */
    case 0x8a: h6280_cycles(cpu, 2); txa(cpu); break; /* 2 TXA */
    case 0xaa: h6280_cycles(cpu, 2); tax(cpu); break; /* 2 TAX */
    case 0xca: h6280_cycles(cpu, 2); dex(cpu); break; /* 2 DEX */
    case 0xea: h6280_cycles(cpu, 2); nop(cpu); break; /* 2 NOP */
    case 0x1a: h6280_cycles(cpu, 2); cpu->a = inc(cpu, cpu->a); break; /* 2 INC  A */
    case 0x3a: h6280_cycles(cpu, 2); cpu->a = dec(cpu, cpu->a); break; /* 2 DEC  A */
    case 0x5a: h6280_cycles(cpu, 3); phy(cpu); break; /* 3 PHY */
    case 0x7a: h6280_cycles(cpu, 4); ply(cpu); break; /* 4 PLY */
    case 0x9a: h6280_cycles(cpu, 2); txs(cpu); break; /* 2 TXS */
    case 0xda: h6280_cycles(cpu, 3); phx(cpu); break; /* 3 PHX */
    case 0xfa: h6280_cycles(cpu, 4); plx(cpu); break; /* 4 PLX */
    case 0x4c: h6280_cycles(cpu, 4); ea_abs(cpu); jmp(cpu); break; /* 4 JMP  ABS */
    case 0x6c: h6280_cycles(cpu, 7); ea_ind(cpu); jmp(cpu); break; /* 7 JMP  IND */
    case 0x9c: h6280_cycles(cpu, 5); wr_abs(cpu, stz(cpu)); break; /* 5 STZ  ABS */
    case 0xbc: h6280_cycles(cpu, 5); ldy(cpu, rd_abx(cpu)); break; /* 5 LDY  ABX */
    case 0x8d: h6280_cycles(cpu, 5); wr_abs(cpu, sta(cpu)); break; /* 5 STA  ABS */
    case 0xad: h6280_cycles(cpu, 5); lda(cpu, rd_abs(cpu)); break; /* 5 LDA  ABS */
    case 0xcd: h6280_cycles(cpu, 5); cmp(cpu, rd_abs(cpu)); break; /* 5 CMP  ABS */
    case 0x1d: h6280_cycles(cpu, 5); ora(cpu, rd_abx(cpu)); break; /* 5 ORA  ABX */
    case 0x3d: h6280_cycles(cpu, 5); and_a(cpu, rd_abx(cpu)); break; /* 5 AND  ABX */
    case 0x7d: h6280_cycles(cpu, 5); adc(cpu, rd_abx(cpu)); break; /* 5 ADC  ABX */
    case 0x9d: h6280_cycles(cpu, 5); wr_abx(cpu, sta(cpu)); break; /* 5 STA  ABX */
    case 0xbd: h6280_cycles(cpu, 5); lda(cpu, rd_abx(cpu)); break; /* 5 LDA  ABX */
    case 0xdd: h6280_cycles(cpu, 5); cmp(cpu, rd_abx(cpu)); break; /* 5 CMP  ABX */
    case 0xfd: h6280_cycles(cpu, 5); sbc(cpu, rd_abx(cpu)); break; /* 5 SBC  ABX */
    case 0x9e: h6280_cycles(cpu, 5); wr_abx(cpu, stz(cpu)); break; /* 5 STZ  ABX */
    case 0xde: h6280_cycles(cpu, 7); wb_ea(cpu, dec(cpu, rd_abx(cpu))); break; /* 7 DEC  ABX */
    case 0xfe: h6280_cycles(cpu, 7); wb_ea(cpu, inc(cpu, rd_abx(cpu))); break; /* 7 INC  ABX */
    default: execute_op_cold(cpu, op); break;
    }
}

/* ---------------------------------------------------------------------------
 * Execution
 * ------------------------------------------------------------------------ */

/* one pass of MAME's execute_run() loop */
H6280_INLINE void execute_one(h6280_t *cpu)
{
    cpu->ppc = cpu->pc;

    /* Execute 1 instruction */
    u8 in = read_opcode(cpu);
    cpu->pc++;
    execute_op(cpu, in);

    if (cpu->irq_pending)
    {
        if (cpu->irq_pending == 1)
        {
            if (!(cpu->p & fI))
            {
                cpu->irq_pending--;
                check_and_take_irq_lines(cpu);
            }
        }
        else
        {
            cpu->irq_pending--;
        }
    }

    /* Check internal timer */
    if (cpu->timer_status)
    {
        if (cpu->timer_value <= 0)
        {
            if (!cpu->irq_pending)
            {
                cpu->irq_pending = 1;
            }
            while (cpu->timer_value <= 0)
            {
                cpu->timer_value += cpu->timer_load;
            }
            set_irq_line(cpu, 2, 1);
        }
    }
}

int h6280_step(h6280_t *cpu)
{
    int before = cpu->icount;
    if (cpu->irq_pending == 2)
        cpu->irq_pending--;
    execute_one(cpu);
    return before - cpu->icount;
}

/* pico-robocop: the loop skip. A loop that polls memory nothing changes in
 * the run (RoboCop's protection program waits for the 68000 that way) comes
 * back to the target of its backward branch with its state as it was: the
 * registers, the MPRs, the interrupt and timer state but the timer's count
 * (which only counts down), and no effect in between (no write, no access
 * to the I/O page, no interrupt, no read the board says changes something).
 * From there the same turn repeats until something from outside changes:
 * the board is told the turn's length (loop_found) and decides. The turn
 * may span runs: the board counts an effect (effects++) for anything it
 * changes that the CPU can see between them. pico-robocop2: a branch to
 * itself (RoboCop 2's sound program idles in one) counts as a backward
 * branch. */
static void loop_regs(const h6280_t *cpu, u8 *r)
{
    r[0] = cpu->a;
    r[1] = cpu->x;
    r[2] = cpu->y;
    r[3] = cpu->p;
    r[4] = cpu->s;
    memcpy(&r[5], cpu->mmr, 8);
    r[13] = cpu->irq_mask;
    r[14] = cpu->timer_status;
    r[15] = cpu->clocks_per_cycle;
    r[16] = cpu->nmi_state;
    memcpy(&r[17], cpu->irq_state, 3);
    r[20] = cpu->irq_pending;
    r[21] = cpu->io_buffer;
    r[22] = (u8)cpu->ppc;
    r[23] = (u8)(cpu->ppc >> 8);
}

#ifndef H6280_NO_LOOP_SKIP
static int H6280_HOT(loop_check)(h6280_t *cpu)
{
    u8 r[24];
    loop_regs(cpu, r);
    if (cpu->loop_valid && cpu->pc == cpu->loop_pc)
    {
        cpu->loop_valid = 0;
        const s32 period = cpu->loop_icount - cpu->icount;
        if (cpu->effects == cpu->loop_effects && period > 0 && !memcmp(r, cpu->loop_regs, sizeof(r)))
            return cpu->loop_found(cpu->user, period);
    }
    memcpy(cpu->loop_regs, r, sizeof(r));
    cpu->loop_pc = cpu->pc;
    cpu->loop_icount = cpu->icount;
    cpu->loop_effects = cpu->effects;
    cpu->loop_valid = 1;
    return 0;
}
#endif

int H6280_HOT(h6280_burn_turns)(h6280_t *cpu, int period, int turns)
{
    if (period <= 0 || turns <= 0)
        return 0;
    if (cpu->timer_status)
    {
        /* the timer must not reach 0 in them */
        if (cpu->timer_value <= 0)
            return 0;
        const s32 fit = (cpu->timer_value - 1) / period;
        if (turns > fit)
            turns = fit;
        if (turns <= 0)
            return 0;
    }
    const u32 n = (u32)turns * (u32)period;
    cpu->icount -= (s32)n;
    cpu->timer_value = (s32)((u32)cpu->timer_value - n);
    return turns;
}

#ifndef PICO_ON_DEVICE
uint32_t *h6280_pc_clocks;
#endif

void H6280_HOT(h6280_run)(h6280_t *cpu, int cycles)
{
    cpu->icount += cycles;
    /* pico-robocop: a turn being checked (loop_check) is kept from run to
     * run, its start's icount moved with the clocks given; the board voids it
     * (effects) when it changes what the CPU sees between runs */
    if (cpu->loop_valid)
        cpu->loop_icount += cycles;
    if (cpu->icount <= 0)
        return;

    if (cpu->irq_pending == 2)
        cpu->irq_pending--;

    /* Execute instructions */
    do
    {
#ifndef PICO_ON_DEVICE
        /* the host harness's --subprofile: clocks spent per address */
        if (h6280_pc_clocks)
        {
            const uint16_t at = (uint16_t)cpu->pc;
            const int before = cpu->icount;
            execute_one(cpu);
            h6280_pc_clocks[at] += (uint32_t)(before - cpu->icount);
        }
        else
#endif
        execute_one(cpu);
#ifndef H6280_NO_LOOP_SKIP
        /* pico-robocop: also at a run's last instruction (icount <= 0): the
         * check spans runs, which can be an instruction long */
        if (cpu->loop_found && !cpu->loop_off && cpu->pc <= cpu->ppc && loop_check(cpu))
            return;
#endif
    } while (cpu->icount > 0);
}

void h6280_init(h6280_t *cpu)
{
    memset(cpu, 0, sizeof(*cpu));
    cpu->timer_scale = 1;
    cpu->clocks_per_cycle = 4;
}

int h6280_map(h6280_t *cpu, uint32_t start, uint32_t size, const uint8_t *read, uint8_t *write)
{
    if ((start | size) & 0x1fff || start > 0x200000 || size > 0x200000 - start)
        return -1;
    for (uint32_t off = 0; off < size; off += 0x2000)
    {
        uint32_t bank = (start + off) >> 13;
        if (bank == 0xff)
            continue; /* the VDC area and the I/O page */
        cpu->read_bank[bank] = read ? read + off : NULL;
        cpu->write_bank[bank] = write ? write + off : NULL;
    }
    return 0;
}

void h6280_reset(h6280_t *cpu)
{
    /* wipe out the h6280 structure */
    cpu->ppc = 0;
    cpu->pc = 0;
    cpu->ea = 0;
    cpu->a = 0;
    cpu->x = 0;
    cpu->y = 0;
    cpu->p = 0;
    memset(cpu->mmr, 0, sizeof(cpu->mmr));
    cpu->irq_mask = 0;
    cpu->timer_value = 0;
    cpu->io_buffer = 0;

    /* set I and B flags */
    cpu->p = fI | fB;

    /* stack starts at 0x01ff */
    cpu->s = 0xff;

    /* read the reset vector into PC */
    PCL_SET(program_read8(cpu, H6280_RESET_VEC));
    PCH_SET(program_read8(cpu, H6280_RESET_VEC + 1));

    /* CPU starts in low speed mode */
    cpu->clocks_per_cycle = 4;

    /* timer off by default */
    cpu->timer_status = 0;
    cpu->timer_load = 128 * 1024 * cpu->timer_scale;

    cpu->irq_pending = 0;
}
