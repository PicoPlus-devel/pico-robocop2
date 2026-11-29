/*
 * The ROM sets, from MAME's dataeast/cninja.cpp (license BSD-3-Clause, Bryan
 * McPhail). The files are found by size and CRC32 (romload.c), so their
 * names are only for messages.
 *
 * RoboCop 2: MAME's robocop2 (Euro/Asia v0.10) and its clones robocop2u (US
 * v0.10), robocop2ua (US v0.05) and robocop2j (Japan v0.11), in that order of
 * preference: they differ in the 68000's program only. The priority PROM of
 * the set is not needed.
 *
 * A file that versions share is listed once, for all of them: the loader
 * matches by CRC and would otherwise find the same file twice. MAME's merged
 * robocop2.zip holds every version (the clones in subfolders); a split or
 * non-merged set holds one.
 *
 * The DIP switches start at MAME's defaults. A menu offers the coinage and
 * the game's own switches, but not the flipped picture.
 */
#include "r2.h"

#define N(a) (uint8_t)(sizeof(a) / sizeof((a)[0]))

#define V0 0x001
#define V1 0x002
#define V2 0x004
#define V3 0x008

/* Generated from MAME's ROM_START blocks: ROM_LOAD16_BYTE files go to the
 * even or odd region at half their offset; ROM_CONTINUE puts a file's second
 * half at `cont`. */
static const r2_romfile_t files_robocop2[] = {
    {"go-01-1.h1", 0xab5356c0, 0x20000, R2_R_MAIN_EVEN, 0x40000, 0x00000, 0},
    {"go-05-1.h3", 0xce21bda5, 0x20000, R2_R_MAIN_ODD, 0x40000, 0x00000, 0},
    {"go-00.f1", 0xa93369ea, 0x20000, R2_R_MAIN_EVEN, 0x60000, 0x00000, 0},
    {"go-04.f3", 0xee2f6ad9, 0x20000, R2_R_MAIN_ODD, 0x60000, 0x00000, 0},
    {"gp-09.k13", 0x4a4e0f8d, 0x10000, R2_R_SOUND, 0x00000, 0x00000, 0},
    {"gp10-1.y6", 0xd25d719c, 0x10000, R2_R_CHARS_ODD, 0x00000, 0x00000, 0},
    {"gp11-1.z6", 0x030ded47, 0x10000, R2_R_CHARS_EVEN, 0x00000, 0x00000, 0},
    {"mah-04.z4", 0x9b6ca18c, 0x80000, R2_R_TILES1, 0x00000, 0x80000, 0},
    {"mah-03.y4", 0x37894ddc, 0x80000, R2_R_TILES1, 0x40000, 0xc0000, 0},
    {"mah-01.z1", 0x26e0dfff, 0x80000, R2_R_TILES2, 0x00000, 0xc0000, 0},
    {"mah-00.y1", 0x7bd69e41, 0x80000, R2_R_TILES2, 0x40000, 0x100000, 0},
    {"mah-02.a1", 0x328a247d, 0x80000, R2_R_TILES2, 0x80000, 0x140000, 0},
    {"mah-08.y12", 0x88d310a5, 0x80000, R2_R_SPRITES, 0x00000, 0x00000, 0},
    {"mah-09.z12", 0xa58c43a7, 0x80000, R2_R_SPRITES, 0x80000, 0x00000, 0},
    {"mah-10.a12", 0x14b770da, 0x80000, R2_R_SPRITES, 0x100000, 0x00000, 0},
    {"mah-05.y9", 0x6773e613, 0x80000, R2_R_SPRITES, 0x180000, 0x00000, 0},
    {"mah-06.z9", 0x27a8808a, 0x80000, R2_R_SPRITES, 0x200000, 0x00000, 0},
    {"mah-07.a9", 0x526f4190, 0x80000, R2_R_SPRITES, 0x280000, 0x00000, 0},
    {"gp-08.j13", 0x365183b1, 0x20000, R2_R_OKI1, 0x00000, 0x00000, 0},
    {"mah-11.f13", 0x642bc692, 0x80000, R2_R_OKI2, 0x00000, 0x00000, 0},
    {"gq-03.k1", 0xa7e90c28, 0x20000, R2_R_MAIN_EVEN, 0x00000, 0x00000, V0},
    {"gq-07.k3", 0xd2287ec1, 0x20000, R2_R_MAIN_ODD, 0x00000, 0x00000, V0},
    {"gq-02.j1", 0x6777b8a0, 0x20000, R2_R_MAIN_EVEN, 0x20000, 0x00000, V0 | V1},
    {"gq-06.j3", 0xe11e27b5, 0x20000, R2_R_MAIN_ODD, 0x20000, 0x00000, V0},
    {"gp03-3.k1", 0xc016a84b, 0x20000, R2_R_MAIN_EVEN, 0x00000, 0x00000, V1},
    {"gp07-3.k3", 0x54c541ae, 0x20000, R2_R_MAIN_ODD, 0x00000, 0x00000, V1},
    {"gp06-3.j3", 0x73b8cf96, 0x20000, R2_R_MAIN_ODD, 0x20000, 0x00000, V1},
    {"robo03.k1", 0xf4c96cc9, 0x20000, R2_R_MAIN_EVEN, 0x00000, 0x00000, V2},
    {"robo07.k3", 0x11e53a7c, 0x20000, R2_R_MAIN_ODD, 0x00000, 0x00000, V2},
    {"robo02.j1", 0xfa086a0d, 0x20000, R2_R_MAIN_EVEN, 0x20000, 0x00000, V2},
    {"robo06.j3", 0x703b49d0, 0x20000, R2_R_MAIN_ODD, 0x20000, 0x00000, V2},
    {"go-03-1.k1", 0x52506608, 0x20000, R2_R_MAIN_EVEN, 0x00000, 0x00000, V3},
    {"go-07-1.k3", 0x739cda17, 0x20000, R2_R_MAIN_ODD, 0x00000, 0x00000, V3},
    {"go-02-1.j1", 0x48c0ace9, 0x20000, R2_R_MAIN_EVEN, 0x20000, 0x00000, V3},
    {"go-06-1.j3", 0x41abec87, 0x20000, R2_R_MAIN_ODD, 0x20000, 0x00000, V3},
}; /* 35 files */

