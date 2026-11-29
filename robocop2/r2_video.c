/*
 * RoboCop 2: the picture, after MAME's dataeast/cninja_v.cpp
 * (screen_update_robocop2), cninja.cpp (robocop2_bank_callback,
 * robocop2_mix_callback, pri_callback), deco16ic.cpp (the DECO 55 tile
 * generators, custom_tilemap_draw) and shared/decospr.cpp (the DECO 52
 * sprites) (license BSD-3-Clause; Bryan McPhail, David Haywood).
 *
 * Two DECO 55s, each with two playfields: a map of 64 x 32 tiles of 16x16
 * (1024 x 512 pixels) or 8x8 (512 x 256), scrolled; with row scroll each
 * line (or group of 2^n lines) has its own X, with column scroll each column
 * of 8 << n pixels its own Y. A tile word: colour in the top 4 bits (with
 * bit 15 a flip, when the playfield's register says so), the tile in the
 * low 12, plus a bank from the register's bank bits.
 *
 * The picture (screen_update_robocop2), with MAME's priority values:
 *   - the background colour (pen 0x200);
 *   - unless bit 2 of the priority register: the second chip's second
 *     playfield, opaque (1);
 *   - the first chip's second playfield and the second chip's first one
 *     (or with bit 2, the second chip's two combined into one of 8 bits a
 *     pixel), in the order bit 3 says (2, then 4);
 *   - the sprites, hidden where a playfield of a priority their bits name
 *     is drawn: none, the one drawn with 4, or both (decospr with
 *     pri_callback);
 *   - the first chip's first playfield (the text and the status bar) on
 *     top.
 *
 * The playfields' registers change during the picture (r2.c): each row is
 * drawn with the registers of its line.
 *
 * The sprites: 256 entries of 4 words; an entry 1, 2, 4 or 8 tiles of 16x16
 * high (two columns with the width bit). MAME draws them from the last to
 * the first, each pixel taken by the first sprite drawn there: the same as
 * drawing them in list order, each over the ones before. A flashing sprite
 * shows every other frame.
 *
 * Colours: 2048, of 8 bits a component (xBGR_888 in two words): the 8x8
 * tiles and the first chip's 0-511, the second chip's 512-767 (its combined
 * playfield too) and 1280-1535, the sprites 768-1279.
 *
 * How it is drawn: a row at a time, straight into the canvas as RGB555. A
 * playfield's row a tile at a time: the tile's word from VRAM, its row of
 * pixels (one or two words of nibbles from PSRAM), the tile's 16 colours;
 * tiles that are wholly transparent are known from the start and passed
 * over. Column scroll and the combined playfield go pixel by pixel (MAME's
 * custom_tilemap_draw as it is).
 *
 * Not emulated: the flipped picture (its DIP switch is not offered).
 *
 * MAME's screen starts at line 8: picture row r is MAME's line r + 8.
 */
#include "r2_internal.h"

/* the palette as RGB555 */
static uint16_t R2_RAM_DATA colours[2048];

/* the sprite tiles of this frame, in the order they are drawn */
typedef struct
{
    int16_t x, y; /* MAME's screen coordinates */
    uint16_t code;
    uint16_t colour; /* the first colour: 768 + 16 * colour */
    uint8_t flipx, flipy;
    uint8_t mask; /* the priority values (bit n: n) that hide it */
} sprite_tile_t;

#define MAX_TILES 768
#define BANDS (R2_H / 16)

extern int r2_video_mask;
static sprite_tile_t R2_RAM_DATA tiles[MAX_TILES];
static int ntiles;
/* per band of 16 rows, the tiles that reach into it, in the order they are
 * drawn: band b's are band_tiles[band_start[b] .. band_start[b + 1]) */
static uint16_t R2_RAM_DATA band_tiles[2 * MAX_TILES];
static uint16_t band_start[BANDS + 1];
static uint8_t band_masked[BANDS]; /* a sprite of the band can be hidden */

/* the tiles that are wholly transparent, a bit each */
#define NCHARS 4096
#define NTILES1 8192
#define NTILES2 12288
#define NSPRITES 24576
static uint8_t R2_RAM_DATA empty_chars[NCHARS / 8], empty_tiles1[NTILES1 / 8], empty_tiles2[NTILES2 / 8],
    empty_sprites[NSPRITES / 8];

