/*
 * Loading a set: the ROM files into their regions, then the parts the
 * machine runs from, after MAME's dataeast/cninja.cpp (license BSD-3-Clause,
 * Bryan McPhail): its ROM layouts and charlayout / tilelayout.
 *
 *   - The 68000's program: a byte from each of two files in turn
 *     (ROM_LOAD16_BYTE), made 16-bit words in the host's byte order.
 *   - The 8x8 tiles (charlayout) and the 16x16 tiles and sprites
 *     (tilelayout): four bit planes, two in each half of the region, the
 *     two of a half in the two bytes of a 16-bit word: pen bit 3 in the odd
 *     bytes of the second half, 2 in its even bytes, 1 in the odd bytes of
 *     the first half, 0 in its even bytes; the leftmost pixel in bit 7. An
 *     8x8 tile is 16 bytes of a half (a word per row); a 16x16 tile 64: the
 *     right 8 pixels of its 16 rows, then the left 8.
 *   - The 8x8 tiles' region is itself loaded a byte from each of two files.
 *   - The 16x16 tiles' files are loaded with ROM_CONTINUE: a file's second
 *     half goes elsewhere in the region. They are loaded whole, one after
 *     the other, and read through a map of their halves.
 * The core keeps a row of 8 pixels as 32 bits, 4 bits a pixel, the leftmost
 * in the low nibble: an 8x8 tile is 8 such words, a 16x16 tile 16 rows of
 * two (left, right).
 *
 * The parts take 7.4 MB, of the 8 MB of PSRAM: the regions are loaded and
 * converted one at a time, the largest first, each region freed before the
 * next is loaded.
 *
 * The flash store (r2_load_window) makes the same parts a window at a time,
 * from the files' slices: a file loaded with ROM_CONTINUE is two runs (its
 * halves); each 16x16 tile takes its 64 bytes of each half of the region, and
 * each 8x8 tile its 8 bytes of each half of each lane, into its own place in
 * the window, and is converted there.
 */
#include "r2_internal.h"

#include <stdlib.h>

#define MAX_BLOCKS 16

typedef struct
{
    const r2_set_info_t *s;
    uint8_t *region[R2_R_COUNT];
    uint32_t size[R2_R_COUNT];
    /* the region whose files are staged one after the other (ROM_CONTINUE):
     * the next free offset */
    int staged;
    uint32_t stage_next;
    r2_files_t placed; /* the files that have their place there */
    /* the region's halves of files: logical block -> where it was loaded */
    uint8_t map[MAX_BLOCKS];
    uint32_t block;
    int failed;
} load_ctx_t;

static uint8_t *dest(void *arg, int i)
{
    load_ctx_t *c = (load_ctx_t *)arg;
    const r2_romfile_t *f = &c->s->files[i];
    uint8_t *r = c->region[f->region];
    if (!r)
        return NULL;
    if (f->cont)
    {
        /* whole, at the next free place; its halves mapped to where MAME
         * puts them */
        const uint32_t half = f->size / 2;
        if (c->placed >> i & 1)
            return r + c->map[f->offset / half] * half; /* tried again: the first file had a wrong CRC */
        if (f->region != c->staged || !c->block || half != c->block || c->stage_next + f->size > c->size[f->region] ||
            f->offset / half >= MAX_BLOCKS || f->cont / half >= MAX_BLOCKS)
        {
            c->failed = 1;
            return NULL;
        }
        const uint32_t at = c->stage_next;
        c->stage_next += f->size;
        c->placed |= (r2_files_t)1 << i;
        c->map[f->offset / half] = (uint8_t)(at / half);
        c->map[f->cont / half] = (uint8_t)(at / half + 1);
        return r + at;
    }
    if (f->offset + f->size > c->size[f->region])
    {
        c->failed = 1; /* a table error: the file does not fit the region */
        return NULL;
    }
    return r + f->offset;
}

/* even and odd bytes, n of each, into n words */
static void join_words(uint16_t *out, const uint8_t *even, const uint8_t *odd, uint32_t n)
{
    for (uint32_t k = 0; k < n; k++)
        out[k] = (uint16_t)((even[k] << 8) | odd[k]);
}

