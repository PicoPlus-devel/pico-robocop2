/*
 * The controllers onto the cabinet, shared by the board (main.cpp) and the
 * host harness, so that both behave the same:
 *
 *   d-pad        joystick (8-way)
 *   Y            button 1, shoot left   (the left face button)
 *   A            button 2, shoot right  (the right face button)
 *   B or X       button 3, jump         (the bottom and the top one)
 *   SELECT       coin, when released, unless another button was pressed
 *                while it was held (SELECT + START opens the settings menu)
 *   START        1 player start; START on the second controller: 2 players
 *   START + A    shows or hides the frame rate
 *
 * The second controller plays player 2; its SELECT inserts a coin in the
 * second slot, the same way. Rapid fire, when set for A: 4 frames pressed, 4
 * released.
 */
#ifndef R2_INPUT_H
#define R2_INPUT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pad buttons: those of io::GamePadState mapped by the board, the host's
 * keyboard (host_sdl.h uses the same bits). */
#define R2_PAD_A 0x001
#define R2_PAD_B 0x002
#define R2_PAD_X 0x004
#define R2_PAD_Y 0x008
#define R2_PAD_SELECT 0x010
#define R2_PAD_START 0x020
#define R2_PAD_UP 0x040
#define R2_PAD_DOWN 0x080
#define R2_PAD_LEFT 0x100
#define R2_PAD_RIGHT 0x200
#define R2_PAD_COIN 0x400   /* a coin key of its own (host: 5) */
#define R2_PAD_START2 0x800 /* a 2 player start key (host: 2) */

typedef struct
{
    uint32_t prev, prev2;
    int select_used, select2_used;
    int coin, coin2;
    int wait_release;
    uint32_t frame;
} r2_pads_t;

/* Clears the state; buttons held now count only once
 * released (after the settings menu, which returns with buttons still down). */
void r2_pads_reset(r2_pads_t *s);

/* One frame: the two controllers to R2_IN_* bits. *settings is set when
 * SELECT + START was pressed, *fps when START + A was. */
uint32_t r2_pads_map(r2_pads_t *s, uint32_t p1, uint32_t p2, int rapid_a, int *settings, int *fps);

#ifdef __cplusplus
}
#endif

#endif