/* a playfield as a row draws it */
typedef struct
{
    uint8_t enable, small, mode; /* mode: bit 0 row scroll, bit 1 column scroll */
    uint8_t flip_bits;           /* control1 bits 0-1: bit 15 of a tile flips it */
    uint8_t row_shift, col_shift;
    uint16_t scrollx, scrolly;
    uint32_t bank;
    const uint32_t *gfx;
    uint32_t ngfx;
    const uint8_t *empty;
    uint16_t colbase; /* the colour of pen 0 of colour 0 */
    const uint16_t *vram;
    const uint16_t *rs; /* the row (and column) scroll RAM */
    uint32_t w, h;
    /* per row of the map: a tile of it is not wholly transparent (all 1 when
     * not known); a transparent playfield passes over a line of a row
     * without one */
    uint8_t row_used[32];
} pf_t;

/* the four playfields: 0 the first chip's first (the text), 1 its second, 2
 * and 3 the second chip's */
static pf_t R2_RAM_DATA pfs[4];
static uint16_t ctrl_now[2][8];
static int change_next;

static int empty_bit(const uint8_t *bits, uint32_t i)
{
    return (bits[i >> 3] >> (i & 7)) & 1;
}

static void scan_empty(const uint32_t *gfx, uint32_t n, uint32_t words, uint8_t *bits)
{
    memset(bits, 0, n / 8);
    if (!gfx)
        return;
    for (uint32_t t = 0; t < n; t++)
    {
        uint32_t any = 0;
        for (uint32_t k = 0; k < words; k++)
            any |= gfx[t * words + k];
        if (!any)
            bits[t >> 3] |= (uint8_t)(1 << (t & 7));
    }
}

void r2_video_init(void)
{
}

void r2_video_reset(void)
{
    ntiles = 0;
    scan_empty((const uint32_t *)m.part[R2_P_CHARS], NCHARS, 8, empty_chars);
    scan_empty((const uint32_t *)m.part[R2_P_TILES1], NTILES1, 32, empty_tiles1);
    scan_empty((const uint32_t *)m.part[R2_P_TILES2], NTILES2, 32, empty_tiles2);
    scan_empty((const uint32_t *)m.part[R2_P_SPRITES], NSPRITES, 32, empty_sprites);
}

static void rebuild_palette(void)
{
    for (int i = 0; i < 2048; i++)
    {
        const unsigned b = m.pal[2 * i] & 0xff, g = m.pal[2 * i + 1] >> 8, r = m.pal[2 * i + 1] & 0xff;
        colours[i] = (uint16_t)((r >> 3) << 10 | (g >> 3) << 5 | (b >> 3));
    }
    m.palette_dirty = 0;
    m.stats.palette_rebuilds++;
}

static inline unsigned R2_HOT(map_index)(const pf_t *p, unsigned col, unsigned row);

/* playfield i from its chip's registers */
static void setup_pf(int i, const uint16_t *ctrl)
{
    pf_t *p = &pfs[i];
    const int chip = i >> 1, which = i & 1;
    const unsigned control0 = which ? ctrl[5] >> 8 : ctrl[5] & 0xff;
    const unsigned control1 = which ? ctrl[6] >> 8 : ctrl[6] & 0xff;
    const unsigned bankval = which ? ctrl[7] >> 8 : ctrl[7] & 0xff;
    p->enable = (control0 & 0x80) != 0;
    p->small = (control1 & 0x80) != 0;
    p->mode = (uint8_t)(((control1 & 0x40) ? 1 : 0) | ((control1 & 0x20) ? 2 : 0));
    p->flip_bits = (uint8_t)(control1 & 3);
    const unsigned style = (control0 >> 3) & 0xf;
    p->row_shift = (uint8_t)(style > 9 ? 9 : style);
    p->col_shift = (uint8_t)(3 + (control0 & 7));
    p->scrollx = ctrl[which ? 3 : 1];
    p->scrolly = ctrl[which ? 4 : 2];
    /* robocop2_bank_callback: chip 0's second playfield, both of chip 1 */
    p->bank = (chip == 1 || which == 1) ? (bankval & 0x30) << 8 : 0;
    if (p->small)
    {
        p->gfx = (const uint32_t *)m.part[R2_P_CHARS];
        p->ngfx = NCHARS;
        p->empty = empty_chars;
        p->w = 512;
        p->h = 256;
    }
    else
    {
        p->gfx = (const uint32_t *)m.part[chip ? R2_P_TILES2 : R2_P_TILES1];
        p->ngfx = chip ? NTILES2 : NTILES1;
        p->empty = chip ? empty_tiles2 : empty_tiles1;
        p->w = 1024;
        p->h = 512;
    }
    /* the gfx's palette base (tiles2: 512) and the playfield's colour bank */
    const unsigned gfxbase = (!p->small && chip) ? 512 : 0;
    static const uint8_t colbank[4] = {0x00, 0x10, 0x00, 0x30};
    p->colbase = (uint16_t)(gfxbase + colbank[i] * 16);
    p->vram = m.deco[chip].vram[which];
    p->rs = m.deco[chip].rowscroll[which];
    memset(p->row_used, 1, sizeof(p->row_used));
}