/* four pixels of a plane, the leftmost in bit 3, to bit 0 of four nibbles,
 * the leftmost in the low one */
static const uint16_t nib4[16] = {0x0000, 0x1000, 0x0100, 0x1100, 0x0010, 0x1010, 0x0110, 0x1110,
                                  0x0001, 0x1001, 0x0101, 0x1101, 0x0011, 0x1011, 0x0111, 0x1111};

/* 8 pixels of four planes (p3 the pen's bit 3), the leftmost in bit 7 of
 * each, to a word of nibbles, the leftmost in the low one */
static inline uint32_t row8(uint8_t p3, uint8_t p2, uint8_t p1, uint8_t p0)
{
    const uint32_t l = (uint32_t)nib4[p3 >> 4] << 3 | (uint32_t)nib4[p2 >> 4] << 2 | (uint32_t)nib4[p1 >> 4] << 1 |
                       nib4[p0 >> 4];
    const uint32_t r = (uint32_t)nib4[p3 & 15] << 3 | (uint32_t)nib4[p2 & 15] << 2 | (uint32_t)nib4[p1 & 15] << 1 |
                       nib4[p0 & 15];
    return l | r << 16;
}

/* charlayout from the two lanes of the region (even, odd bytes): char t,
 * row y is the word t * 8 + y of a half */
static void convert_chars(const uint8_t *even, const uint8_t *odd, uint32_t lane_size, uint32_t *out)
{
    const uint32_t h = lane_size / 2, n = h / 8;
    for (uint32_t t = 0; t < n; t++)
        for (int y = 0; y < 8; y++)
        {
            const uint32_t o = t * 8 + (uint32_t)y;
            *out++ = row8(odd[h + o], even[h + o], odd[o], even[o]);
        }
}

typedef struct
{
    const uint8_t *raw;
    const uint8_t *map; /* NULL: as loaded */
    uint32_t block;
} reader_t;

static inline uint8_t rb(const reader_t *r, uint32_t k)
{
    if (!r->map)
        return r->raw[k];
    return r->raw[(uint32_t)r->map[k / r->block] * r->block + k % r->block];
}

/* tilelayout: tile t is 64 bytes of each half; row y's right 8 pixels at
 * 2y, its left 8 at 32 + 2y */
static void convert_tiles16(const reader_t *r, uint32_t size, uint32_t *out)
{
    const uint32_t h = size / 2, n = h / 64;
    for (uint32_t t = 0; t < n; t++)
        for (int y = 0; y < 16; y++)
        {
            const uint32_t l = t * 64 + 32 + 2 * (uint32_t)y, rr = t * 64 + 2 * (uint32_t)y;
            *out++ = row8(rb(r, h + l + 1), rb(r, h + l), rb(r, l + 1), rb(r, l));
            *out++ = row8(rb(r, h + rr + 1), rb(r, h + rr), rb(r, rr + 1), rb(r, rr));
        }
}

/* a 16x16 tile converted in place: p holds its 64 bytes of each half of the
 * region (as convert_tiles16 reads them), then its 32 words */
static void tile16_in_place(uint8_t *p)
{
    uint8_t t[128];
    memcpy(t, p, sizeof(t));
    const uint8_t *lo = t, *hi = t + 64;
    uint32_t *out = (uint32_t *)p;
    for (int y = 0; y < 16; y++)
    {
        const int l = 32 + 2 * y, rr = 2 * y;
        *out++ = row8(hi[l + 1], hi[l], lo[l + 1], lo[l]);
        *out++ = row8(hi[rr + 1], hi[rr], lo[rr + 1], lo[rr]);
    }
}

/* an 8x8 tile converted in place: p holds its 8 bytes of each half of the
 * even lane, then of the odd lane (as convert_chars reads them), then its 8
 * words */
static void char_in_place(uint8_t *p)
{
    uint8_t t[32];
    memcpy(t, p, sizeof(t));
    uint32_t *out = (uint32_t *)p;
    for (int y = 0; y < 8; y++)
        out[y] = row8(t[24 + y], t[8 + y], t[16 + y], t[y]);
}

/* Clears the memory of a region, unless the wanted files fill it: clearing
 * the graphics' megabytes takes half a second. */
