/*
 * RoboCop 2 (Data East, 1991), the emulated board, for the Frens family of
 * RP2350 emulators.
 *
 * Plain C with no Pico dependencies: the same sources build for the board
 * and for the host harness in hosttest/.
 *
 * The board, after MAME's dataeast/cninja.cpp (robocop2) with its devices
 * deco16ic.cpp (the playfields), decospr.cpp (the sprites), deco146.cpp (the
 * I/O and protection chip) and deco_irq.cpp (license BSD-3-Clause; Bryan
 * McPhail, David Haywood, Charles MacDonald, Dirk Best):
 *   - a 68000 at 14 MHz with the game;
 *   - two DECO 55 tile generators, four playfields of 8x8 or 16x16 tiles
 *     with row and column scroll, changed during the picture by the raster
 *     interrupts;
 *   - DECO 52 sprites of 16x16 tiles, 1 to 8 high, with their priority
 *     against the playfields;
 *   - 2048 colours of 8 bits a component;
 *   - a DECO 75 (146) for the inputs, the DIP switches and the protection;
 *   - a sound board fed by a latch: a HuC6280 at 4 MHz with a YM2203, a
 *     YM2151 and two OKI6295s.
 * The raster is 320x240 at 57.80 Hz.
 *
 * Speed. One frame of the board runs per frame of the display (60 Hz).
 *
 * Video. The picture is drawn in bands of rows into the canvas of the
 * framework (r2_render_rows), from the machine's RAM as it is, right after
 * a frame (r2_run_frame), which ends at the start of vblank; the playfields'
 * registers as they were at each line.
 *
 * Sound. The main CPU only ever reaches the sound board through the latch
 * and its interrupt, so the sound board runs a frame after the main CPU,
 * from the frame's list of timestamped writes (r2_sound.c). On the board
 * that is on core1.
 */
#ifndef R2_CORE_H
#define R2_CORE_H

#include <stdint.h>

#include "flashstore_core.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The picture. */
#define R2_W 320
#define R2_H 240

/* The games: one, in several versions. */
typedef enum
{
    R2_SET_ROBOCOP2 = 0,
    R2_SET_COUNT
} r2_set_id_t;

/* Pixel format of the canvas: RGB555. */
typedef enum
{
    R2_FMT_RGB555 = 0
} r2_fmt_t;

/* Inputs, active high: player 1 in bits 0..6, player 2 the same in bits
 * 8..14 (three buttons each). */
#define R2_IN_LEFT 0x01
#define R2_IN_RIGHT 0x02
#define R2_IN_UP 0x04
#define R2_IN_DOWN 0x08
#define R2_IN_B1 0x10
#define R2_IN_B2 0x20
#define R2_IN_B3 0x40
#define R2_IN_P2(b) ((uint32_t)(b) << 8)
#define R2_IN_START1 0x10000u
#define R2_IN_START2 0x20000u
#define R2_IN_COIN1 0x40000u
#define R2_IN_COIN2 0x80000u
#define R2_IN_SERVICE 0x100000u

/* --- File access, implemented by the board (FatFs) and the host (stdio) --- */

typedef void (*r2_dir_cb)(void *arg, const char *name, uint32_t size, int is_dir);

typedef struct
{
    void *ctx;
    /* Calls cb for every entry of dir; returns 0 when dir cannot be opened. */
    int (*list_dir)(void *ctx, const char *dir, r2_dir_cb cb, void *arg);
    void *(*open)(void *ctx, const char *path);
    uint32_t (*size)(void *ctx, void *file);
    /* Returns the number of bytes read, or -1. */
    int (*read_at)(void *ctx, void *file, uint32_t offset, void *buf, uint32_t len);
    void (*close)(void *ctx, void *file);
    /* The loader's scratch memory, all freed before it returns: the list of a
     * folder's files, a 4 KB read buffer and the inflate state (about 8 KB).
     * NULL for malloc and free. */
    void *(*alloc)(void *ctx, uint32_t size);
    void (*free)(void *ctx, void *p);
    /* Told of each file loaded, by its size: for a progress bar. NULL: nobody. */
    void (*loaded)(void *ctx, uint32_t size);
} r2_io_t;