/* the rows of a playfield's map that hold a tile not wholly transparent, as
 * its registers are now (all 64 columns: the scroll may change during the
 * picture) */
static void scan_rows(pf_t *p)
{
    for (unsigned row = 0; row < 32; row++)
    {
        uint8_t used = 0;
        for (unsigned col = 0; col < 64 && !used; col++)
        {
            const unsigned t = p->vram[map_index(p, col, row)];
            uint32_t code = (t & 0xfff) + p->bank;
            if (p->ngfx & (p->ngfx - 1))
            {
                if (code >= p->ngfx)
                    code -= p->ngfx;
            }
            else
                code &= p->ngfx - 1;
            used = !empty_bit(p->empty, code);
        }
        p->row_used[row] = used;
    }
}

static void setup_all(void)
{
    for (int i = 0; i < 4; i++)
        setup_pf(i, ctrl_now[i >> 1]);
}

/* MAME's decospr draw_sprites with pri_callback, collected */
static void collect_sprites(void)
{
    const uint16_t *spr = m.sprbuf;
    int n = 0;
    for (int offs = 0; offs < 0x400; offs += 4)
    {
        const uint16_t y0 = spr[offs], x0 = spr[offs + 2];
        unsigned sprite = spr[offs + 1];
        if ((y0 & 0x1000) && (m.frame & 1))
            continue; /* flashing */
        const unsigned colour = (x0 >> 9) & 0x1f;
        static const uint8_t masks[4] = {0x00, 0xf0, 0xfc, 0xfc};
        const uint8_t mask = masks[x0 >> 14];
        const int fx = (y0 & 0x2000) != 0, fy = (y0 & 0x4000) != 0, w = (y0 & 0x0800) != 0;
        const int multi = (1 << ((y0 >> 9) & 3)) - 1;
        int x = x0 & 0x1ff, y = y0 & 0x1ff;
        if (x >= 320)
            x -= 512;
        if (y >= 256)
            y -= 512;
        y = 240 - y;
        x = 304 - x;
        sprite &= ~(unsigned)multi;
        int inc;
        if (fy)
            inc = -1;
        else
        {
            sprite += (unsigned)multi;
            inc = 1;
        }
        for (int k = multi; k >= 0; k--)
            for (int col = 0; col <= w; col++)
            {
                const int tx = col ? x - 16 : x, ty = y - 16 * k;
                const unsigned code =
                    ((sprite - (unsigned)(k * inc)) - (col ? (unsigned)(multi + 1) : 0)) % NSPRITES;
                /* off the picture (rows 8-247 of MAME's screen) or empty:
                 * nothing to draw */
                if (ty + 15 < 8 || ty >= 8 + R2_H || tx <= -16 || tx >= R2_W || empty_bit(empty_sprites, code))
                    continue;
                if (n >= MAX_TILES)
                    goto full;
                sprite_tile_t *t = &tiles[n++];
                t->code = (uint16_t)code;
                t->x = (int16_t)tx;
                t->y = (int16_t)ty;
                t->colour = (uint16_t)(768 + 16 * colour);
                t->flipx = (uint8_t)fx;
                t->flipy = (uint8_t)fy;
                t->mask = mask;
            }
    }
full:
    ntiles = n;
    m.stats.sprites_drawn += (uint32_t)n;
    if ((uint32_t)n > m.stats.max_sprite_tiles)
        m.stats.max_sprite_tiles = (uint32_t)n;

    /* into the bands, in the order they are drawn, leaving out the tiles
     * that are empty or off the picture */
    uint16_t count[BANDS];
    memset(count, 0, sizeof(count));
    memset(band_masked, 0, sizeof(band_masked));
    for (int k = 0; k < n; k++)
    {
        const sprite_tile_t *t = &tiles[k];
        const int r0 = t->y - 8, r1 = r0 + 15; /* picture rows */
        if (r1 < 0 || r0 >= R2_H || t->x <= -16 || t->x >= R2_W || empty_bit(empty_sprites, t->code))
            continue;
        for (int b = (r0 < 0 ? 0 : r0 / 16); b <= (r1 >= R2_H ? BANDS - 1 : r1 / 16); b++)
        {
            count[b]++;
            band_masked[b] |= t->mask;
        }
    }
    band_start[0] = 0;
    for (int b = 0; b < BANDS; b++)
        band_start[b + 1] = (uint16_t)(band_start[b] + count[b]);
    uint16_t fill[BANDS];
    for (int b = 0; b < BANDS; b++)
        fill[b] = band_start[b];
    for (int k = 0; k < n; k++)
    {
        const sprite_tile_t *t = &tiles[k];
        const int r0 = t->y - 8, r1 = r0 + 15;
        if (r1 < 0 || r0 >= R2_H || t->x <= -16 || t->x >= R2_W || empty_bit(empty_sprites, t->code))
            continue;
        for (int b = (r0 < 0 ? 0 : r0 / 16); b <= (r1 >= R2_H ? BANDS - 1 : r1 / 16); b++)
            band_tiles[fill[b]++] = (uint16_t)k;
    }
}