#define DIP_HELP(text) text ". Saving restarts game"
#define DIP(label, text, port, mask, names, values) {label, DIP_HELP(text), port, mask, N(values), names, values}

/* DATAEAST_COINAGE */
static const char *const coin_names[] = {"3 coins, 1 credit", "2 coins, 1 credit", "1 coin, 1 credit",
                                         "1 coin, 2 credits", "1 coin, 3 credits", "1 coin, 4 credits",
                                         "1 coin, 5 credits", "1 coin, 6 credits"};
static const uint8_t coin_a_values[] = {0x00, 0x01, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02};
static const uint8_t coin_b_values[] = {0x00, 0x08, 0x38, 0x30, 0x28, 0x20, 0x18, 0x10};
static const char *const lives_names[] = {"1", "2", "3", "4"};
static const uint8_t lives_values[] = {0x01, 0x00, 0x03, 0x02};
static const char *const time_names[] = {"400 seconds", "300 seconds", "200 seconds", "100 seconds"};
static const uint8_t time_values[] = {0x08, 0x0c, 0x04, 0x00};
static const char *const health_names[] = {"17", "24", "33", "40"};
static const uint8_t health_values[] = {0x00, 0x10, 0x30, 0x20};
static const char *const off_on_names[] = {"Off", "On"};
static const uint8_t continue_values[] = {0x00, 0x40};
static const uint8_t demo_values[] = {0x80, 0x00};
static const char *const bullets_names[] = {"Least", "Less", "Normal", "More"};
static const uint8_t bullets_values[] = {0x00, 0x01, 0x03, 0x02};
static const char *const movement_names[] = {"Slow", "Normal", "Fast", "Fastest"};
static const uint8_t movement_values[] = {0x08, 0x0c, 0x04, 0x00};
static const char *const strength_names[] = {"Less", "Normal", "More", "Most"};
static const uint8_t strength_values[] = {0x20, 0x30, 0x10, 0x00};
static const char *const weapon_names[] = {"Normal", "Fast"};
static const uint8_t weapon_values[] = {0x40, 0x00};
static const uint8_t gameover_values[] = {0x80, 0x00};