static void clear_unfilled(const r2_set_info_t *s, r2_files_t want, int region, uint8_t *raw)
{
    uint32_t n = 0;
    for (int i = 0; i < s->nfiles; i++)
        if ((want >> i & 1) && s->files[i].region == region)
            n += s->files[i].size;
    if (n < s->region_size[region])
        memset(raw, 0, s->region_size[region]);
}

/* the wanted files of these regions */
static r2_files_t files_of(const r2_set_info_t *s, r2_files_t want, uint32_t regions)
{
    r2_files_t m = 0;
    for (int i = 0; i < s->nfiles; i++)
        if ((want >> i & 1) && (regions >> s->files[i].region & 1))
            m |= (r2_files_t)1 << i;
    return m;
}

void r2_part_sizes(r2_set_id_t set, int v, uint32_t *sizes)
{
    (void)v;
    const r2_set_info_t *s = &r2_sets[set];
    sizes[R2_P_MAIN] = 2 * s->region_size[R2_R_MAIN_EVEN];
    sizes[R2_P_SOUND] = s->region_size[R2_R_SOUND];
    sizes[R2_P_CHARS] = s->region_size[R2_R_CHARS_EVEN] + s->region_size[R2_R_CHARS_ODD];
    sizes[R2_P_TILES1] = s->region_size[R2_R_TILES1];
    sizes[R2_P_TILES2] = s->region_size[R2_R_TILES2];
    sizes[R2_P_SPRITES] = s->region_size[R2_R_SPRITES];
    sizes[R2_P_OKI1] = s->region_size[R2_R_OKI1];
    sizes[R2_P_OKI2] = s->region_size[R2_R_OKI2];
}