/* --- The ROM sets ----------------------------------------------------------- */

/* The regions the files are loaded into, MAME's. The 68000's program is
 * loaded a byte from each of two files in turn (ROM_LOAD16_BYTE): each such
 * lane of bytes is a region of its own, put together by r2_load. */
typedef enum
{
    R2_R_MAIN_EVEN = 0, /* the 68000's program, the bytes at even addresses */
    R2_R_MAIN_ODD,
    R2_R_SOUND,   /* the HuC6280's 64 KB */
    R2_R_CHARS_EVEN, /* the 8x8 tiles, four bit planes (two in each half), */
    R2_R_CHARS_ODD,  /* loaded a byte from each of two files in turn */
    R2_R_TILES1,  /* the 16x16 tiles of the first chip's second playfield */
    R2_R_TILES2,  /* the 16x16 tiles of the second chip's playfields */
    R2_R_SPRITES, /* the sprites, as tiles of 16x16 */
    R2_R_OKI1,    /* the first OKI6295's samples */
    R2_R_OKI2,    /* the second's, two banks of 256 KB */
    R2_R_COUNT
} r2_region_t;

typedef struct
{
    const char *name; /* MAME's name, for messages */
    uint32_t crc;
    uint32_t size;
    uint8_t region;  /* r2_region_t */
    uint32_t offset; /* in the region */
    /* MAME's ROM_CONTINUE: the second half of the file goes to this offset
     * of the region (0: none) */
    uint32_t cont;
    /* 0: every variant of the set needs the file; else the variants (bit v)
     * whose own file it is */
    uint16_t variants;
} r2_romfile_t;

#define R2_MAX_VARIANTS 8

/* The DIP switches, as rows of a menu. */
typedef enum
{
    R2_DIP_DSW1 = 0, /* SW1: the coinage and the screen */
    R2_DIP_DSW2,     /* SW2: lives, time, health, continues, demo sounds */
    R2_DIP_DSW3,     /* SW3: the game's difficulty */
    R2_DIP_PORTS
} r2_dip_port_t;

typedef struct
{
    const char *label;        /* "Difficulty" */
    const char *help;         /* at most 40 characters */
    uint8_t port;             /* r2_dip_port_t */
    uint8_t mask;             /* its bits in that port */
    uint8_t count;            /* its choices */
    const char *const *names; /* what each choice is shown as */
    const uint8_t *values;    /* the bits of each choice */
} r2_dip_t;

typedef struct
{
    const char *title;   /* "RoboCop 2" */
    const char *folder;  /* below /roms/arcade: "ROBOCOP2" */
    const char *mameset; /* "robocop2": the zip the set is usually found in */
    /* The variants in order of preference: MAME's set names and what is shown
     * for each. */
    const char *variant_set[R2_MAX_VARIANTS];
    const char *variant_name[R2_MAX_VARIANTS];
    uint8_t nvariants;
    const r2_romfile_t *files;
    uint8_t nfiles;
    uint32_t region_size[R2_R_COUNT];
    const r2_dip_t *dips;
    uint8_t ndips;
    uint8_t dsw[R2_DIP_PORTS]; /* MAME's defaults */
} r2_set_info_t;

extern const r2_set_info_t r2_sets[R2_SET_COUNT];

/* The switches a menu offers for a variant, and how many. */
const r2_dip_t *r2_variant_dips(r2_set_id_t set, int variant, int *count);

/* The ports (R2_DIP_PORTS bytes) a variant starts with: MAME's defaults. */
void r2_dip_defaults(r2_set_id_t set, int variant, uint8_t *ports);