void r2_render_begin(void)
{
    R2_PROF_START(t0);
    if (m.palette_dirty)
        rebuild_palette();
    collect_sprites();
    memcpy(ctrl_now, m.ctrl_top, sizeof(ctrl_now));
    change_next = 0;
    setup_all();
    /* the transparent playfields' empty rows; a change of their registers
     * during the picture sets them back to unknown (setup_pf) */
    for (int i = 0; i < 3; i++)
        scan_rows(&pfs[i]);
    R2_PROF_ADD(6, t0);
}

/* the 16 nibbles of a row of 16 pixels mirrored */
static inline uint32_t rev8(uint32_t w)
{
    w = ((w & 0x0f0f0f0fu) << 4) | ((w >> 4) & 0x0f0f0f0fu);
    w = ((w & 0x00ff00ffu) << 8) | ((w >> 8) & 0x00ff00ffu);
    return (w << 16) | (w >> 16);
}

/* the tile at (col, row) of a playfield's map */
static inline unsigned R2_HOT(map_index)(const pf_t *p, unsigned col, unsigned row)
{
    if (p->small)
        return (col & 63) + ((row & 31) << 6);
    return (col & 0x1f) + ((row & 0x1f) << 5) + ((col & 0x20) << 5);
}

/* A tile word's line ty: its pixels (lo: 0-7, hi: 8-15; 8x8: hi 0), its
 * first colour; 0 when the tile is wholly transparent (its colour still
 * set, for an opaque playfield's pen 0). */
static inline int R2_HOT(tile_fetch)(const pf_t *p, unsigned t, unsigned ty, uint32_t *lo, uint32_t *hi,
                                     unsigned *colour)
{
    unsigned c = t >> 12;
    int fx = 0, fy = 0;
    if ((t & 0x8000) && p->flip_bits)
    {
        fx = p->flip_bits & 1;
        fy = (p->flip_bits >> 1) & 1;
        c &= 7;
    }
    *colour = p->colbase + c * 16;
    uint32_t code = (t & 0xfff) + p->bank;
    if (p->ngfx & (p->ngfx - 1))
    {
        if (code >= p->ngfx)
            code -= p->ngfx; /* 12288 tiles: one wrap at most (code < 0x4000) */
    }
    else
        code &= p->ngfx - 1;
    if (empty_bit(p->empty, code))
        return 0;
    if (p->small)
    {
        const uint32_t w = p->gfx[code * 8 + (fy ? 7 - ty : ty)];
        *lo = fx ? rev8(w) : w;
        *hi = 0;
    }
    else
    {
        const uint32_t *r = &p->gfx[code * 32 + (fy ? 15 - ty : ty) * 2];
        if (fx)
        {
            *lo = rev8(r[1]);
            *hi = rev8(r[0]);
        }
        else
        {
            *lo = r[0];
            *hi = r[1];
        }
    }
    return 1;
}