static const r2_dip_t dips_robocop2[] = {
    DIP("Coin A", "Coin slot 1", R2_DIP_DSW1, 0x07, coin_names, coin_a_values),
    DIP("Coin B", "Coin slot 2", R2_DIP_DSW1, 0x38, coin_names, coin_b_values),
    DIP("Lives", "Lives at start", R2_DIP_DSW2, 0x03, lives_names, lives_values),
    DIP("Time", "Time for a stage", R2_DIP_DSW2, 0x0c, time_names, time_values),
    DIP("Health", "Health at start", R2_DIP_DSW2, 0x30, health_names, health_values),
    DIP("Continues", "Continue a game", R2_DIP_DSW2, 0x40, off_on_names, continue_values),
    DIP("Demo sounds", "Sound in attract", R2_DIP_DSW2, 0x80, off_on_names, demo_values),
    DIP("Bullets", "Bullets of the gun", R2_DIP_DSW3, 0x03, bullets_names, bullets_values),
    DIP("Enemy movement", "Enemy speed", R2_DIP_DSW3, 0x0c, movement_names, movement_values),
    DIP("Enemy strength", "Enemy toughness", R2_DIP_DSW3, 0x30, strength_names, strength_values),
    DIP("Enemy weapon speed", "Enemy shot speed", R2_DIP_DSW3, 0x40, weapon_names, weapon_values),
    DIP("Game over message", "Text at game over", R2_DIP_DSW3, 0x80, off_on_names, gameover_values),
};

const r2_set_info_t r2_sets[R2_SET_COUNT] = {
    [R2_SET_ROBOCOP2] =
        {
            .title = "RoboCop 2",
            .folder = "ROBOCOP2",
            .mameset = "robocop2",
            .variant_set = {"robocop2", "robocop2u", "robocop2ua", "robocop2j"},
            .variant_name = {"Euro/Asia v0.10", "US v0.10", "US v0.05", "Japan v0.11"},
            .nvariants = 4,
            .files = files_robocop2,
            .nfiles = N(files_robocop2),
            .region_size =
                {
                    [R2_R_MAIN_EVEN] = 0x80000,
                    [R2_R_MAIN_ODD] = 0x80000,
                    [R2_R_SOUND] = 0x10000,
                    [R2_R_CHARS_EVEN] = 0x10000,
                    [R2_R_CHARS_ODD] = 0x10000,
                    [R2_R_TILES1] = 0x100000,
                    [R2_R_TILES2] = 0x180000,
                    [R2_R_SPRITES] = 0x300000,
                    [R2_R_OKI1] = 0x40000,
                    [R2_R_OKI2] = 0x80000,
                },
            .dips = dips_robocop2,
            .ndips = N(dips_robocop2),
            /* SW1: 1 coin 1 credit both, not flipped, the unused switch off;
             * SW2: 3 lives, 300 seconds, health 33, continues, demo sounds
             * on; SW3: all normal, no game over message */
            .dsw = {0xbf, 0x7f, 0xff},
        },
};

const r2_dip_t *r2_variant_dips(r2_set_id_t set, int variant, int *count)
{
    (void)variant;
    *count = r2_sets[set].ndips;
    return r2_sets[set].dips;
}

void r2_dip_defaults(r2_set_id_t set, int variant, uint8_t *ports)
{
    (void)variant;
    for (int p = 0; p < R2_DIP_PORTS; p++)
        ports[p] = r2_sets[set].dsw[p];
}

int r2_dip_choice(const r2_dip_t *d, const uint8_t *ports)
{
    for (int c = 0; c < d->count; c++)
        if ((ports[d->port] & d->mask) == d->values[c])
            return c;
    return -1;
}

void r2_dip_select(const r2_dip_t *d, uint8_t *ports, int choice)
{
    ports[d->port] = (uint8_t)((ports[d->port] & ~d->mask) | d->values[choice]);
}

r2_files_t r2_variant_files(r2_set_id_t set, int v)
{
    const r2_set_info_t *s = &r2_sets[set];
    r2_files_t m = 0;
    for (int i = 0; i < s->nfiles; i++)
        if (!s->files[i].variants || (s->files[i].variants & (1u << v)))
            m |= (r2_files_t)1 << i;
    return m;
}

int r2_variant_found(r2_set_id_t set, r2_files_t found)
{
    for (int v = 0; v < r2_sets[set].nvariants; v++)
    {
        const r2_files_t need = r2_variant_files(set, v);
        if ((found & need) == need)
            return v;
    }
    return -1;
}

int r2_variant_nearest(r2_set_id_t set, r2_files_t found)
{
    int best = 0, best_missing = 1000;
    for (int v = 0; v < r2_sets[set].nvariants; v++)
    {
        const r2_files_t missing = r2_variant_files(set, v) & ~found;
        const int n = __builtin_popcountll(missing);
        if (n < best_missing)
        {
            best_missing = n;
            best = v;
        }
    }
    return best;
}