/* The choice these ports hold for a switch, or -1 if they hold none of them. */
int r2_dip_choice(const r2_dip_t *d, const uint8_t *ports);

/* Puts a choice of a switch into the ports. */
void r2_dip_select(const r2_dip_t *d, uint8_t *ports, int choice);

/* A mask of a set's files: bit i = files[i]. */
typedef uint64_t r2_files_t;

/* The files of the set's variant v. */
r2_files_t r2_variant_files(r2_set_id_t set, int v);

/* The first variant (in order of preference) whose files are all in found, or
 * -1. */
int r2_variant_found(r2_set_id_t set, r2_files_t found);

/* The variant closest to complete: for listing the missing files. */
int r2_variant_nearest(r2_set_id_t set, r2_files_t found);

/* The mask of the set's files present in dir (and dir/<mameset>, and
 * dir/<variant set> for an unzipped merged set), from the zip directories and
 * the CRCs of loose files, without loading anything. */
r2_files_t r2_probe(r2_set_id_t set, const r2_io_t *io, const char *dir);

/* The ROM loader: loads the files in `want` from dir, each to dest(arg, i)
 * (i = its index in the set's files), which may return NULL to skip one and
 * may be asked again for the same file (a file with a wrong CRC came first).
 * Returns the mask of the wanted files found. */
r2_files_t r2_load_files(r2_set_id_t set, r2_files_t want, const r2_io_t *io, const char *dir,
                         uint8_t *(*dest)(void *arg, int i), void *arg);

/* --- The machine's data ---------------------------------------------------
 * What the machine runs from, built from the ROMs in memory from alloc (PSRAM
 * on the board). */
typedef enum
{
    R2_P_MAIN = 0, /* the 68000's program, 16-bit words in the host's order */
    R2_P_SOUND,    /* the HuC6280's 64 KB */
    R2_P_CHARS,    /* 8x8 tiles, 4 bits a pixel: 8 rows of 32 bits, the
                    * leftmost pixel in the low nibble (32 bytes each) */
    R2_P_TILES1,   /* 16x16 tiles: 16 rows of two such words (128 bytes each) */
    R2_P_TILES2,
    R2_P_SPRITES,  /* as the 16x16 tiles */
    R2_P_OKI1,     /* the OKI6295s' samples */
    R2_P_OKI2,
    R2_P_COUNT
} r2_part_t;

/* Loads the set's variant v from dir into memory from alloc. Fills parts[]
 * (and their sizes) and returns the mask of files found; the parts are
 * complete only when the variant's files are all in it. */
r2_files_t r2_load(r2_set_id_t set, int v, const r2_io_t *io, const char *dir, void *(*alloc)(uint32_t),
                   void (*free_fn)(void *), const uint8_t **parts, uint32_t *part_sizes);

/* --- The flash store (boards without PSRAM; pico_shared's flashstore_core.h)
 * Finds the files in `want` as r2_probe does and notes in locs where each is,
 * so that the store can stream them again without a scan of the folders.
 * Returns the mask of the wanted files found. */
r2_files_t r2_locate(r2_set_id_t set, r2_files_t want, const r2_io_t *io, const char *dir, fs_locs_t *locs);

/* Each part's size in the flash store for the variant (0: none there). */
void r2_part_sizes(r2_set_id_t set, int v, uint32_t *sizes);

/* A window of a part, ofs..ofs+size-1, built in buf from the files
 * r2_locate found (rd reads them): the same bytes as r2_load makes.
 * Returns 1 when done. */
int r2_load_window(r2_set_id_t set, int v, const fs_reader_t *rd, const fs_locs_t *locs, fs_stream_t *st,
                   const uint8_t *extra, int part, uint32_t ofs, uint32_t size, uint8_t *buf);

/* The store's description of a version (r2_flash.c): its parts, and how to
 * build them, from dir through io. ctx must stay while s is used. */