/* the source pixel (x, y) of a playfield, its pen in the tile's 16 or 0 */
static inline unsigned R2_HOT(pf_pixel)(const pf_t *p, unsigned sx, unsigned sy, unsigned *colour)
{
    const unsigned sh = p->small ? 3 : 4, ts = 1u << sh;
    uint32_t lo, hi;
    if (!tile_fetch(p, p->vram[map_index(p, sx >> sh, sy >> sh)], sy & (ts - 1), &lo, &hi, colour))
        return 0;
    const unsigned px = sx & (ts - 1);
    return ((px < 8 ? lo : hi) >> (4 * (px & 7))) & 15;
}

/* the 4 nibbles of the low 16 bits of x, each into the low nibble of a byte
 * (in order, the first in the lowest byte; the host and the board are
 * little-endian) */
static inline uint32_t spread4(uint32_t x)
{
    x = (x | (x << 8)) & 0x00ff00ffu;
    return (x | (x << 4)) & 0x0f0f0f0fu;
}

/* 8 pixels of a word of nibbles, the leftmost in the low one */
static inline void R2_HOT(put8_opaque)(uint16_t *d, uint32_t w, const uint16_t *pal)
{
    d[0] = pal[w & 15];
    d[1] = pal[(w >> 4) & 15];
    d[2] = pal[(w >> 8) & 15];
    d[3] = pal[(w >> 12) & 15];
    d[4] = pal[(w >> 16) & 15];
    d[5] = pal[(w >> 20) & 15];
    d[6] = pal[(w >> 24) & 15];
    d[7] = pal[w >> 28];
}

static inline void R2_HOT(put8_trans)(uint16_t *d, uint8_t *pr, uint32_t w, const uint16_t *pal, uint8_t pv)
{
    for (int k = 0; w; k++, w >>= 4)
    {
        const unsigned pen = w & 15;
        if (pen)
        {
            d[k] = pal[pen];
            if (pr)
                pr[k] |= pv;
        }
    }
}

/* One row of a playfield. opaque: every pixel; else pen 0 is transparent.
 * prio: when not NULL, OR'ed with `pv` where drawn. */
static void R2_HOT(pf_row)(const pf_t *p, int y, uint16_t *out, uint8_t *prio, uint8_t pv, int opaque)
{
    if (!p->enable)
        return;
    const unsigned hmask = p->h - 1, wmask = p->w - 1;
    const unsigned src_y = (unsigned)(p->scrolly + y + 8) & hmask;
    unsigned src_x = p->scrollx;
    if (p->mode & 1)
        src_x += p->rs[(src_y >> p->row_shift) & 0x1ff];
    src_x &= wmask;
    if (p->mode & 2)
    {
        /* column scroll: pixel by pixel (MAME's custom_tilemap_draw) */
        for (int x = 0; x < R2_W; x++)
        {
            const unsigned co = p->rs[0x200 + ((src_x & 0x1ff) >> p->col_shift)];
            unsigned colour = p->colbase;
            const unsigned pen = pf_pixel(p, src_x, (src_y + co) & hmask, &colour);
            if (pen || opaque)
            {
                out[x] = colours[colour + pen];
                if (prio)
                    prio[x] |= pv;
            }
            src_x = (src_x + 1) & wmask;
        }
        return;
    }
    const unsigned sh = p->small ? 3 : 4, ts = 1u << sh;
    const unsigned row = src_y >> sh, ty = src_y & (ts - 1);
    if (!opaque && !p->row_used[row & 31])
        return; /* every tile of the row wholly transparent */
    const unsigned rowbase = p->small ? (row & 31) << 6 : (row & 0x1f) << 5;
    int x = 0;
    while (x < R2_W)
    {
        const unsigned col = src_x >> sh, tx = src_x & (ts - 1);
        int len = (int)(ts - tx);
        if (len > R2_W - x)
            len = R2_W - x;
        const unsigned idx = p->small ? rowbase + (col & 63) : rowbase + (col & 0x1f) + ((col & 0x20) << 5);
        uint32_t lo = 0, hi = 0;
        unsigned colour;
        const int has = tile_fetch(p, p->vram[idx], ty, &lo, &hi, &colour);
        if (has || opaque)
        {
            if (!has)
                lo = hi = 0;
            uint16_t *d = out + x;
            uint8_t *pr = prio ? prio + x : NULL;
            const uint16_t *pal = &colours[colour];
            if (tx == 0 && len == (int)ts)
            {
                /* a whole tile */
                if (opaque)
                {
                    put8_opaque(d, lo, pal);
                    if (!p->small)
                        put8_opaque(d + 8, hi, pal);
                    if (pr)
                        for (int k = 0; k < len; k++)
                            pr[k] |= pv;
                }
                else
                {
                    if (lo)
                        put8_trans(d, pr, lo, pal, pv);
                    if (hi)
                        put8_trans(d + 8, pr ? pr + 8 : NULL, hi, pal, pv);
                }
            }
            else
            {
                /* the edges of the row */
                for (int k = 0; k < len; k++)
                {
                    const unsigned px = tx + (unsigned)k;
                    const unsigned pen = ((px < 8 ? lo : hi) >> (4 * (px & 7))) & 15;
                    if (pen || opaque)
                    {
                        d[k] = pal[pen];
                        if (pr)
                            pr[k] |= pv;
                    }
                }
            }
        }
        x += len;
        src_x = (src_x + (unsigned)len) & wmask;
    }
}