r2_files_t r2_load(r2_set_id_t set, int v, const r2_io_t *io, const char *dir, void *(*alloc)(uint32_t),
                   void (*free_fn)(void *), const uint8_t **parts, uint32_t *part_sizes)
{
    const r2_set_info_t *s = &r2_sets[set];
    load_ctx_t c;
    uint8_t *out[R2_P_COUNT];
    uint32_t out_size[R2_P_COUNT];
    uint8_t *raw = NULL, *raw2 = NULL;
    for (int p = 0; p < R2_P_COUNT; p++)
    {
        out[p] = NULL;
        parts[p] = NULL;
        part_sizes[p] = 0;
    }
    const uint32_t main_half = s->region_size[R2_R_MAIN_EVEN];
    r2_part_sizes(set, v, out_size);

    const r2_files_t want = r2_variant_files(set, v);
    r2_files_t got = 0;

/* one region's files into region (or two, for the lanes), loaded */
#define LOAD(regions)                                                                                                \
    do                                                                                                               \
    {                                                                                                                \
        const r2_files_t w = files_of(s, want, (regions));                                                           \
        const r2_files_t g = r2_load_files(set, w, io, dir, dest, &c);                                               \
        got |= g;                                                                                                    \
        if (c.failed)                                                                                                \
            goto fail;                                                                                               \
        if (g != w)                                                                                                  \
            goto out;                                                                                                \
    } while (0)

#define CTX_RESET()                                                                                                  \
    do                                                                                                               \
    {                                                                                                                \
        memset(&c, 0, sizeof(c));                                                                                    \
        c.s = s;                                                                                                     \
        c.staged = -1;                                                                                               \
        for (int r = 0; r < R2_R_COUNT; r++)                                                                         \
            c.size[r] = s->region_size[r];                                                                           \
    } while (0)

    /* the 16x16 tiles and sprites, the largest first: loaded, converted, the
     * load freed */
    static const struct
    {
        uint8_t region, part, staged;
    } gfx[] = {
        {R2_R_SPRITES, R2_P_SPRITES, 0},
        {R2_R_TILES2, R2_P_TILES2, 1},
        {R2_R_TILES1, R2_P_TILES1, 1},
    };
    for (unsigned k = 0; k < sizeof(gfx) / sizeof(gfx[0]); k++)
    {
        const int r = gfx[k].region, p = gfx[k].part;
        out[p] = (uint8_t *)alloc(out_size[p]);
        raw = (uint8_t *)alloc(s->region_size[r]);
        if (!out[p] || !raw)
            goto fail;
        clear_unfilled(s, want, r, raw);
        CTX_RESET();
        c.region[r] = raw;
        if (gfx[k].staged)
        {
            c.staged = r;
            c.block = 0x40000; /* the halves of RoboCop 2's 512 KB tile files */
            for (int b = 0; b < MAX_BLOCKS; b++)
                c.map[b] = (uint8_t)b;
        }
        LOAD(1u << r);
        reader_t rd = {raw, gfx[k].staged ? c.map : NULL, c.block};
        convert_tiles16(&rd, s->region_size[r], (uint32_t *)out[p]);
        free_fn(raw);
        raw = NULL;
    }

    /* the 8x8 tiles, from their two lanes */
    out[R2_P_CHARS] = (uint8_t *)alloc(out_size[R2_P_CHARS]);
    raw = (uint8_t *)alloc(s->region_size[R2_R_CHARS_EVEN]);
    raw2 = (uint8_t *)alloc(s->region_size[R2_R_CHARS_ODD]);
    if (!out[R2_P_CHARS] || !raw || !raw2)
        goto fail;
    CTX_RESET();
    c.region[R2_R_CHARS_EVEN] = raw;
    c.region[R2_R_CHARS_ODD] = raw2;
    LOAD((1u << R2_R_CHARS_EVEN) | (1u << R2_R_CHARS_ODD));
    convert_chars(raw, raw2, s->region_size[R2_R_CHARS_EVEN], (uint32_t *)out[R2_P_CHARS]);
    free_fn(raw2);
    raw2 = NULL;
    free_fn(raw);
    raw = NULL;

    /* the program: the even bytes in the upper half of the part, joined
     * downwards in place with the odd bytes */
    out[R2_P_MAIN] = (uint8_t *)alloc(out_size[R2_P_MAIN]);
    raw = (uint8_t *)alloc(s->region_size[R2_R_MAIN_ODD]);
    if (!out[R2_P_MAIN] || !raw)
        goto fail;
    memset(out[R2_P_MAIN], 0, out_size[R2_P_MAIN]);
    memset(raw, 0, s->region_size[R2_R_MAIN_ODD]);
    CTX_RESET();
    c.region[R2_R_MAIN_EVEN] = out[R2_P_MAIN] + main_half;
    c.region[R2_R_MAIN_ODD] = raw;
    LOAD((1u << R2_R_MAIN_EVEN) | (1u << R2_R_MAIN_ODD));
    join_words((uint16_t *)out[R2_P_MAIN], out[R2_P_MAIN] + main_half, raw, main_half);
    free_fn(raw);
    raw = NULL;

    /* the sound program and the samples, as they are */
    static const struct
    {
        uint8_t region, part;
    } plain[] = {{R2_R_SOUND, R2_P_SOUND}, {R2_R_OKI1, R2_P_OKI1}, {R2_R_OKI2, R2_P_OKI2}};
    for (unsigned k = 0; k < sizeof(plain) / sizeof(plain[0]); k++)
    {
        const int p = plain[k].part;
        out[p] = (uint8_t *)alloc(out_size[p]);
        if (!out[p])
            goto fail;
        memset(out[p], 0, out_size[p]);
        CTX_RESET();
        c.region[plain[k].region] = out[p];
        LOAD(1u << plain[k].region);
    }

    for (int p = 0; p < R2_P_COUNT; p++)
    {
        parts[p] = out[p];
        part_sizes[p] = out_size[p];
    }
    return got;

fail:
    got = 0;
out:
    if (raw)
        free_fn(raw);
    if (raw2)
        free_fn(raw2);
    for (int p = 0; p < R2_P_COUNT; p++)
        if (out[p])
            free_fn(out[p]);
    return got;
}

/* --- The flash store: a window of a part --------------------------------- */

typedef struct
{
    const r2_set_info_t *s;
    r2_files_t want;
} files_ctx_t;

/* file i's runs: whole at its offset, or (ROM_CONTINUE) its halves at offset
 * and cont */
