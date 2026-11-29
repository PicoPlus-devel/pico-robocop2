/*
 * The machine's state and what the core's files share; not part of the API
 * (r2.h).
 */
#ifndef R2_INTERNAL_H
#define R2_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "r2.h"
#include "r2_port.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The frame (r2.h): it starts at the start of vblank, line 248 of 274; the
 * picture is lines 8-247, so the frame's first 34 lines (248-273 and 0-7)
 * are vblank. */
#define R2_VBLANK_START 248
#define R2_PIC_TOP 8
#define R2_VBLANK_LINES (R2_LINES - R2_VBLANK_START + R2_PIC_TOP)
#define R2_VBLANK_CYCLES (R2_VBLANK_LINES * R2_LINE_CYCLES)
/* the 68000's cycle of a line where the hblank starts: pixel 320 */
#define R2_HBLANK_CYCLE 640

/* the frame's cycle of the start of raster line `line` (0..273) */
static inline int32_t r2_line_cycle(int line)
{
    return ((line + R2_LINES - R2_VBLANK_START) % R2_LINES) * R2_LINE_CYCLES;
}

/* The sound board: the HuC6280 at 32.22 MHz / 8, the 68000 at 28 MHz / 2:
 * 1611/5600 of the 68000's cycles; 69,680 a frame. */
#define R2_SOUND_NUM 1611u
#define R2_SOUND_DEN 5600u
#define R2_SOUND_PER_FRAME ((uint32_t)(((uint64_t)R2_MAIN_PER_FRAME * R2_SOUND_NUM) / R2_SOUND_DEN))

/* A page of 64 KB of the 68000's address space: its words at offsets
 * lo..lo+span-1 reached directly through ptr (the offset masked with mask),
 * the rest on the slow side (r2.c). */
typedef struct
{
    const uint16_t *ptr; /* NULL: all of the page on the slow side */
    uint32_t mask;
    uint32_t lo, span;
    uint8_t type; /* R2_PG_* */
} r2_page_t;

typedef struct
{
    uint16_t *ptr;
    uint32_t mask;
    uint32_t lo, span;
    uint8_t type;
} r2_wpage_t;

enum
{
    R2_PG_NONE = 0, /* nothing: reads 0, writes ignored */
    R2_PG_ROM,      /* the program: writes ignored */
    R2_PG_VIDEO,    /* 0x140000, 0x150000: a DECO 55's registers, VRAM, row scroll */
    R2_PG_IO,       /* 0x180000 (sprites, the DECO 146), 0x190000 (sprite DMA) */
    R2_PG_PAL,      /* 0x1a0000: the palette at 0x1a8000 */
    R2_PG_RAM,      /* 0x1b0000: the interrupt controller, work RAM at 0x1b8000 */
    R2_PG_MISC,     /* 0x1f0000: the priority register, DIP switches 3 */
};

/* A DECO 55: two playfields */
typedef struct
{
    uint16_t ctrl[8];           /* the control registers, as now */
    uint16_t vram[2][0x800];    /* playfield 1 and 2: 64 x 32 tiles */
    uint16_t rowscroll[2][0x400]; /* rows at 0..0x1ff, columns at 0x200.. */
} r2_deco16_t;

/* A change of a DECO 55 register during the picture, from picture line `row` */
typedef struct
{
    uint8_t row, chip, reg;
    uint16_t value;
} r2_ctrl_change_t;

#define R2_MAX_CTRL_CHANGES 128

typedef struct
{
    int set; /* r2_set_id_t, or -1 */
    int variant;
    r2_fmt_t fmt;
    int samplerate;

    /* the data, see r2_part_t */
    const uint8_t *part[R2_P_COUNT];
    uint32_t part_size[R2_P_COUNT];

    uint16_t ram[0x2000];   /* 0x1b8000-0x1bbfff */
    uint16_t spr[0x400];    /* 0x180000-0x1807ff */
    uint16_t sprbuf[0x400]; /* the sprite RAM as the last DMA copied it */
    uint16_t pal[0x1000];   /* 0x1a8000-0x1a9fff: 2048 colours, xBGR_888 in two words */
    uint8_t palette_dirty;
    r2_deco16_t deco[2];
    /* the registers at the picture's first line, and their changes after */
    uint16_t ctrl_top[2][8];
    r2_ctrl_change_t changes[R2_MAX_CTRL_CHANGES];
    int nchanges;
    uint16_t pri;    /* 0x1f0000: the priority register */

    uint8_t dsw[R2_DIP_PORTS];
    uint32_t inputs;
    uint32_t frame;

    r2_event_t events[R2_MAX_EVENTS];
    int nevents;

    r2_stats_t stats;
    uint32_t fast_bytes;
} r2_t;

extern r2_t m;

/* r2.c: the 68000's cycle of the frame now */
uint32_t r2_main_cycle_now(void);

/* r2_deco146.c: the DECO 146 (as the DECO 75 of RoboCop 2) */
void r2_deco146_reset(void);
uint16_t r2_deco146_read(uint32_t offset); /* the 68000's offset in 0x18c000-0x18ffff */
void r2_deco146_write(uint32_t offset, uint16_t data, uint16_t mask);
/* the board: the ports and the sound latch */
uint16_t r2_port_a(void);
uint16_t r2_port_b(void);
uint16_t r2_port_c(void);
void r2_sound_latch_w(uint8_t value);

/* r2_video.c */
void r2_video_init(void);
void r2_video_reset(void);

/* r2_sound.c */
void r2_sound_start(void);
uint32_t r2_sound_pc(void);

/* --- Profiling ---------------------------------------------------------------
 * In R2_FRAME_STATS builds: CPU cycles summed per part of the frame into
 * r2_prof[]: 0 the 68000, 1 the sound board (2 the YM2203, 3 the YM2151 and
 * 5 the OKI6295s included), 4 drawing (8 the text layer, 9 the playfields and
 * 6 the sprites included; of 0: 11 the 68000's own runs, 12 the slow side of
 * its bus). The board provides r2_cycles() and prints the sums. */
#if R2_FRAME_STATS
#define R2_NPROF 13
extern uint32_t r2_prof[R2_NPROF];
uint32_t r2_cycles(void);
#define R2_PROF_START(t) const uint32_t t = r2_cycles()
#define R2_PROF_ADD(i, t) (r2_prof[i] += r2_cycles() - (t))
#else
#define R2_PROF_START(t) ((void)0)
#define R2_PROF_ADD(i, t) ((void)0)
#endif

#ifdef __cplusplus
}
#endif

#endif