/* The second chip's two playfields as one of 8 bits a pixel (MAME's
 * tilemap_12_combine_draw with robocop2_mix_callback): both through the
 * first's scroll; drawn where either is not transparent, the pen the first's
 * pixel plus 16 times the second's, of colours 512-767. A tile column at a
 * time: the two maps' tiles at the same place. */
static void R2_HOT(combined_row)(int y, uint16_t *out, uint8_t *prio, uint8_t pv)
{
    const pf_t *a = &pfs[2], *b = &pfs[3];
    if (!a->enable || a->small)
        return;
    const unsigned src_y = (unsigned)(a->scrolly + y + 8) & 511;
    unsigned src_x = a->scrollx;
    if (a->mode & 1)
        src_x += a->rs[(src_y >> a->row_shift) & 0x1ff];
    src_x &= 1023;
    const uint16_t *pal = &colours[0x200];
    if (a->mode & 2)
    {
        for (int x = 0; x < R2_W; x++)
        {
            const unsigned sy = (src_y + a->rs[0x200 + ((src_x & 0x1ff) >> a->col_shift)]) & 511;
            unsigned ca, cb;
            const unsigned pa = pf_pixel(a, src_x, sy, &ca);
            const unsigned pb = b->small ? 0 : pf_pixel(b, src_x, sy, &cb);
            if (pa | pb)
            {
                out[x] = pal[(pb << 4) | pa];
                if (prio)
                    prio[x] |= pv;
            }
            src_x = (src_x + 1) & 1023;
        }
        return;
    }
    const unsigned row = src_y >> 4, ty = src_y & 15, rowbase = (row & 0x1f) << 5;
    int x = 0;
    while (x < R2_W)
    {
        const unsigned col = src_x >> 4, tx = src_x & 15;
        int len = (int)(16 - tx);
        if (len > R2_W - x)
            len = R2_W - x;
        const unsigned idx = rowbase + (col & 0x1f) + ((col & 0x20) << 5);
        uint32_t la = 0, ha = 0, lb = 0, hb = 0;
        unsigned ca, cb;
        const int hasa = tile_fetch(a, a->vram[idx], ty, &la, &ha, &ca);
        const int hasb = !b->small && tile_fetch(b, b->vram[idx], ty, &lb, &hb, &cb);
        if (!hasa)
            la = ha = 0;
        if (!hasb)
            lb = hb = 0;
        if (hasa || hasb)
        {
            uint16_t *d = out + x;
            uint8_t *pr = prio ? prio + x : NULL;
            /* the 16 pens of 8 bits: the first's pixel in the low nibble of
             * each byte, the second's in the high one */
            uint32_t pens[4];
            pens[0] = spread4(la & 0xffff) | spread4(lb & 0xffff) << 4;
            pens[1] = spread4(la >> 16) | spread4(lb >> 16) << 4;
            pens[2] = spread4(ha & 0xffff) | spread4(hb & 0xffff) << 4;
            pens[3] = spread4(hb >> 16) << 4 | spread4(ha >> 16);
            const uint8_t *pen = (const uint8_t *)pens;
            for (int k = 0; k < len; k++)
            {
                const unsigned v = pen[tx + (unsigned)k];
                if (v)
                {
                    d[k] = pal[v];
                    if (pr)
                        pr[k] |= pv;
                }
            }
        }
        x += len;
        src_x = (src_x + (unsigned)len) & 1023;
    }
}