typedef struct
{
    r2_set_id_t set;
    int variant;
    const r2_io_t *io;
    const char *dir;
    fs_reader_t rd;
} r2_flash_ctx_t;
void r2_flash_set(fs_set_t *s, r2_flash_ctx_t *ctx, r2_set_id_t set, int v, const r2_io_t *io,
                  const char *dir);

/* --- Life cycle ------------------------------------------------------------ */

/* Once, before anything else. */
void r2_init(r2_fmt_t fmt, int samplerate);

/* Memory the core keeps for good in SRAM, or NULL when it cannot be had. */
typedef void *(*r2_alloc_fn)(uint32_t size);

/* Starts the machine on the parts (which must stay where they are), with
 * `slow` (PSRAM on the board) for its large RAM. Returns 0 when the set is
 * not valid. */
int r2_start(r2_set_id_t set, int variant, const uint8_t *const *parts, const uint32_t *part_sizes,
             r2_alloc_fn fast, r2_alloc_fn slow);

/* The running set, or -1. */
int r2_running(void);

/* Power-on reset. */
void r2_reset(void);

/* The DIP switches (R2_DIP_PORTS bytes), seen the next time the game reads
 * them. r2_start sets the defaults. */
void r2_set_dips(const uint8_t *ports);

/* --- Running --------------------------------------------------------------- */

/* The board's timing: a 7 MHz pixel clock, 442 x 274, 57.80 Hz; the 68000
 * at 14 MHz: 242,216 cycles a frame (884 a line). The picture is lines 8 to
 * 247; vblank starts at line 248. */
#define R2_LINES 274
#define R2_LINE_CYCLES 884
#define R2_MAIN_PER_FRAME (R2_LINES * R2_LINE_CYCLES)

/* Runs a frame of the 68000 with these inputs (R2_IN_*): from the start of
 * vblank to the start of the next. */
void r2_run_frame(uint32_t inputs);

/* Something the main CPU did to the sound board, at its cycle in the frame. */
typedef struct
{
    uint32_t cycle;
    uint8_t kind; /* R2_EV_* */
    uint8_t value;
} r2_event_t;

#define R2_EV_LATCH 0 /* the sound latch written: the HuC6280's IRQ1 raised */
#define R2_MAX_EVENTS 64

/* The events of the frame just run; they stay valid until the next
 * r2_run_frame. */
int r2_take_events(const r2_event_t **events);

/* The sound board: a frame from those events, n stereo samples (left and
 * right interleaved) at the rate given to r2_init. */
void r2_sound_frame(const r2_event_t *events, int nevents, int16_t *audio, int n);

/* The sound board's own reset (with r2_reset when it runs elsewhere). */
void r2_sound_reset(void);

/* --- Video ------------------------------------------------------------------ */

/* Once per frame, before its bands: the sprite list and the colours. */
void r2_render_begin(void);

/* Draws rows y0..y1-1 of the picture; `fb` is the canvas pixel of the
 * picture's (0, y0), `stride` the canvas width in pixels. Bands go from the
 * top down. */
void r2_render_rows(uint16_t *fb, int stride, int y0, int y1);

/* --- Diagnostics ------------------------------------------------------------ */

typedef struct
{
    uint32_t main_pc, sound_pc;
    uint32_t latch_writes;
    uint32_t max_events, events_dropped;
    uint32_t sprites_drawn, max_sprite_tiles;
    uint32_t palette_rebuilds;
    uint32_t main_irqs, sound_irqs;
    uint32_t raster_irqs, control_splits; /* raster interrupts, register changes during the picture */
    uint32_t m68k_spins;
} r2_stats_t;

const r2_stats_t *r2_stats(void);

/* The core's SRAM use: the bytes from `fast` at the last r2_start. */
uint32_t r2_fast_bytes(void);

#ifdef __cplusplus
}
#endif

#endif
