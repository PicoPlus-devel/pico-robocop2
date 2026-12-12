/*
 * The controllers onto the cabinet; see r2_input.h. From pico-salamander's
 * sal_input.c (after pico-1943's c1943_input.c).
 */
#include "r2_input.h"

#include "r2.h"

/* A coin switch is a pulse: held this many frames. */
#define COIN_FRAMES 6

void r2_pads_reset(r2_pads_t *s)
{
    s->prev = s->prev2 = ~0u;
    s->select_used = s->select2_used = 1;
    s->coin = s->coin2 = 0;
    s->wait_release = 1;
}

uint32_t r2_pads_roles(uint32_t pad, int snes_layout)
{
    if (snes_layout)
        return pad;
    uint32_t r = pad & ~(uint32_t)(R2_PAD_A | R2_PAD_B | R2_PAD_Y);
    if (pad & R2_PAD_B)
        r |= R2_PAD_Y;
    if (pad & R2_PAD_A)
        r |= R2_PAD_B;
    if (pad & R2_PAD_Y)
        r |= R2_PAD_A;
    return r;
}

/* One player's buttons by role (r2_pads_roles()) to the cabinet's: button 1
 * shoots left, button 2 shoots right, button 3 jumps. */
static uint32_t player(uint32_t pad, int rapid, int rapid_phase)
{
    uint32_t in = 0;
    if (pad & R2_PAD_RIGHT)
        in |= R2_IN_RIGHT;
    if (pad & R2_PAD_LEFT)
        in |= R2_IN_LEFT;
    if (pad & R2_PAD_DOWN)
        in |= R2_IN_DOWN;
    if (pad & R2_PAD_UP)
        in |= R2_IN_UP;
    if ((pad & R2_PAD_Y) && (!rapid || rapid_phase))
        in |= R2_IN_B1;
    if (pad & (R2_PAD_B | R2_PAD_X))
        in |= R2_IN_B3;
    if (pad & R2_PAD_A)
        in |= R2_IN_B2;
    return in;
}

uint32_t r2_pads_map(r2_pads_t *s, uint32_t p1, uint32_t p2, uint32_t g1, uint32_t g2, int rapid, int *settings,
                     int *fps)
{
    const uint32_t combo = R2_PAD_SELECT | R2_PAD_START;
    const uint32_t pushed = p1 & ~s->prev;
    s->frame++;
    *settings = (p1 & combo) == combo && (s->prev & combo) != combo;
    *fps = (p1 & R2_PAD_START) && (pushed & R2_PAD_A);

    if (p1 & R2_PAD_SELECT)
    {
        if (p1 & ~(uint32_t)R2_PAD_SELECT)
            s->select_used = 1;
    }
    else if (s->prev & R2_PAD_SELECT)
    {
        if (!s->select_used)
            s->coin = COIN_FRAMES;
        s->select_used = 0;
    }
    if (pushed & R2_PAD_COIN)
        s->coin = COIN_FRAMES;
    /* the second controller's SELECT: a coin in the second slot */
    if (p2 & R2_PAD_SELECT)
    {
        if (p2 & ~(uint32_t)R2_PAD_SELECT)
            s->select2_used = 1;
    }
    else if (s->prev2 & R2_PAD_SELECT)
    {
        if (!s->select2_used)
            s->coin2 = COIN_FRAMES;
        s->select2_used = 0;
    }
    s->prev = p1;
    s->prev2 = p2;

    if (s->wait_release)
    {
        s->wait_release = (p1 | p2) != 0;
        s->coin = s->coin2 = 0;
        return 0;
    }

    uint32_t in = 0;
    if (s->coin > 0)
    {
        s->coin--;
        in |= R2_IN_COIN1;
    }
    if (s->coin2 > 0)
    {
        s->coin2--;
        in |= R2_IN_COIN2;
    }
    if (p1 & R2_PAD_SELECT)
        return in; /* a modifier combination, not game input */
    if (p2 & R2_PAD_SELECT)
        p2 = g2 = 0; /* the same on the second controller */

    const int rapid_phase = (s->frame & 4) != 0;
    if ((p1 & R2_PAD_START) && !(p1 & R2_PAD_A))
        in |= R2_IN_START1;
    if ((p2 & R2_PAD_START) || (p1 & R2_PAD_START2))
        in |= R2_IN_START2;
    /* while START is held, A toggles the frame rate: the face buttons, which
     * may play A on another role, do not play */
    if (p1 & R2_PAD_START)
        g1 &= ~(uint32_t)(R2_PAD_A | R2_PAD_B | R2_PAD_X | R2_PAD_Y);
    in |= player(g1, rapid, rapid_phase);
    in |= R2_IN_P2(player(g2, rapid, rapid_phase));
    return in;
}