static void R2_HOT(sprites_row)(int band, int y, uint16_t *out, const uint8_t *prio)
{
    const int sy = y + 8;
    const uint32_t *gfx = (const uint32_t *)m.part[R2_P_SPRITES];
    for (int k = band_start[band]; k < band_start[band + 1]; k++)
    {
        const sprite_tile_t *t = &tiles[band_tiles[k]];
        if (sy < t->y || sy >= t->y + 16)
            continue;
        unsigned ty = (unsigned)(sy - t->y);
        if (t->flipy)
            ty = 15 - ty;
        const uint32_t *row = &gfx[t->code * 32 + ty * 2];
        uint32_t lo = row[0], hi = row[1];
        if (t->flipx)
        {
            const uint32_t l2 = rev8(hi);
            hi = rev8(lo);
            lo = l2;
        }
        if (!(lo | hi))
            continue;
        const uint16_t *pal = &colours[t->colour];
        const int masked = t->mask && prio;
        if (!masked && t->x >= 0 && t->x <= R2_W - 16)
        {
            /* the whole tile on the picture, nothing to hide it */
            if (lo)
                put8_trans(out + t->x, NULL, lo, pal, 0);
            if (hi)
                put8_trans(out + t->x + 8, NULL, hi, pal, 0);
            continue;
        }
        for (int px = 0; px < 16; px++)
        {
            const int x = t->x + px;
            if (x < 0 || x >= R2_W)
                continue;
            const unsigned pen = ((px < 8 ? lo : hi) >> (4 * (px & 7))) & 15;
            if (!pen)
                continue;
            if (masked && ((t->mask >> prio[x]) & 1))
                continue;
            out[x] = pal[pen];
        }
    }
}

void R2_HOT(r2_render_rows)(uint16_t *fb, int stride, int y0, int y1)
{
    R2_PROF_START(t0);
    const unsigned pri = m.pri;
    const uint16_t bg = colours[0x200];
    uint8_t prio_buf[R2_W];
    for (int y = y0; y < y1; y++)
    {
        /* the registers of this line */
        int changed = 0;
        while (change_next < m.nchanges && m.changes[change_next].row <= y)
        {
            const r2_ctrl_change_t *c = &m.changes[change_next++];
            ctrl_now[c->chip][c->reg] = c->value;
            changed = 1;
        }
        if (changed)
            setup_all();

        uint16_t *out = fb + (y - y0) * stride;
        const int band = y / 16;
        uint8_t *prio = NULL;
        if (band_masked[band])
        {
            memset(prio_buf, 0, sizeof(prio_buf));
            prio = prio_buf;
        }
        for (int x = 0; x < R2_W; x++)
            out[x] = bg;
        R2_PROF_START(t1);
        if (!(pri & 4) && (r2_video_mask & 8))
            pf_row(&pfs[3], y, out, prio, 1, 1);
        if (pri & 8)
        {
            if (r2_video_mask & 2)
                pf_row(&pfs[1], y, out, prio, 2, 0);
            if (r2_video_mask & 4)
            {
                if (pri & 4)
                    combined_row(y, out, prio, 4);
                else
                    pf_row(&pfs[2], y, out, prio, 4, 0);
            }
        }
        else
        {
            if (r2_video_mask & 4)
            {
                if (pri & 4)
                    combined_row(y, out, prio, 2);
                else
                    pf_row(&pfs[2], y, out, prio, 2, 0);
            }
            if (r2_video_mask & 2)
                pf_row(&pfs[1], y, out, prio, 4, 0);
        }
        R2_PROF_ADD(9, t1);
        R2_PROF_START(t2);
        if (r2_video_mask & 16)
            sprites_row(band, y, out, prio);
        R2_PROF_ADD(6, t2);
        R2_PROF_START(t3);
        if (r2_video_mask & 1)
            pf_row(&pfs[0], y, out, NULL, 0, 0);
        R2_PROF_ADD(8, t3);
    }
    R2_PROF_ADD(4, t0);
}

/* the host harness's --layers: bit 0 the text, 1 the first chip's second
 * playfield, 2 the second chip's first (or the combined one), 3 its second,
 * 4 the sprites */
int r2_video_mask = 0x1f;