static int file_runs(void *ctx, int i, uint32_t *size, uint32_t *crc, fs_run_t *runs)
{
    const files_ctx_t *c = (const files_ctx_t *)ctx;
    if (!(c->want >> i & 1))
        return 0;
    const r2_romfile_t *f = &c->s->files[i];
    *size = f->size;
    *crc = f->crc;
    if (!f->cont)
    {
        runs[0] = (fs_run_t){f->region, 0, f->size, f->offset};
        return 1;
    }
    const uint32_t half = f->size / 2;
    runs[0] = (fs_run_t){f->region, 0, half, f->offset};
    runs[1] = (fs_run_t){f->region, half, f->size, f->cont};
    return 2;
}

int r2_load_window(r2_set_id_t set, int v, const fs_reader_t *rd, const fs_locs_t *locs, fs_stream_t *st,
                   const uint8_t *extra, int part, uint32_t ofs, uint32_t size, uint8_t *buf)
{
    (void)extra;
    const r2_set_info_t *s = &r2_sets[set];
    uint32_t sizes[R2_P_COUNT];
    r2_part_sizes(set, v, sizes);
    if (part < 0 || part >= R2_P_COUNT || !size || ofs + size > sizes[part])
        return 0;
    fs_window_t w;
    memset(&w, 0, sizeof(w));
    int tiles = 0, chars = 0;
    memset(buf, 0, size);
    switch (part)
    {
    case R2_P_MAIN: /* words in the host's order: the even byte high */
        if ((ofs | size) & 1)
            return 0;
        w.want[0] = (fs_want_t){R2_R_MAIN_EVEN, ofs / 2, (ofs + size) / 2, buf + 1, 2, 0};
        w.want[1] = (fs_want_t){R2_R_MAIN_ODD, ofs / 2, (ofs + size) / 2, buf, 2, 0};
        w.nwant = 2;
        break;
    case R2_P_SOUND:
    case R2_P_OKI1:
    case R2_P_OKI2:
    {
        const int r = part == R2_P_SOUND ? R2_R_SOUND : part == R2_P_OKI1 ? R2_R_OKI1 : R2_R_OKI2;
        w.want[0] = (fs_want_t){r, ofs, ofs + size, buf, 1, 0};
        w.nwant = 1;
        break;
    }
    case R2_P_CHARS:
    {
        /* char t: 8 bytes at t * 8 of each half of each lane; 32 in the part */
        if ((ofs | size) & 31)
            return 0;
        const uint32_t h = s->region_size[R2_R_CHARS_EVEN] / 2, a = ofs / 4, b = (ofs + size) / 4;
        w.want[0] = (fs_want_t){R2_R_CHARS_EVEN, a, b, buf, 32, 8};
        w.want[1] = (fs_want_t){R2_R_CHARS_EVEN, h + a, h + b, buf + 8, 32, 8};
        w.want[2] = (fs_want_t){R2_R_CHARS_ODD, a, b, buf + 16, 32, 8};
        w.want[3] = (fs_want_t){R2_R_CHARS_ODD, h + a, h + b, buf + 24, 32, 8};
        w.nwant = 4;
        chars = 1;
        break;
    }
    case R2_P_TILES1:
    case R2_P_TILES2:
    case R2_P_SPRITES:
    {
        /* tile t: 64 bytes at t * 64 of each half of the region; 128 in the part */
        if ((ofs | size) & 127)
            return 0;
        const int r = part == R2_P_TILES1 ? R2_R_TILES1 : part == R2_P_TILES2 ? R2_R_TILES2 : R2_R_SPRITES;
        const uint32_t h = s->region_size[r] / 2, a = ofs / 2, b = (ofs + size) / 2;
        w.want[0] = (fs_want_t){r, a, b, buf, 128, 64};
        w.want[1] = (fs_want_t){r, h + a, h + b, buf + 64, 128, 64};
        w.nwant = 2;
        tiles = 1;
        break;
    }
    default:
        return 0;
    }
    files_ctx_t c = {s, r2_variant_files(set, v)};
    w.file = file_runs;
    w.ctx = &c;
    w.nfiles = s->nfiles;
    if (!fs_window_fill(&w, rd, locs, st))
        return 0;
    if (tiles)
        for (uint32_t k = 0; k < size; k += 128)
            tile16_in_place(buf + k);
    else if (chars)
        for (uint32_t k = 0; k < size; k += 32)
            char_in_place(buf + k);
    return 1;
}
