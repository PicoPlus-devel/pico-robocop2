/*
 * picoRoboCop2 - RoboCop 2 (Data East, 1991) for RP2350 boards with HSTX
 * video output and PSRAM.
 *
 * Boots the pico_shared framework, finds the ROM set on the SD card, and
 * runs the board (robocop2/) one frame per display frame. The core has no
 * Pico dependencies and is shared with the host harness in hosttest/; this
 * file wires it to the display, audio and controller drivers and to the
 * settings menu.
 *
 * Like the other arcade games of this family there is no ROM browser:
 *   - menu() is never called; only the settings menu (SELECT + START) is used.
 *   - the game is read from /roms/arcade/ROBOCOP2: MAME's zip, merged, or a
 *     split clone zip, as a zip or unzipped.
 *   - the machine's data (7.4 MB) is built in PSRAM at every start; a board
 *     without PSRAM shows a screen saying so.
 *
 * The picture is 320x240: it fills the canvas.
 *
 * The board runs at 384 MHz, as pico-salamander does: the 68000, the drawing
 * and the controllers on core0; the sound board (the HuC6280 and its chips)
 * on core1 between the display's interrupts, a frame behind, from the main
 * CPU's writes to it.
 *
 * Built from pico-robocop's main.cpp (from pico-system16's).
 */

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "pico/stdlib.h"
#include "pico/rand.h"
#include "hardware/vreg.h"
#include "hardware/watchdog.h"

#include "ff.h"
#include "tusb.h"

#include "FrensHelpers.h"
// pico-bootLoader attract mode may start this application (bootloader builds only, see
// pico_shared/attract.h), also on a board without PSRAM, where the games run from flash (see
// "The flash store"); a set too large for the board's flash is never picked, and with none
// that fits the application hands back to the loader at once.
FRENS_ATTRACT_DIRS("/roms/arcade/ROBOCOP2");
#include "FrensFonts.h"
#include "flashstore.h"
#include "gamepad.h"
#include "menu.h"
#include "menu_settings.h"
#include "nespad.h"
#include "settings.h"
#include "vumeter.h"
#include "wiipad.h"

#include "r2.h"
#include "r2_input.h"

#if !HSTX
#error "picoRoboCop2 needs a board with HSTX video output"
#endif

// 384 MHz at 1.35 V on every board: 8 x 48 MHz, so USB runs from PLL_SYS and
// PLL_USB is the 126 MHz HSTX clock (pico_shared's setClocksAndStartStdio).
// Fixed: the Overclock entry of the settings menu is not offered.
#define R2_CLOCKFREQ_KHZ 384000
#define R2_VOLTAGE VREG_VOLTAGE_1_35

// Must be a power of two (util::RingBuffer asserts it). It holds the audio
// cushion (see pushAudio()) plus a whole frame of 735 samples. The I2S ring of
// pico_shared is given the same size in CMakeLists.txt.
#define AUDIOBUFFERSIZE 2048

// The picture is drawn in bands of DRAW_BAND rows (see presentFrame()), in
// the middle of the canvas.
#define DRAW_BAND 16

#if FRENS_LCD
// HDMI reads a row just after it has been drawn; the SPI LCD (FRENS_LCD) reads
// the framebuffer at any moment, a column at a time. A band drawn straight into
// the framebuffer, layer by layer, would show half drawn there (little blocks
// without the layers in front), so on the LCD a band is drawn here and copied
// into the framebuffer in whole rows.
static uint16_t __attribute__((aligned(4))) bandBuf[DRAW_BAND * R2_W];
#endif
#define PIC_X ((SCREENWIDTH - R2_W) / 2)
#define PIC_Y ((SCREENHEIGHT - R2_H) / 2)

#define SAMPLERATE 44100
#define SAMPLES_PER_FRAME (SAMPLERATE / 60) // 735

#define ROMROOT "/roms/arcade"
#define SAVEDIR GAMESAVEDIR "/ROBOCOP2" // the game chosen last and the DIP switches
#define LASTSET_FILE SAVEDIR "/LASTSET.TXT"

// The menu of sets starts the one selected after this long without input.
#define CHOOSER_TIMEOUT_FRAMES (10 * 60)

// 1: print the time spent per part of a frame over the serial console every
// 5 seconds. For measuring a board.
#ifndef R2_FRAME_STATS
#define R2_FRAME_STATS 0
#endif

// Output gains in Q8 (256 = unity). The board's mix peaks at about half of
// full scale; the I2S DAC drives the amplifier or headphones directly and gets
// a quarter, as in pico-galagino.
#ifndef DVI_AUDIO_GAIN_Q8
#define DVI_AUDIO_GAIN_Q8 256
#endif
#ifndef EXT_AUDIO_GAIN_Q8
#define EXT_AUDIO_GAIN_Q8 64
#endif

// SRAM the core keeps for good: the main CPU's most read pages of program ROM
// (see r2_start). A fixed arena, so that its cost shows at link time, and the heap
// the drivers need is never taken.
#ifndef R2_ARENA_SIZE
#define R2_ARENA_SIZE (48 * 1024)
#endif

static int16_t audioBuf[2 * SAMPLES_PER_FRAME]; // stereo, interleaved
static bool audioPending = false;              // a frame's sound is made (or being made), not pushed yet

// The sound board on core1: core1 only feeds the display from DMA interrupts
// and runs a background task in between (pico_shared's
// video_output_set_background_task), so the sound board runs there, a frame
// at a time: core0 runs the main CPU's frame and posts its latch writes and
// interrupts, core1 makes the frame's sound, and core0 pushes it two frames
// later: the sound board takes up to 7 ms of a frame, and core0 must never
// wait for it at the start of a frame, when the display is to be fed.
extern "C" void video_output_set_background_task(void (*task)(void));

// What the board is showing.
enum class State
{
    NoSets,  // no SD card, no complete ROM set, or no PSRAM: what is missing
    Chooser, // both sets are there: which one
    Game,    // a set is running
    Failed,  // a set could not be started: the reason, until a button
};
static State state = State::NoSets;

static bool sdOk = false;
static int available[R2_SET_COUNT]; // per set: the variant that can be played, or -1
// Without PSRAM: a set complete on the card that needs more flash than the
// board has (each version), and what its smallest version needs, in KB. Such
// a set is not offered (pickVariant()).
static bool tooLarge[R2_SET_COUNT];
static uint32_t tooLargeKB[R2_SET_COUNT];
static uint32_t flashRoomKB; // the flash store's room
static int navailable = 0;
static r2_files_t probed[R2_SET_COUNT];
static int running = -1;
static bool showSettings = false;
static uint32_t fps = 0;
static uint64_t lastFrameUs = 0;
static r2_pads_t pads;

// ---------------------------------------------------------------------------
// Settings menu wiring.
//
// Positional, indexed by MenuSettingsIndex - append only, never reorder.
// 1 = shown, 0 = hidden, -1 = never shown. 0 and -1 differ only for Exit, Save/
// Restore state and Reset, which the in-game menu shows unless they are -1.
// C++ designated initializers may not skip members, so every entry up to the
// last one used is listed.
//
// Two tables: with both sets on the card "Quit game" returns to the set menu;
// with one there is nothing to quit to.
// ---------------------------------------------------------------------------
#define R2_VISIBILITY(canQuit)                                                            \
    {                                                                                     \
        [MOPT_EXIT_GAME] = (canQuit) ? 1 : -1, /* back to the set menu */                 \
        [MOPT_RESET_GAME] = 1,                                                            \
        [MOPT_REBOOT_TO_LOADER] = BOOTLOADER_BUILD, /* the bootloader's picker */         \
        [MOPT_SAVE_RESTORE_STATE] = -1,             /* no save states */                  \
        [MOPT_SCREENMODE] = 1,                                                            \
        [MOPT_SCANLINES] = 0, /* covered by the screen modes */                           \
        [MOPT_SCANLINE_TYPE] = 1,                                                         \
        [MOPT_FPS_OVERLAY] = 1,                                                           \
        [MOPT_AUDIO_ENABLE] = 1,                                                          \
        [MOPT_FRAMESKIP] = 0,                                                             \
        [MOPT_DISPLAY_MODE] = ENABLEDVI,                                                  \
        [MOPT_EXTERNAL_AUDIO] = EXT_AUDIO_IS_ENABLED,                                     \
        [MOPT_FONT_COLOR] = 0,                                                            \
        [MOPT_FONT_BACK_COLOR] = 0,                                                       \
        [MOPT_FRUITJAM_VUMETER] = ENABLE_VU_METER,                                        \
        [MOPT_FRUITJAM_VOLUME_CONTROL] = (HW_CONFIG == 8 || HW_CONFIG == 19),             \
        [MOPT_DMG_PALETTE] = 0,            /* Game Boy */                                 \
        [MOPT_BORDER_MODE] = 0,            /* Game Boy */                                 \
        [MOPT_RAPID_FIRE_ON_A] = 0,                                                       \
        [MOPT_RAPID_FIRE_ON_B] = 1,        /* NES B: shoot left */                        \
        [MOPT_AUTO_INSERT_FDS_DISK_A] = 0, /* Famicom Disk System */                      \
        [MOPT_AUTO_SWAP_FDS_DISK] = 0,     /* Famicom Disk System */                      \
        [MOPT_FDS_DISK_SWAP] = 0,          /* Famicom Disk System */                      \
        [MOPT_OVERCLOCK] = 0,              /* the clock is fixed (see above) */           \
        [MOPT_FM_AUDIO] = 0,               /* Master System YM2413 */                     \
        [MOPT_ENTER_BOOTSEL_MODE] = 1,                                                    \
        [MOPT_CONTROLLER_TEST] = 1,                                                       \
        [MOPT_RECENT_GAMES] = 0,  /* ROM browser only */                                  \
        [MOPT_USB_DRIVE_MODE] = 0, /* shown regardless: FRENS_FORCE_USB_MSC_IN_SETTINGS */ \
        [MOPT_CASSETTE] = 0,      /* TI-99/4A */                                          \
        [MOPT_DISK] = 0,          /* TI-99/4A */                                          \
        [MOPT_SERIAL_KEYBOARD] = 0, /* TI-99/4A */                                        \
        [MOPT_SPRITE_LIMIT] = 0,  /* NES */                                               \
        [MOPT_MENU_OVERSCAN] = 0, /* shown regardless: listed below the menu colors */    \
        [MOPT_GENESIS_PAD] = 0,   /* Genesis */                                           \
        [MOPT_NES_PALETTE] = 0,   /* NES */                                               \
        [MOPT_BUTTON_LAYOUT] = 1, /* NES or SNES: pads with four face buttons */          \
        [MOPT_TATE_MODE] = 0,     /* the games are horizontal */                          \
        [MOPT_DISABLE_PSRAM] = 2, /* in-game: the only menu there is */                            \
    }

int8_t g_settings_visibility_tm_quit[MOPT_COUNT] = R2_VISIBILITY(1);
int8_t g_settings_visibility_tm[MOPT_COUNT] = R2_VISIBILITY(0);

// The 8:7 modes stretch NES pixels; the board's are square-ish, so only the
// 1:1 modes are offered.
const uint8_t g_available_screen_modes_ct[] = {
    0, // SCANLINE_8_7
    0, // NOSCANLINE_8_7
    1, // SCANLINE_1_1
    1, // NOSCANLINE_1_1
};

// ---------------------------------------------------------------------------
// Framebuffer access: a contiguous 16-bit RGB555 buffer of 320x240 pixels.
// ---------------------------------------------------------------------------
static inline uint16_t *fbLine(int line)
{
    return hstx_getlineFromFramebuffer(line);
}

static inline uint16_t rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

// ---------------------------------------------------------------------------
// Text on the framebuffer, for the set menu, the error screens and the FPS
// overlay. pico_shared's putText() only works inside its own menus, but the
// 8x8 font is exported.
// ---------------------------------------------------------------------------
static void screenClear(uint16_t bg)
{
    for (int y = 0; y < SCREENHEIGHT; y++)
    {
        uint16_t *dst = fbLine(y);
        for (int x = 0; x < SCREENWIDTH; x++)
            dst[x] = bg;
    }
}

// col/row in 8x8 cells of the canvas (40x30); col < 0 centres the text.
static void screenText(int col, int row, const char *s, uint16_t fg, uint16_t bg)
{
    const int cols = SCREENWIDTH / FONT_CHAR_WIDTH;
    const int len = (int)strlen(s);
    if (col < 0)
        col = (len < cols) ? (cols - len) / 2 : 0;
    for (int i = 0; i < len && col + i < cols; i++)
    {
        char c = s[i];
        if (c < FONT_FIRST_ASCII || c >= FONT_FIRST_ASCII + FONT_N_CHARS)
            c = ' ';
        for (int line = 0; line < FONT_CHAR_HEIGHT; line++)
        {
            uint16_t *dst = fbLine(row * FONT_CHAR_HEIGHT + line) + (col + i) * FONT_CHAR_WIDTH;
            // leftmost pixel in the low bit
            char slice = getcharslicefrom8x8font(c, line);
            for (int bit = 0; bit < FONT_CHAR_WIDTH; bit++, slice >>= 1)
                *dst++ = (slice & 1) ? fg : bg;
        }
    }
}

#define SCR_BG rgb(0, 0, 0)
#define SCR_FG rgb(200, 200, 200)
#define SCR_HI rgb(255, 64, 64)
#define SCR_FILE rgb(255, 255, 255)

static void setDir(int set, char *buf, size_t n)
{
    snprintf(buf, n, ROMROOT "/%s", r2_sets[set].folder);
}

// No SD card, or no complete ROM set: the folders, and what is missing.
static void drawNoSetsScreen()
{
    char buf[48];
    int row = 1;

    screenClear(SCR_BG);
    screenText(-1, row++, "picoRoboCop2", SCR_HI, SCR_BG);
    row++;
    bool anyTooLarge = false;
    for (int s = 0; s < R2_SET_COUNT; s++)
        anyTooLarge |= tooLarge[s];
    if (!sdOk)
    {
        screenText(1, row++, "No SD card found.", SCR_HI, SCR_BG);
    }
    else if (anyTooLarge)
    {
        // without PSRAM: the set on the card is complete, but too large
        screenText(1, row++, "The game on the card needs more", SCR_HI, SCR_BG);
        snprintf(buf, sizeof(buf), "flash than this board has (%lu KB):", (unsigned long)flashRoomKB);
        screenText(1, row++, buf, SCR_HI, SCR_BG);
        row++;
        for (int s = 0; s < R2_SET_COUNT; s++)
            if (tooLarge[s])
            {
                snprintf(buf, sizeof(buf), "%s: %lu KB", r2_sets[s].title, (unsigned long)tooLargeKB[s]);
                screenText(3, row++, buf, SCR_FILE, SCR_BG);
            }
    }
    else
    {
        screenText(1, row++, "No complete ROM set found.", SCR_HI, SCR_BG);
        row++;
        screenText(1, row++, "Copy MAME's zips, as they are or", SCR_FG, SCR_BG);
        screenText(1, row++, "unzipped, each to its folder:", SCR_FG, SCR_BG);
        for (int s = 0; s < R2_SET_COUNT; s++)
        {
            snprintf(buf, sizeof(buf), "%s.zip -> %s", r2_sets[s].mameset, r2_sets[s].folder);
            screenText(3, row++, buf, SCR_FILE, SCR_BG);
        }
        screenText(1, row++, "in " ROMROOT, SCR_FG, SCR_BG);
        for (int s = 0; s < R2_SET_COUNT && row < 24; s++)
        {
            if (!probed[s])
                continue;
            // a set partly there: what it lacks
            const r2_set_info_t *si = &r2_sets[s];
            const int v = r2_variant_nearest((r2_set_id_t)s, probed[s]);
            const r2_files_t missing = r2_variant_files((r2_set_id_t)s, v) & ~probed[s];
            row++;
            snprintf(buf, sizeof(buf), "%s lacks:", si->folder);
            screenText(1, row++, buf, SCR_FG, SCR_BG);
            int shown = 0, n = 0;
            for (int i = 0; i < si->nfiles; i++)
            {
                if (!(missing & ((r2_files_t)1 << i)))
                    continue;
                n++;
                if (shown < 6 && row < 25)
                {
                    snprintf(buf, sizeof(buf), "  %s", si->files[i].name);
                    screenText(1, row++, buf, SCR_FILE, SCR_BG);
                    shown++;
                }
            }
            if (n > shown && row < 25)
            {
                snprintf(buf, sizeof(buf), "  ...and %d more", n - shown);
                screenText(1, row++, buf, SCR_FG, SCR_BG);
            }
        }
    }
    screenText(1, 26, "SELECT+START opens settings, which", SCR_HI, SCR_BG);
    screenText(1, 27, "can enter USB drive mode.", SCR_HI, SCR_BG);
}

// A set whose files looked complete could not be started.
static void drawFailedScreen(int set, const char *why)
{
    printf("%s could not be started: %s\n", r2_sets[set].title, why);
    char buf[48];
    screenClear(SCR_BG);
    snprintf(buf, sizeof(buf), "%s", r2_sets[set].folder);
    screenText(1, 2, buf, SCR_HI, SCR_BG);
    screenText(1, 4, "could not be started:", SCR_FG, SCR_BG);
    screenText(1, 6, why, SCR_FILE, SCR_BG);
    screenText(1, 27, "Press START to continue.", SCR_HI, SCR_BG);
}

// ---------------------------------------------------------------------------
// The set menu, when both sets are on the card (from pico-salamander).
// ---------------------------------------------------------------------------
static int chooserSel = 0;
static int chooserIdle = 0;
static bool chooserDrawn = false;
static uint32_t chooserPrev = ~0u; // last frame's buttons: held ones do not count

static int readLastSet()
{
    FIL *fil = (FIL *)Frens::f_malloc(sizeof(FIL));
    int set = 0;
    char c = '0';
    UINT br = 0;
    if (fil && f_open(fil, LASTSET_FILE, FA_READ) == FR_OK)
    {
        if (f_read(fil, &c, 1, &br) == FR_OK && br == 1 && c >= '0' && c < '0' + R2_SET_COUNT)
            set = c - '0';
        f_close(fil);
    }
    Frens::f_free(fil);
    return set;
}

static void writeLastSet(int set)
{
    if (!sdOk || readLastSet() == set)
        return;
#if FRENS_ATTRACT_APP
    if (Frens::attractActive())
        return; // attract mode's pick, not the player's
#endif
    f_mkdir(GAMESAVEDIR);
    f_mkdir(SAVEDIR);
    FIL *fil = (FIL *)Frens::f_malloc(sizeof(FIL));
    const char c = (char)('0' + set);
    UINT bw = 0;
    if (fil && f_open(fil, LASTSET_FILE, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK)
    {
        f_write(fil, &c, 1, &bw);
        f_close(fil);
    }
    Frens::f_free(fil);
}

static void drawChooser()
{
    char buf[48];
    if (!chooserDrawn)
    {
        screenClear(SCR_BG);
        screenText(-1, 4, "picoRoboCop2", SCR_HI, SCR_BG);
        screenText(-1, 22, "UP/DOWN chooses, A or START plays", SCR_FG, SCR_BG);
        chooserDrawn = true;
    }
    int row = 8;
    for (int s = 0; s < R2_SET_COUNT; s++)
    {
        if (available[s] < 0)
            continue;
        const bool sel = (s == chooserSel);
        snprintf(buf, sizeof(buf), "%c %s (%s)", sel ? '>' : ' ', r2_sets[s].title,
                 r2_sets[s].variant_name[available[s]]);
        screenText(2, row, buf, sel ? SCR_FILE : SCR_FG, SCR_BG);
        row += 2;
    }
    const int left = (CHOOSER_TIMEOUT_FRAMES - chooserIdle + 59) / 60;
    snprintf(buf, sizeof(buf), "Starts in %2d s", left);
    screenText(-1, 24, buf, SCR_FG, SCR_BG);
}

// ---------------------------------------------------------------------------
// ROM loading through FatFs
// ---------------------------------------------------------------------------
static int ffListDir(void *ctx, const char *dir, r2_dir_cb cb, void *arg)
{
    (void)ctx;
    DIR *d = (DIR *)Frens::f_malloc(sizeof(DIR));
    FILINFO *fno = (FILINFO *)Frens::f_malloc(sizeof(FILINFO));
    int ok = 0;
    if (d && fno && f_opendir(d, dir) == FR_OK)
    {
        ok = 1;
        while (f_readdir(d, fno) == FR_OK && fno->fname[0])
            cb(arg, fno->fname, (uint32_t)fno->fsize, (fno->fattrib & AM_DIR) ? 1 : 0);
        f_closedir(d);
    }
    Frens::f_free(fno);
    Frens::f_free(d);
    return ok;
}

static void *ffOpen(void *ctx, const char *path)
{
    (void)ctx;
    FIL *fil = (FIL *)Frens::f_malloc(sizeof(FIL));
    if (fil && f_open(fil, path, FA_READ) == FR_OK)
        return fil;
    Frens::f_free(fil);
    return nullptr;
}

static uint32_t ffSize(void *ctx, void *file)
{
    (void)ctx;
    return (uint32_t)f_size((FIL *)file);
}

static int ffReadAt(void *ctx, void *file, uint32_t ofs, void *buf, uint32_t len)
{
    (void)ctx;
    UINT br = 0;
    if (f_lseek((FIL *)file, ofs) != FR_OK || f_read((FIL *)file, buf, len, &br) != FR_OK)
        return -1;
    return (int)br;
}

static void ffClose(void *ctx, void *file)
{
    (void)ctx;
    f_close((FIL *)file);
    Frens::f_free(file);
}

// The loader's scratch buffers go where f_malloc puts them: PSRAM, or the SRAM
// heap on a board without.
static void *ffAlloc(void *ctx, uint32_t size)
{
    (void)ctx;
    return Frens::f_malloc(size);
}

static void ffFree(void *ctx, void *p)
{
    (void)ctx;
    Frens::f_free(p);
}

static const r2_io_t romIo = {nullptr, ffListDir, ffOpen, ffSize, ffReadAt, ffClose, ffAlloc, ffFree};

// ---------------------------------------------------------------------------
// Memory: the arena (SRAM) and PSRAM
// ---------------------------------------------------------------------------
static uint8_t __attribute__((aligned(4))) arena[R2_ARENA_SIZE];
static uint32_t arenaUsed = 0;

// What the core keeps in SRAM: from the arena, while it lasts.
static void *fastAlloc(uint32_t size)
{
    size = (size + 3) & ~3u;
    if (arenaUsed + size > sizeof(arena))
        return nullptr;
    void *p = arena + arenaUsed;
    arenaUsed += size;
    return p;
}

static void *psramAlloc(uint32_t size)
{
    return Frens::f_malloc(size);
}

static void psramFree(void *p)
{
    Frens::f_free(p);
}

// ---------------------------------------------------------------------------
// Before initAll(): no restart of picoRoboCop2 is a ROM picked in the browser
// (the SDK's watchdog_enable() mark, which initAll() takes for one).
// ---------------------------------------------------------------------------
static void clearRestartMark()
{
    watchdog_hw->scratch[4] = 0;
}

// ---------------------------------------------------------------------------
// The flash store (boards without PSRAM; pico_shared/flashstore.h).
//
// Without PSRAM a set's data is built in flash once, from the card, and the
// machine runs from it there, as from PSRAM. One set at a time: starting
// another copies that one over it. The copy runs while no set does, with the
// progress screen; besides the framebuffer it gets memory the port lends
// (the arena: the hot pages, made again when a set starts), and is followed
// by a restart that starts the set (FlashStore::restartToStart()).
// ---------------------------------------------------------------------------
static int startedAfterCopy = -1; // the set this boot started for, after its copy

// The flash store's description of a version (robocop2/r2_flash.c), on the
// stack of whoever needs it.
struct FlashSet
{
    fs_set_t s;
    r2_flash_ctx_t ctx;
    char dir[48];
};

static fs_set_t *flashSet(FlashSet &f, int set, int v)
{
    setDir(set, f.dir, sizeof(f.dir));
    r2_flash_set(&f.s, &f.ctx, (r2_set_id_t)set, v, &romIo, f.dir);
    return &f.s;
}

// Whether the store holds the version whole (checked once a boot).
static bool storeValid(int set, int v)
{
    FlashSet f;
    return FlashStore::room() && FlashStore::valid(flashSet(f, set, v));
}

// The version the store holds of the set, whole, or -1.
static int storeVariant(int set)
{
    for (int v = 0; v < r2_sets[set].nvariants; v++)
        if (storeValid(set, v))
            return v;
    return -1;
}

// The flash a version takes in the store.
static uint32_t storeNeed(int set, int v)
{
    FlashSet f;
    return fs_need(flashSet(f, set, v));
}

// Copies the version into the store (fs_result_t).
static int writeStore(int set, int v)
{
    const FlashStore::Region lend[] = {{arena, (uint32_t)sizeof(arena)}};
    FlashSet f;
    return FlashStore::write(flashSet(f, set, v), r2_sets[set].title, lend,
                             (int)(sizeof(lend) / sizeof(lend[0])));
}

// Without PSRAM: the first complete version that fits the flash store. A set
// whose every complete version needs more flash than the board has is not
// offered (tooLarge: the screen without sets says so).
static int pickVariant(int s, r2_files_t found)
{
    const int first = r2_variant_found((r2_set_id_t)s, found);
    if (FlashStore::usePsram() || first < 0)
        return first;
    uint32_t least = UINT32_MAX;
    for (int v = 0; v < r2_sets[s].nvariants; v++)
    {
        const r2_files_t want = r2_variant_files((r2_set_id_t)s, v);
        if ((found & want) != want)
            continue;
        const uint32_t need = storeNeed(s, v);
        if (need <= FlashStore::room())
            return v;
        if (need < least)
            least = need;
    }
    tooLarge[s] = true;
    tooLargeKB[s] = least / 1024;
    return -1;
}

// ---------------------------------------------------------------------------
// The sets that can be played: complete on the card
// ---------------------------------------------------------------------------
// The least flash a version of the set takes in the store.
static uint32_t storeLeast(int set)
{
    uint32_t least = UINT32_MAX;
    for (int v = 0; v < r2_sets[set].nvariants; v++)
    {
        const uint32_t need = storeNeed(set, v);
        if (need < least)
            least = need;
    }
    return least;
}

// Whether the set's folder is on the card.
static bool setFolderThere(int set)
{
    char dir[48];
    setDir(set, dir, sizeof(dir));
    FILINFO fno;
    return f_stat(dir, &fno) == FR_OK && (fno.fattrib & AM_DIR);
}

// The probe on the screen: a row per set, filled in as its files are looked
// for (reading the card can take seconds on some boards).
#define SCR_OK rgb(96, 255, 96)
#define SCR_DIM rgb(120, 120, 120)
#define PROBE_ROW 6 // the first set's row

static void drawProbeScreen()
{
    screenClear(SCR_BG);
    screenText(-1, 1, "picoRoboCop2", SCR_HI, SCR_BG);
    screenText(1, 3, "Looking for the games in " ROMROOT, SCR_FG, SCR_BG);
    if (!FlashStore::usePsram())
    {
        char buf[48];
        snprintf(buf, sizeof(buf), "No PSRAM: they run from flash (%lu KB)", (unsigned long)flashRoomKB);
        screenText(1, 4, buf, SCR_FG, SCR_BG);
    }
}

static void drawProbeRow(int set, const char *status, uint16_t fg)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "%-26.26s %-12.12s", r2_sets[set].title, status);
    screenText(1, PROBE_ROW + set, buf, fg, SCR_BG);
}

// The sets that can be played. Without PSRAM, the card is read only where it
// has to be (some boards read it slowly): the set in the flash store plays
// without the card, so its files are not looked for, and of a set no
// version of which fits the store only its folder is.
static void probeSets()
{
    char dir[48];
    navailable = 0;
    flashRoomKB = FlashStore::room() / 1024;
    drawProbeScreen();
    bool anyTooLarge = false;
    for (int s = 0; s < R2_SET_COUNT; s++)
    {
        available[s] = -1;
        probed[s] = 0;
        tooLarge[s] = false;
        drawProbeRow(s, "looking...", SCR_FG);
        const int stored = FlashStore::usePsram() ? -1 : storeVariant(s);
        if (stored >= 0)
            available[s] = stored;
        else if (!FlashStore::usePsram() && storeLeast(s) > FlashStore::room())
        {
            if (sdOk && setFolderThere(s))
            {
                tooLarge[s] = true;
                tooLargeKB[s] = storeLeast(s) / 1024;
            }
        }
        else if (sdOk)
        {
            setDir(s, dir, sizeof(dir));
            probed[s] = r2_probe((r2_set_id_t)s, &romIo, dir);
            available[s] = pickVariant(s, probed[s]);
        }
        if (available[s] >= 0)
        {
            tooLarge[s] = false;
            navailable++;
            printf("%-17s %s (%s)%s\n", r2_sets[s].title, r2_sets[s].variant_set[available[s]],
                   r2_sets[s].variant_name[available[s]], available[s] == stored ? ", in flash" : "");
            drawProbeRow(s, available[s] == stored ? "in flash" : "found", SCR_OK);
        }
        else if (tooLarge[s])
        {
            printf("%-17s not offered: needs %lu KB of flash, this board has %lu KB\n", r2_sets[s].title,
                   (unsigned long)tooLargeKB[s], (unsigned long)flashRoomKB);
            drawProbeRow(s, "too large", SCR_HI);
            anyTooLarge = true;
        }
        else
        {
            printf("%-17s not found (%d files of it)\n", r2_sets[s].title, __builtin_popcountll(probed[s]));
            drawProbeRow(s, "not found", SCR_DIM);
        }
    }
    if (anyTooLarge)
    {
        char buf[48];
        snprintf(buf, sizeof(buf), "too large: more than the %lu KB of flash", (unsigned long)flashRoomKB);
        screenText(1, PROBE_ROW + R2_SET_COUNT + 1, buf, SCR_HI, SCR_BG);
    }
}

// ---------------------------------------------------------------------------
// The DIP switches: rows of the settings menu while a set runs
// (menuSetEmulatorOptions in menu.h), kept in a file per set,
// GAMESAVEDIR/ROBOCOP2/<folder>.DIP, with a line per variant,
// "robocop2=bf 7f ff": DSW1, DSW2 and DSW3, in hex. Saving a change restarts the game,
// which then sees the switches from its start.
// ---------------------------------------------------------------------------
static void dipPath(char *buf, size_t n, int set)
{
    snprintf(buf, n, SAVEDIR "/%s.DIP", r2_sets[set].folder);
}

static const r2_dip_t *dips = nullptr;
static int ndips = 0;
// the rows the settings menu shows: pico_shared's menu holds at most
// MENU_MAX_EMULATOR_OPTIONS (dipOptions[] is that long); a switch beyond
// them would keep the value in the file, or its default (RoboCop 2's 12 all
// fit)
static int menuDips = 0;
static uint8_t dipPorts[R2_DIP_PORTS];
static bool dipsChanged = false;
static MenuEmulatorOption dipOptions[MENU_MAX_EMULATOR_OPTIONS];

// What the file holds per variant of the set; have[v]: it holds variant v.
static void readDipFile(int set, uint8_t ports[][R2_DIP_PORTS], bool *have)
{
    if (!sdOk)
        return;
    char path[48];
    dipPath(path, sizeof(path), set);
    char text[R2_MAX_VARIANTS * 24];
    UINT n = 0;
    FIL *fil = (FIL *)Frens::f_malloc(sizeof(FIL));
    if (fil && f_open(fil, path, FA_READ) == FR_OK)
    {
        if (f_read(fil, text, sizeof(text) - 1, &n) != FR_OK)
            n = 0;
        f_close(fil);
    }
    Frens::f_free(fil);
    text[n] = 0;
    for (char *line = strtok(text, "\r\n"); line; line = strtok(nullptr, "\r\n"))
    {
        char *p = strchr(line, '=');
        if (!p)
            continue;
        *p++ = 0;
        for (int v = 0; v < r2_sets[set].nvariants; v++)
        {
            if (strcmp(line, r2_sets[set].variant_set[v]))
                continue;
            uint8_t got[R2_DIP_PORTS];
            int i = 0;
            for (; i < R2_DIP_PORTS; i++)
            {
                char *end;
                const unsigned long x = strtoul(p, &end, 16);
                if (end == p || x > 0xff)
                    break;
                got[i] = (uint8_t)x;
                p = end;
            }
            if (i == R2_DIP_PORTS)
            {
                memcpy(ports[v], got, sizeof(got));
                have[v] = true;
            }
        }
    }
}

// The running variant's switches; the lines of the set's other variants stay.
static void saveDips()
{
    if (!sdOk)
        return;
    const r2_set_info_t *si = &r2_sets[running];
    uint8_t ports[R2_MAX_VARIANTS][R2_DIP_PORTS];
    bool have[R2_MAX_VARIANTS] = {};
    readDipFile(running, ports, have);
    memcpy(ports[available[running]], dipPorts, sizeof(dipPorts));
    have[available[running]] = true;

    char path[48];
    dipPath(path, sizeof(path), running);
    f_mkdir(GAMESAVEDIR);
    f_mkdir(SAVEDIR);
    FIL *fil = (FIL *)Frens::f_malloc(sizeof(FIL));
    if (fil && f_open(fil, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK)
    {
        for (int v = 0; v < si->nvariants; v++)
        {
            if (!have[v])
                continue;
            char line[32];
            const int n = snprintf(line, sizeof(line), "%s=%02x %02x %02x\n", si->variant_set[v],
                                   ports[v][R2_DIP_DSW1], ports[v][R2_DIP_DSW2], ports[v][R2_DIP_DSW3]);
            UINT bw;
            f_write(fil, line, n, &bw);
        }
        f_close(fil);
    }
    Frens::f_free(fil);
}

template <int K>
static int dipGet()
{
    return r2_dip_choice(&dips[K], dipPorts);
}

// Called for every row on SAVE, in order. The file is written at the last row,
// not when the menu returns: saving a change of Disable PSRAM restarts the
// board from within the menu.
template <int K>
static void dipSet(int choice)
{
    const uint8_t was = dipPorts[dips[K].port];
    r2_dip_select(&dips[K], dipPorts, choice);
    if (dipPorts[dips[K].port] != was)
        dipsChanged = true;
    if (K == menuDips - 1 && dipsChanged)
        saveDips();
}

// one per row the menu can hold (pico_shared's MENU_MAX_EMULATOR_OPTIONS,
// 12): RoboCop 2's 12 switches
static int (*const dipGets[])(void) = {
    dipGet<0>, dipGet<1>, dipGet<2>, dipGet<3>, dipGet<4>,  dipGet<5>,
    dipGet<6>, dipGet<7>, dipGet<8>, dipGet<9>, dipGet<10>, dipGet<11>,
};
static void (*const dipSets[])(int) = {
    dipSet<0>, dipSet<1>, dipSet<2>, dipSet<3>, dipSet<4>,  dipSet<5>,
    dipSet<6>, dipSet<7>, dipSet<8>, dipSet<9>, dipSet<10>, dipSet<11>,
};
static_assert(sizeof(dipGets) / sizeof(dipGets[0]) >= MENU_MAX_EMULATOR_OPTIONS, "a getter per menu row");
static_assert(sizeof(dipSets) / sizeof(dipSets[0]) >= MENU_MAX_EMULATOR_OPTIONS, "a setter per menu row");

// The rows of the variant just started, and the values kept for it. What the
// file holds that is not a choice of a row is left at its default.
static void startDips(int set, int variant)
{
    dips = r2_variant_dips((r2_set_id_t)set, variant, &ndips);
    dipsChanged = false;

    uint8_t defaults[R2_DIP_PORTS];
    r2_dip_defaults((r2_set_id_t)set, variant, defaults);
    memcpy(dipPorts, defaults, sizeof(dipPorts));

    uint8_t saved[R2_MAX_VARIANTS][R2_DIP_PORTS];
    bool have[R2_MAX_VARIANTS] = {};
    readDipFile(set, saved, have);
    menuDips = ndips < MENU_MAX_EMULATOR_OPTIONS ? ndips : MENU_MAX_EMULATOR_OPTIONS;
    for (int k = 0; k < ndips; k++)
    {
        const int choice = have[variant] ? r2_dip_choice(&dips[k], saved[variant]) : -1;
        if (choice >= 0)
            r2_dip_select(&dips[k], dipPorts, choice);
        if (k < menuDips)
            dipOptions[k] = {dips[k].label, dips[k].help, dips[k].count, dips[k].names,
                             r2_dip_choice(&dips[k], defaults), dipGets[k], dipSets[k]};
    }
    menuSetEmulatorOptions(dipOptions, menuDips);
    r2_set_dips(dipPorts);
}

// ---------------------------------------------------------------------------
// Starting a set
// ---------------------------------------------------------------------------
static void waitSound();

// The data of the set started last, when built in PSRAM: freed before another
// set is loaded (the machine is not running then).
static const uint8_t *psramParts[R2_P_COUNT];

static void freePsramParts()
{
    for (int p = 0; p < R2_P_COUNT; p++)
    {
        if (psramParts[p])
            psramFree((void *)psramParts[p]);
        psramParts[p] = nullptr;
    }
}

static void startSet(int set)
{
    const int v = available[set];
    char dir[48];
    setDir(set, dir, sizeof(dir));
    const uint8_t *parts[R2_P_COUNT];
    uint32_t sizes[R2_P_COUNT];
    const uint64_t t0 = Frens::time_us();
    waitSound(); // the sound board is not running on core1 while it is set up
    freePsramParts();
    if (FlashStore::usePsram())
    {
        const r2_files_t got = r2_load((r2_set_id_t)set, v, &romIo, dir, psramAlloc, psramFree, parts, sizes);
        if (got != r2_variant_files((r2_set_id_t)set, v))
        {
            drawFailedScreen(set, "Its files could not be read.");
            state = State::Failed;
            return;
        }
        for (int p = 0; p < R2_P_COUNT; p++)
            psramParts[p] = parts[p];
    }
    else
    {
        // from the flash store, copied there first if it does not hold the set
        if (!storeValid(set, v))
        {
            const uint32_t need = storeNeed(set, v);
            if (need > FlashStore::room())
            {
                char why[48];
                snprintf(why, sizeof(why), "It needs %lu KB of flash, has %lu.", (unsigned long)(need / 1024),
                         (unsigned long)(FlashStore::room() / 1024));
                drawFailedScreen(set, why);
                state = State::Failed;
                return;
            }
            // Copied for this start and still not there: copying again would
            // only restart the board over and over, wearing the flash.
            if (set == startedAfterCopy || !sdOk)
            {
                drawFailedScreen(set, set == startedAfterCopy ? "It could not be copied into flash."
                                                              : "Its files could not be read.");
                state = State::Failed;
                return;
            }
            const int r = writeStore(set, v);
            if (r != FS_OK)
            {
                drawFailedScreen(set, r == FS_FILES ? "Its files could not be read."
                                                    : "It could not be copied into flash.");
                state = State::Failed;
                return;
            }
            FlashStore::restartToStart(set); // see pico_shared/flashstore.h
        }
        FlashSet f;
        FlashStore::parts(flashSet(f, set, v), parts, sizes);
    }
    arenaUsed = 0;
    r2_start((r2_set_id_t)set, v, parts, sizes, fastAlloc, psramAlloc);
    startDips(set, v);
    r2_sound_reset();
    r2_render_begin();
    running = set;
    writeLastSet(set);
    printf("Started %s (%s) from %s in %lu ms; %lu bytes kept in SRAM\n", r2_sets[set].title,
           r2_sets[set].variant_set[v], FlashStore::usePsram() ? "PSRAM" : "flash",
           (unsigned long)((Frens::time_us() - t0) / 1000), (unsigned long)r2_fast_bytes());
    r2_pads_reset(&pads);
    state = State::Game;
}

static void enterChooser()
{
    running = -1;
    menuSetEmulatorOptions(nullptr, 0); // the DIP switches are those of a running set
    chooserIdle = 0;
    chooserDrawn = false;
    chooserPrev = ~0u;
    chooserSel = readLastSet();
    if (available[chooserSel] < 0)
        for (int s = 0; s < R2_SET_COUNT; s++)
            if (available[s] >= 0)
                chooserSel = s;
    r2_pads_reset(&pads);
    state = State::Chooser;
}

// Where the board goes after booting, when a game is quit, or after a
// failure.
static void enterSets()
{
    if (navailable == 0)
    {
        state = State::NoSets;
        drawNoSetsScreen();
    }
    else if (navailable == 1)
    {
        for (int s = 0; s < R2_SET_COUNT; s++)
            if (available[s] >= 0)
                startSet(s);
    }
    else
    {
#if FRENS_ATTRACT_APP
        // pico-bootLoader attract mode: a random set at once, no chooser
        if (Frens::attractActive())
        {
            int pick = (int)(get_rand_32() % (uint32_t)navailable);
            for (int s = 0; s < R2_SET_COUNT; s++)
                if (available[s] >= 0 && pick-- == 0)
                {
                    printf("Attract mode: set %d\n", s);
                    startSet(s);
                    return;
                }
        }
#endif
        enterChooser();
    }
}

// ---------------------------------------------------------------------------
// Audio: the frames' stereo samples to whichever sink is active.
//
// I2S, see pico-galagino's main.cpp (from pico-mooncresta): the ring keeps a
// cushion of AUDIO_CUSHION samples in front of each frame's burst, refilled
// with silence when the sink has drained, and a frame pushes one sample less
// or more when the level drifts. A frame's sound is pushed in parts while the
// next picture is drawn. HDMI: the data-island queue is clocked with the
// display and topped up by time (pushHdmiDue()). Runs from SRAM.
// ---------------------------------------------------------------------------
#define AUDIO_CUSHION 512   // ~12 ms
#define AUDIO_TRIM_BAND 192 // drift tolerated before a frame is trimmed

static inline int16_t applyGain(int x, int gainQ8)
{
    int32_t v = (x * gainQ8) >> 8;
    if (v > 32767)
        v = 32767;
    else if (v < -32768)
        v = -32768;
    return (int16_t)v;
}

static inline int ringQueued()
{
#if EXT_AUDIO_IS_ENABLED
    return I2S_AUDIO_RING_SIZE - 1 - EXT_AUDIO_GET_FREE();
#else
    return 0;
#endif
}

static inline void ringPut(int16_t l, int16_t r)
{
#if EXT_AUDIO_IS_ENABLED
    EXT_AUDIO_ENQUEUE_SAMPLE(l, r);
#else
    (void)l;
    (void)r;
#endif
}

#if R2_FRAME_STATS
static uint64_t audioSq; // the pushed samples' energy, for the loudness in the stats
static uint32_t audioN;
static uint32_t diLevelMin = UINT32_MAX, diLevelMax; // the HDMI audio queue at a push
#endif

// A frame's sound goes out in parts, between the bands of the picture (see
// presentFrame()): `first` and `last` mark a frame's first and last part. The
// I2S ring's drift trim is decided at the first and applied at the last.
static int pushTrim = 0; // -1: one sample less this frame, +1: one more

static void __noinline __not_in_flash_func(pushAudio)(const int16_t *buf, int n, bool first, bool last)
{
    const bool mute = !settings.flags.audioEnabled;
#if R2_FRAME_STATS
    for (int i = 0; i < 2 * n; i++)
        audioSq += (uint32_t)(buf[i] * buf[i]);
    audioN += (uint32_t)(2 * n);
#endif

    // the cushion and the drift trim, see above
    if (first)
    {
        const int queued = ringQueued();
        pushTrim = 0;
        if (queued < AUDIO_CUSHION / 4)
        {
            for (int i = queued; i < AUDIO_CUSHION; i++)
                ringPut(0, 0);
        }
        else if (queued > AUDIO_CUSHION + AUDIO_TRIM_BAND)
            pushTrim = -1;
        else if (queued < AUDIO_CUSHION - AUDIO_TRIM_BAND)
            pushTrim = 1;
    }
    const int repeat = last && pushTrim > 0;
    if (last && pushTrim < 0)
        n--;

    int16_t l = 0, r = 0;
    for (int i = 0; i < n; i++)
    {
        l = mute ? 0 : buf[2 * i];
        r = mute ? 0 : buf[2 * i + 1];
#if ENABLE_VU_METER
        if (settings.flags.enableVUMeter)
            addSampleToVUMeter((int16_t)((l + r) / 2));
#endif
        ringPut(applyGain(l, EXT_AUDIO_GAIN_Q8), applyGain(r, EXT_AUDIO_GAIN_Q8));
    }
    if (repeat)
        ringPut(applyGain(l, EXT_AUDIO_GAIN_Q8), applyGain(r, EXT_AUDIO_GAIN_Q8));
}

// The sound goes to the I2S ring (pushAudio(), a frame at a time) or to HDMI.
static inline bool extAudio()
{
#if EXT_AUDIO_IS_ENABLED
    return settings.flags.useExtAudio || Frens::isHeadPhoneJackConnected();
#else
    return false;
#endif
}

// HDMI: the data-island queue (256 packets of 4 samples, 23 ms) is drained
// with the display, and has no cushion to speak of. A frame at a time, it
// would run dry when the frames come irregularly: in the frameskip's
// every-other-picture mode a frame that draws takes the whole frame and the
// one after it starts late. So it is topped up by time instead, to
// HDMI_TARGET samples, often (after each band of the picture, while drawing
// waits for the display, after the game's frame): the longest stretch
// without a top-up is a frame of the 68000, up to about 15 ms where the demo
// play ends. Each frame's sound is taken as soon as it is made. pico_shared
// drops packets above HSTX_AUDIO_DI_HIGH_WATERMARK (200).
#define HDMI_TARGET 768 // 192 packets, 17.4 ms
// The sound and the display run at the same rate, so what is buffered (the
// queue and the frames made, not pushed yet) only grows when the queue runs
// dry: then it is given HDMI_DRY_CUSHION samples of silence, which stay as a
// margin for the frames' sound being made later or sooner (core1 starts on
// a frame's sound when the 68000 is done with the frame).
#define HDMI_DRY_CUSHION 352 // 8 ms
static const int16_t *hdmiSrc = nullptr; // the frame's sound being pushed, from hdmiPos on
static int hdmiPos = 0;

static void __not_in_flash_func(pushHdmi)(const int16_t *buf, int n)
{
    const bool mute = !settings.flags.audioEnabled;
#if R2_FRAME_STATS
    for (int i = 0; i < 2 * n; i++)
        audioSq += (uint32_t)(buf[i] * buf[i]);
    audioN += (uint32_t)(2 * n);
#endif
    for (int i = 0; i < n; i++)
    {
        const int16_t l = mute ? 0 : buf[2 * i], r = mute ? 0 : buf[2 * i + 1];
#if ENABLE_VU_METER
        if (settings.flags.enableVUMeter)
            addSampleToVUMeter((int16_t)((l + r) / 2));
#endif
        hstx_push_audio_sample(applyGain(l, DVI_AUDIO_GAIN_Q8), applyGain(r, DVI_AUDIO_GAIN_Q8));
    }
}

static const int16_t *hdmiNextFrame();
static void hdmiFrameDone();

static void __not_in_flash_func(pushHdmiDue)()
{
    if (extAudio())
        return;
#if R2_FRAME_STATS
    const uint32_t lvl = hstx_di_queue_get_level();
    if (lvl < diLevelMin)
        diLevelMin = lvl;
    if (lvl > diLevelMax)
        diLevelMax = lvl;
#endif
    if (hstx_di_queue_get_level() == 0)
    {
        for (int i = 0; i < HDMI_DRY_CUSHION; i++)
            hstx_push_audio_sample(0, 0);
    }
    for (;;)
    {
        const int level = (int)hstx_di_queue_get_level() * 4;
        if (level >= HDMI_TARGET)
            return;
        if (!hdmiSrc)
        {
            hdmiSrc = hdmiNextFrame();
            hdmiPos = 0;
            if (!hdmiSrc)
                return;
        }
        int n = HDMI_TARGET - level;
        if (n > SAMPLES_PER_FRAME - hdmiPos)
            n = SAMPLES_PER_FRAME - hdmiPos;
        pushHdmi(hdmiSrc + 2 * hdmiPos, n);
        hdmiPos += n;
        if (hdmiPos >= SAMPLES_PER_FRAME)
        {
            hdmiSrc = nullptr;
            hdmiFrameDone();
        }
    }
}

// ---------------------------------------------------------------------------
// The sound board on core1, see "The sound board on core1" above.
//
// Frames are handed over through SOUND_SLOTS slots, frame i in slot i mod
// SOUND_SLOTS, with three counters: core0 copies a frame's events into its
// slot and raises `posted`; core1 makes the sound of each frame posted and
// raises `done`; core0 pushes the sound of the frames done and raises
// `pushed`. core0 posts frame k at the end of its own work on it (about 10 ms
// into the frame) and pushes frame k-1 at the start of frame k+2: core1 has
// nearly two frames for each frame, while it also serves the display's
// interrupts, so core0 never has to wait for it. A slot is only written by
// core1 between its post and its sound being done, and by core0 otherwise.
// ---------------------------------------------------------------------------
#define SOUND_SLOTS 3
static bool soundOnCore1 = false;
static r2_event_t core1Events[SOUND_SLOTS][R2_MAX_EVENTS];
static int core1Nevents[SOUND_SLOTS];
static int16_t core1Audio[SOUND_SLOTS][2 * SAMPLES_PER_FRAME];
static volatile uint32_t soundPosted = 0, soundDone = 0;
static uint32_t soundPushed = 0; // core0's own

#if R2_FRAME_STATS
static void statsStartCounter();
#endif

static void __not_in_flash_func(soundTask)()
{
#if R2_FRAME_STATS
    static bool counting = false; // the cycle counter is per core
    if (!counting)
    {
        statsStartCounter();
        counting = true;
    }
#endif
    const uint32_t done = soundDone;
    if (done == soundPosted)
        return;
    __dmb();
    const int slot = done % SOUND_SLOTS;
#if R2_NO_SOUND_TEST
    // measuring: no sound board, to see what it costs core0 through the
    // shared XIP cache
    memset(core1Audio[slot], 0, sizeof(core1Audio[slot]));
#else
    r2_sound_frame(core1Events[slot], core1Nevents[slot], core1Audio[slot], SAMPLES_PER_FRAME);
#endif
    __dmb();
    soundDone = done + 1;
}

// Waits until core1 has made the sound of frames up to `frames`. A core1 that
// does not answer (it should within a frame) makes the sound go back to core0.
static void __not_in_flash_func(waitSoundDone)(uint32_t frames)
{
    const uint64_t t0 = Frens::time_us();
    while ((int32_t)(soundDone - frames) < 0)
    {
        if (Frens::time_us() - t0 > 100000)
        {
            printf("Sound on core1 does not answer: on core0 from now on\n");
            video_output_set_background_task(nullptr);
            soundOnCore1 = false;
            soundDone = soundPosted;
            break;
        }
        tight_loop_contents();
    }
    __dmb();
}

// core1 idle, nothing pending: before the sound board is reset or set up,
// and around the settings menu. The sound not pushed yet is dropped.
static void waitSound()
{
    hdmiSrc = nullptr;
    if (!soundOnCore1)
        return;
    waitSoundDone(soundPosted);
    soundPushed = soundPosted;
}

static void __not_in_flash_func(postSound)(const r2_event_t *events, int n)
{
    if (soundPosted - soundPushed >= SOUND_SLOTS)
    {
        // the slot is still taken (not pushed yet): drop that frame's sound
        waitSoundDone(soundPushed + 1);
        if (hdmiSrc == core1Audio[soundPushed % SOUND_SLOTS])
            hdmiSrc = nullptr; // HDMI was pushing it
        soundPushed++;
    }
    const int slot = soundPosted % SOUND_SLOTS;
    r2_event_t *dst = core1Events[slot];
    for (int i = 0; i < n; i++)
        dst[i] = events[i];
    core1Nevents[slot] = n;
    __dmb();
    soundPosted = soundPosted + 1;
}

// The sound to push at the start of a frame: two frames before the one posted
// last, or nothing when there is none yet.
static const int16_t *__not_in_flash_func(core1SoundToPush)()
{
    if (soundPosted - soundPushed < SOUND_SLOTS)
        return nullptr;
    waitSoundDone(soundPushed + 1);
    if (!soundOnCore1)
        return nullptr;
    const int16_t *audio = core1Audio[soundPushed % SOUND_SLOTS];
    soundPushed++;
    return audio;
}

// The sound of the frame just run: made here, or handed to core1.
static void __not_in_flash_func(makeSound)()
{
    const r2_event_t *events;
    const int n = r2_take_events(&events);
    if (soundOnCore1)
    {
        postSound(events, n);
        return;
    }
    r2_sound_frame(events, n, audioBuf, SAMPLES_PER_FRAME);
    audioPending = true;
}

// At the start of a frame: the sound of an earlier frame to the audio sinks.
// HDMI's next frame of sound: the oldest one made and not pushed yet, or
// none. Its slot stays taken (`pushed` is raised by hdmiFrameDone()) while it
// is pushed.
static const int16_t *__not_in_flash_func(hdmiNextFrame)()
{
    if (soundOnCore1)
    {
        if (soundDone == soundPushed)
            return nullptr;
        __dmb();
        return core1Audio[soundPushed % SOUND_SLOTS];
    }
    return audioPending ? audioBuf : nullptr;
}

static void __not_in_flash_func(hdmiFrameDone)()
{
    if (soundOnCore1)
        soundPushed++;
    else
        audioPending = false;
}

// The sound switched from HDMI to I2S (the headphone jack): the frame HDMI
// was pushing is dropped.
static void __not_in_flash_func(hdmiRelease)()
{
    if (hdmiSrc)
    {
        hdmiSrc = nullptr;
        hdmiFrameDone();
    }
}

// I2S: the sound to push in this frame, an earlier frame's, or none yet.
static const int16_t *__not_in_flash_func(frameSoundToPush)()
{
    if (soundOnCore1)
        return core1SoundToPush();
    if (!audioPending)
        return nullptr;
    audioPending = false;
    return audioBuf;
}

// I2S: part `part` of PUSH_PARTS of a frame's sound. In parts between the
// bands, so that the push does not hold up one band (see presentFrame()).
#define PUSH_PARTS 4
static void __not_in_flash_func(pushSoundPart)(const int16_t *audio, int part)
{
    const int a = SAMPLES_PER_FRAME * part / PUSH_PARTS, b = SAMPLES_PER_FRAME * (part + 1) / PUSH_PARTS;
    pushAudio(audio + 2 * a, b - a, part == 0, part == PUSH_PARTS - 1);
}

// The sound, in a frame that does not draw: HDMI topped up, or for I2S a
// frame's sound at once.
static void __not_in_flash_func(pushFrameSound)()
{
    if (!extAudio())
    {
        pushHdmiDue();
        return;
    }
    hdmiRelease();
    const int16_t *audio = frameSoundToPush();
    if (audio)
        for (int part = 0; part < PUSH_PARTS; part++)
            pushSoundPart(audio, part);
}

// ---------------------------------------------------------------------------
// Video: draw the picture from the machine's RAM as it is, plus the FPS
// digits. Called right after the frame pace returns, i.e. at the start of
// output VBLANK, before the next frame of the main CPU runs, so the
// single-buffered framebuffer is rewritten ahead of scan-out, band by band.
// The sprites and colours were prepared (r2_render_begin) at the end of the
// frame before, and an earlier frame's sound is pushed in four parts, after
// bands 1, 3, 5 and 7: nothing comes between the pace and the first rows,
// which the display reaches about 1.1 ms after the pace, and the push (1.25
// ms for the HDMI audio packets of a frame) is spread where the bands drawn
// are ahead of the display, so that no band waits for all of it. The borders above and below the
// picture are painted only when they need it.
// ---------------------------------------------------------------------------
static bool bordersValid = false;
static bool fpsShown = false;
static bool skipDraw = false; // the last frame ran late: this one is not drawn

// Frameskip. In a heavy stretch of play the 68000 (up to about 16,600
// instructions a frame) and the drawing do not fit a frame together. Left to
// lateness alone, pictures would be left out irregularly, and the late
// frames' bands would race the display. So after a late frame every other
// picture is drawn, regularly (the game still runs every frame), until a
// window of frames shows that every picture would fit again: the emulation
// and the drawing work (with the sound push) together under FIT_US on
// average. In that mode the pictures are drawn behind the display
// (presentFrame), so the frames that draw run late: that is expected there
// and does not count.
#define FIT_US 13500u
#define FIT_WINDOW 60
static bool halfRate = false;
static bool halfRateExit = false; // the window says the pictures fit again
static bool prevDrawn = false;
static uint32_t lastEmuUs = 0;
static bool drewThisFrame = false;
static uint32_t windowEmuSum = 0, windowDrawSum = 0, windowDrawn = 0, windowFrames = 0;

// Called at the end of a game frame: the frameskip's window.
static void frameskipUpdate(uint32_t drawUs)
{
    windowEmuSum += lastEmuUs;
    if (drewThisFrame)
    {
        windowDrawSum += drawUs;
        windowDrawn++;
    }
    if (++windowFrames >= FIT_WINDOW)
    {
        if (halfRate && windowDrawn && windowEmuSum / windowFrames + windowDrawSum / windowDrawn < FIT_US)
            halfRateExit = true; // at the next frame that is on time (paceFrame)
        windowFrames = 0;
        windowEmuSum = windowDrawSum = windowDrawn = 0;
    }
}

#if R2_FRAME_STATS
#include "hardware/structs/m33.h"
#include "hardware/structs/xip_ctrl.h"
#include "hardware/clocks.h"

// r2_internal.h's profiling: cycles per part of a frame, from the DWT cycle
// counter
extern "C" uint32_t r2_prof[13];

// Musashi's instruction hook (R2_M68K_PROFILE): the 68000's instructions,
// for the frame with the longest run
static uint32_t m68kInsns = 0;
extern "C" void __not_in_flash_func(r2_m68k_profile_hook)(unsigned int pc)
{
    (void)pc;
    m68kInsns++;
}
extern "C" uint32_t r2_m68k_spins;
extern "C" uint32_t __not_in_flash_func(r2_cycles)(void)
{
    return m33_hw->dwt_cyccnt;
}

static void statsStartCounter()
{
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
}

// A window of 300 game frames. Its frame rates are measured against the
// clock: the game frames run, the pictures drawn and the frames the display
// showed, from the time the window took. The printout itself blocks core0 for
// about 30 ms (stdio on the UART); the pacing is set back on the display
// afterwards, so it does not show as a late frame in the next window.
static struct
{
    uint32_t frames, emu_sum, emu_max, draw_sum, draw_max;
    uint32_t idle_sum, idle_min, late, skipped; // paceFrame(): the wait for the display
    uint32_t behind;                           // of the late frames: in the right display frame, too late to draw
    uint32_t torn;                             // bands finished after the display had passed them
    uint32_t run_max, post_max, begin_max, push_max; // the parts' longest, us
    uint32_t m68k_max, mcu_max, slow_max;            // of run_max's parts in one frame, us
    uint32_t max_insns, max_spins, med_insns;        // the 68000's instructions and spins skipped in its longest frame
    uint32_t dropped;                          // display frames the game did not run (lagging more than a frame)
    uint64_t t0;                               // the window's start
    uint32_t disp0;                            // the display's frame counter then
    uint32_t underruns0;                       // the HDMI audio underruns then
    uint32_t underruns60;                      // and after the window's first second
    uint32_t xip_emu_acc, xip_emu_miss, xip_draw_acc, xip_draw_miss; // XIP cache accesses and misses (both cores)
} stats = {0, 0, 0, 0, 0, 0, UINT32_MAX, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

static void paceFrame(bool init);
static inline uint32_t displayFrameCounter();

static void statsWindowStart()
{
    memset(&stats, 0, sizeof(stats));
    stats.idle_min = UINT32_MAX;
    stats.t0 = Frens::time_us();
    stats.disp0 = displayFrameCounter();
    stats.underruns0 = hstx_di_queue_get_underrun_count();
}

// x frames in us microseconds, as frames a second with two decimals
static void printRate(const char *what, uint32_t x, uint64_t us)
{
    const uint32_t r = us ? (uint32_t)(((uint64_t)x * 100000000ull + us / 2) / us) : 0;
    printf("%s %lu.%02lu", what, (unsigned long)(r / 100), (unsigned long)(r % 100));
}

// The last window's numbers, for the frame rate line on screen (the serial
// console is not always there): emulation, drawing and the sound board
// (core1) per frame, and the least time left, in tenths of ms.
static char statsLine[40];
// the frame rate shown on screen: the time between its passes in the window
static uint32_t overlayDtMin = UINT32_MAX, overlayDtMax, overlayPasses;

static void statsAdd(uint32_t emu, uint32_t draw)
{
    if (stats.t0 == 0)
        statsWindowStart();
    stats.emu_sum += emu;
    stats.draw_sum += draw;
    if (emu > stats.emu_max)
        stats.emu_max = emu;
    if (draw > stats.draw_max)
        stats.draw_max = draw;
    if (++stats.frames == 60)
        stats.underruns60 = hstx_di_queue_get_underrun_count();
    if (stats.frames == 300)
    {
        const uint64_t us = Frens::time_us() - stats.t0;
        const uint32_t underrunsEnd = hstx_di_queue_get_underrun_count();
        const uint32_t disp = displayFrameCounter() - stats.disp0;
        printRate("frame rate: game", stats.frames, us);
        printRate(", drawn", stats.frames - stats.skipped, us);
        printRate(", display", disp, us);
        printf(" fps; %lu display frames dropped (%lu frames in %lu ms)\n", (unsigned long)stats.dropped,
               (unsigned long)stats.frames, (unsigned long)(us / 1000));
        printf("  overlay: %lu passes, %lu to %lu us apart, shows %lu\n", (unsigned long)overlayPasses,
               (unsigned long)(overlayPasses ? overlayDtMin : 0), (unsigned long)overlayDtMax, (unsigned long)fps);
        overlayDtMin = UINT32_MAX;
        overlayDtMax = 0;
        overlayPasses = 0;
        if (stats.frames)
            printf("  xip a frame: emulate %lu accesses %lu misses, draw %lu accesses %lu misses\n",
                   (unsigned long)(stats.xip_emu_acc / stats.frames),
                   (unsigned long)(stats.xip_emu_miss / stats.frames),
                   (unsigned long)(stats.xip_draw_acc / stats.frames),
                   (unsigned long)(stats.xip_draw_miss / stats.frames));
        printf("frame stats: emulate %lu us (max %lu), draw %lu us (max %lu)\n",
               (unsigned long)(stats.emu_sum / stats.frames), (unsigned long)stats.emu_max,
               (unsigned long)(stats.draw_sum / stats.frames), (unsigned long)stats.draw_max);
        const uint32_t mhz = clock_get_hz(clk_sys) / 1000000;
        printf("  max us: 68000 %lu (its runs %lu, of it slow bus %lu; -- %lu), sound hand-off %lu, "
               "sprite set-up %lu, sound push %lu; the 68000's longest frame: %lu instructions, %lu spins skipped "
               "(a frame in the middle of the window: %lu)\n",
               (unsigned long)stats.run_max, (unsigned long)stats.m68k_max, (unsigned long)stats.slow_max,
               (unsigned long)stats.mcu_max, (unsigned long)stats.post_max, (unsigned long)stats.begin_max,
               (unsigned long)stats.push_max, (unsigned long)stats.max_insns, (unsigned long)stats.max_spins,
               (unsigned long)stats.med_insns);
        printf("  idle us: avg %lu min %lu, late frames %lu (%lu of them less than a frame), frames not drawn %lu, "
               "bands torn %lu\n",
               (unsigned long)(stats.idle_sum / stats.frames), (unsigned long)stats.idle_min,
               (unsigned long)stats.late, (unsigned long)stats.behind, (unsigned long)stats.skipped,
               (unsigned long)stats.torn);
        printf("  parts us: 68000 %lu (-- %lu), sound board %lu (YM2203 %lu, YM2151 %lu), draw %lu "
               "(playfields %lu, text %lu, sprites %lu; OKI6295s %lu)\n",
               (unsigned long)(r2_prof[0] / mhz / stats.frames), (unsigned long)(r2_prof[7] / mhz / stats.frames),
               (unsigned long)(r2_prof[1] / mhz / stats.frames),
               (unsigned long)(r2_prof[2] / mhz / stats.frames), (unsigned long)(r2_prof[3] / mhz / stats.frames),
               (unsigned long)(r2_prof[4] / mhz / stats.frames), (unsigned long)(r2_prof[9] / mhz / stats.frames),
               (unsigned long)(r2_prof[8] / mhz / stats.frames), (unsigned long)(r2_prof[6] / mhz / stats.frames),
               (unsigned long)(r2_prof[5] / mhz / stats.frames));
        {
            const uint32_t e = stats.emu_sum / stats.frames / 100, d = stats.draw_sum / stats.frames / 100;
            const uint32_t i = stats.idle_min / 100, so = r2_prof[1] / mhz / stats.frames / 100;
            const uint32_t t = r2_prof[9] / mhz / stats.frames / 100, p = r2_prof[6] / mhz / stats.frames / 100;
            snprintf(statsLine, sizeof(statsLine), "e%lu.%lu d%lu.%lu t%lu.%lu p%lu.%lu i%lu.%lu s%lu.%lu",
                     (unsigned long)(e / 10), (unsigned long)(e % 10), (unsigned long)(d / 10),
                     (unsigned long)(d % 10), (unsigned long)(t / 10), (unsigned long)(t % 10),
                     (unsigned long)(p / 10), (unsigned long)(p % 10), (unsigned long)(i / 10),
                     (unsigned long)(i % 10), (unsigned long)(so / 10), (unsigned long)(so % 10));
        }
        memset(r2_prof, 0, sizeof(uint32_t) * 13);
        const r2_stats_t *st = r2_stats();
        printf("  machine: pc %06lx/%04lx, sprites %lu, latch writes %lu, sound events max %lu, spins %lu, "
               "raster irqs %lu, splits %lu, audio rms %lu\n",
               (unsigned long)st->main_pc, (unsigned long)st->sound_pc, (unsigned long)st->sprites_drawn,
               (unsigned long)st->latch_writes, (unsigned long)st->max_events, (unsigned long)st->m68k_spins,
               (unsigned long)st->raster_irqs, (unsigned long)st->control_splits,
               (unsigned long)(audioN ? (uint32_t)__builtin_sqrt((double)audioSq / audioN) : 0));
        // The HDMI audio: packets the display wanted when the queue was empty
        // (heard as a gap), counted over the window (the printout itself
        // holds core0 for about two frames, which the display then misses;
        // see statsWindowStart), and the queue's level at a push
        // (the printout holds core0 for two frames, whose sound the queue
        // then lacks: underruns in the window's first second)
        printf("  hdmi audio: %lu underruns (%lu after the first second), queue at a push min %lu max %lu\n",
               (unsigned long)(underrunsEnd - stats.underruns0), (unsigned long)(underrunsEnd - stats.underruns60),
               (unsigned long)diLevelMin, (unsigned long)diLevelMax);
        diLevelMin = UINT32_MAX;
        diLevelMax = 0;
        audioSq = 0;
        audioN = 0;
        paceFrame(true); // the printout took ~30 ms: not the game's lateness
        statsWindowStart();
    }
}
#endif

static uint32_t lastDrawUs = 0;
static uint32_t lastDrawWorkUs = 0; // lastDrawUs without the waits for the display
static uint32_t drawWaited = 0;

// Where the display is. The frame counter advances at the start of the
// vertical sync (480p: line 10 of 525); the picture's row y is sent
// 2 + 33 + 2 * (PIC_Y + y) lines later. A frame that had to wait for the
// counter knows that moment exactly (frameStartUs); the frames after it are
// DISPLAY_FRAME_US apart (59.94 Hz, as measured on the Fruit Jam).
#define DISPLAY_FRAME_US 16683u
#define DISPLAY_LINE_NS ((DISPLAY_FRAME_US * 1000u) / 525u)
static inline uint32_t rowSentUs(int y) // after the frame's start
{
    return ((uint32_t)(2 + 33 + 2 * (PIC_Y + y)) * DISPLAY_LINE_NS) / 1000u;
}
static uint32_t frameStartUs = 0; // the start of the display frame being drawn
// The latest a picture may start drawing after its display frame began: the
// first band (the slowest ~1 ms) must be done before row 0 is sent.
#define DRAW_START_LIMIT_US 500u
// drawing behind the display: a band after the display has sent it, plus this
#define BEAM_MARGIN_US 30u

// The columns left and right of the picture.
static void paintBorders()
{
    const uint16_t black = rgb(0, 0, 0);
    for (int y = 0; y < SCREENHEIGHT; y++)
    {
        uint16_t *dst = fbLine(y);
        if (y < PIC_Y || y >= PIC_Y + R2_H)
        {
            for (int x = 0; x < SCREENWIDTH; x++)
                dst[x] = black;
            continue;
        }
        for (int x = 0; x < PIC_X; x++)
            dst[x] = black;
        for (int x = PIC_X + R2_W; x < SCREENWIDTH; x++)
            dst[x] = black;
    }
}

// The frame rate and the HSTX auto-resyncs since boot, over the top left of
// the picture (which fills the display): "60", and below it "R0" ("R" and a
// digit, "R+" from 10 on; the serial log gives the exact total with each
// resync). Drawn right after the first band, before the display reaches it
// (as pico-rastan).
static void drawFps()
{
    char s[3] = {(char)('0' + (fps / 10) % 10), (char)('0' + fps % 10), 0};
    screenText(0, 0, s, rgb(255, 255, 255), rgb(0, 0, 0));
#if FRENS_HDMI // the LCD (FRENS_LCD) has no resyncs
    const int n = get_video_output_resync_count();
    char r[3] = {'R', (char)(n < 10 ? '0' + n : '+'), 0};
    screenText(0, 1, r, rgb(255, 255, 255), rgb(0, 0, 0));
#endif
}

static void __noinline __not_in_flash_func(presentFrame)()
{
    if (state != State::Game)
    {
        pushFrameSound(); // the silence of the menus
        return;
    }
    const uint64_t t0 = Frens::time_us();
    const bool showFps = settings.flags.displayFrameRate;
    drawWaited = 0;

    if (!bordersValid || (fpsShown && !showFps))
    {
        paintBorders();
        bordersValid = true;
        skipDraw = false;
    }
    fpsShown = showFps;

    if (!skipDraw)
    {
        // In bands of rows, each complete (layers and sprites) before the
        // display, which started scanning the picture at the pace, reaches
        // it. Between the bands: an earlier frame's sound, in four parts.
        //
        // In the frameskip's every-other-picture mode, a picture takes about
        // as long to draw as the display takes to send it: drawn ahead of
        // the display it would be overtaken (torn). There each band is drawn
        // behind the display instead, once it has sent the band: this frame
        // still shows the last picture whole, the next one this picture,
        // whole (the display comes back to a band a frame later).
        const bool behind = halfRate;
        const bool ext = extAudio();
        if (ext)
            hdmiRelease();
        const int16_t *pushing = nullptr;
        uint32_t &waited = drawWaited;
        waited = 0;
        for (int y = 0; y < R2_H; y += DRAW_BAND)
        {
            if (behind)
            {
                const uint32_t sent = rowSentUs(y + DRAW_BAND) + BEAM_MARGIN_US, w0 = time_us_32();
                while (time_us_32() - frameStartUs < sent)
                {
                    if (!ext)
                        pushHdmiDue();
                    tight_loop_contents();
                }
                waited += time_us_32() - w0;
            }
#if FRENS_LCD
            r2_render_rows(bandBuf, R2_W, y, y + DRAW_BAND);
            for (int i = 0; i < DRAW_BAND; i++)
                memcpy(fbLine(PIC_Y + y + i) + PIC_X, bandBuf + i * R2_W, R2_W * sizeof(uint16_t));
#else
            r2_render_rows(fbLine(PIC_Y + y) + PIC_X, SCREENWIDTH, y, y + DRAW_BAND);
#endif
#if R2_FRAME_STATS
            if (!behind && time_us_32() - frameStartUs > rowSentUs(y))
                stats.torn++;
#endif
            if (y == 0 && showFps)
                drawFps();
            // the sound: HDMI topped up after every band; for I2S an earlier
            // frame's sound in parts, after bands 1, 3, 5 and 7
#if R2_FRAME_STATS
            const uint32_t p0 = time_us_32();
#endif
            const int band = y / DRAW_BAND;
            if (!ext)
                pushHdmiDue();
            else if (band & 1 && band < 2 * PUSH_PARTS)
            {
                if (band == 1)
                    pushing = frameSoundToPush();
                if (pushing)
                    pushSoundPart(pushing, band / 2);
            }
#if R2_FRAME_STATS
            const uint32_t pt = time_us_32() - p0;
            if (pt > stats.push_max)
                stats.push_max = pt;
#endif
        }
    }
    else
    {
        pushFrameSound();
#if R2_FRAME_STATS
        stats.skipped++;
#endif
    }
    lastDrawUs = (uint32_t)(Frens::time_us() - t0);
    lastDrawWorkUs = lastDrawUs - drawWaited;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

// One GPIO port's pad in io::GamePadState button bits; see pico-outrun's
// nespadGameBits() for why the pad type is read as "SNES or not".
static uint32_t nespadGameBits(uint16_t n, uint8_t type)
{
    typedef io::GamePadState::Button B;
    uint32_t b = 0;
    if (n & (1u << 2)) b |= B::SELECT;
    if (n & (1u << 3)) b |= B::START;
    if (n & (1u << 4)) b |= B::UP;
    if (n & (1u << 5)) b |= B::DOWN;
    if (n & (1u << 6)) b |= B::LEFT;
    if (n & (1u << 7)) b |= B::RIGHT;
    if (type != NESPAD_TYPE_SNES)
    {
        if (n & (1u << 0)) b |= B::A;
        if (n & (1u << 1)) b |= B::B;
    }
    else
    {
        if (n & (1u << 0)) b |= B::B;
        if (n & (1u << 1)) b |= B::Y;
        if (n & (1u << 8)) b |= B::A;
        if (n & (1u << 9)) b |= B::X;
    }
    return b;
}

// io::GamePadState buttons to r2_input.h's pad bits.
static uint32_t padBits(uint32_t b)
{
    typedef io::GamePadState::Button B;
    uint32_t p = 0;
    if (b & B::A) p |= R2_PAD_A;
    if (b & B::B) p |= R2_PAD_B;
    if (b & B::X) p |= R2_PAD_X;
    if (b & B::Y) p |= R2_PAD_Y;
    if (b & B::SELECT) p |= R2_PAD_SELECT;
    if (b & B::START) p |= R2_PAD_START;
    if (b & B::UP) p |= R2_PAD_UP;
    if (b & B::DOWN) p |= R2_PAD_DOWN;
    if (b & B::LEFT) p |= R2_PAD_LEFT;
    if (b & B::RIGHT) p |= R2_PAD_RIGHT;
    return p;
}

// The two players' controllers: *p1 and *p2 the pads' own buttons (coin,
// start, the menu), *g1 and *g2 by role, which the game plays (r2_pads_roles():
// the Button Layout setting applies to the pads with four face buttons).
// Player 1: the first USB pad, the first GPIO pad and the Wii pad; player 2:
// the second USB pad and the second GPIO pad.
static void readPads(uint16_t wii, uint32_t *p1, uint32_t *p2, uint32_t *g1, uint32_t *g2)
{
    typedef io::GamePadState::Button B;
    const int snesLayout = settings.flags.snesButtonLayout;
    uint32_t a = 0, b = 0, ga = 0, gb = 0;
    // One pad: its buttons, and the same by role.
    auto add = [snesLayout](uint32_t &p, uint32_t &g, uint32_t buttons, bool fourFaceButtons) {
        const uint32_t bits = padBits(buttons);
        p |= bits;
        g |= r2_pads_roles(bits, snesLayout && fourFaceButtons);
    };
    auto &gp = io::getCurrentGamePadState(0);
    if (gp.connected)
        add(a, ga, gp.buttons, gp.snesFaceButtons);
    auto &gp2 = io::getCurrentGamePadState(1);
    if (gp2.connected)
        add(b, gb, gp2.buttons, gp2.snesFaceButtons);
#if NES_PIN_CLK != -1
    add(a, ga, nespadGameBits(nespad_states_ext[0], nespad_padtype[0]), nespad_padtype[0] == NESPAD_TYPE_SNES);
#endif
#if NES_PIN_CLK_1 != -1
    add(b, gb, nespadGameBits(nespad_states_ext[1], nespad_padtype[1]), nespad_padtype[1] == NESPAD_TYPE_SNES);
#endif
    uint32_t w = 0;
    if (wii & (1u << 0)) w |= B::A;
    if (wii & (1u << 1)) w |= B::B;
    if (wii & (1u << 2)) w |= B::SELECT;
    if (wii & (1u << 3)) w |= B::START;
    if (wii & (1u << 4)) w |= B::UP;
    if (wii & (1u << 5)) w |= B::DOWN;
    if (wii & (1u << 6)) w |= B::LEFT;
    if (wii & (1u << 7)) w |= B::RIGHT;
    if (wii & (1u << 8)) w |= B::X;
    if (wii & (1u << 9)) w |= B::Y;
    add(a, ga, w, true); // the Wii Classic controller has four, as pico-infonesPlus takes it
    *p1 = a;
    *p2 = b;
    *g1 = ga;
    *g2 = gb;
}

// ---------------------------------------------------------------------------
// Wii Classic controller (I2C): started here before the game and retried
// about once a second while no pad answers. From pico-mooncresta.
// ---------------------------------------------------------------------------
#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
static void wiipadPoll()
{
    static int frames = 0;
    if (wiipad_is_connected() || ++frames < 60)
        return;
    frames = 0;
    wiipad_begin();
}
#endif

// ---------------------------------------------------------------------------
// Frame pacing: one game frame per displayed frame, from the display's frame
// counter (see pico-galagino's main.cpp). A frame that overruns a displayed
// frame is caught up by starting the next one at once, so no sound is lost,
// and the next picture is not drawn, which gives the time back; one more than
// a frame behind, the missed frames are dropped.
// ---------------------------------------------------------------------------
static inline uint32_t displayFrameCounter()
{
    return hstx_getframecounter();
}

#define PACE_PUSH_GUARD_US 600u // no HDMI top-up this close to a frame's start

static void paceFrame(bool init)
{
    static uint32_t target = 0;
    static uint32_t syncCount = 0, syncUs = 0; // the last display frame start seen as it happened
    static bool synced = false;
    if (init)
    {
        target = displayFrameCounter();
        skipDraw = false;
        synced = false;
        return;
    }
    target++;
    const int32_t lag = (int32_t)(displayFrameCounter() - target);
#if R2_FRAME_STATS
    const uint64_t w0 = Frens::time_us();
#endif
    skipDraw = false;
    if (lag < 0)
    {
        // HDMI is topped up while this waits (so that the top-up after the
        // first band, which has the least time to spare, is small), but not
        // close to the display frame's start, where the drawing begins
        const uint32_t due = syncUs + (target - syncCount) * DISPLAY_FRAME_US;
        while ((int32_t)(displayFrameCounter() - target) < 0)
        {
            if (synced && (int32_t)(due - time_us_32()) > (int32_t)PACE_PUSH_GUARD_US)
                pushHdmiDue();
            __compiler_memory_barrier(); // the counter is advanced by core1
        }
        frameStartUs = syncUs = time_us_32();
        syncCount = target;
        synced = true;
    }
    else if (lag > 0)
    {
        target = displayFrameCounter();
        skipDraw = true;
        synced = false;
#if R2_FRAME_STATS
        stats.late++;
        stats.dropped += (uint32_t)lag; // display frames without a game frame of their own
#endif
    }
    else
    {
        // The display frame this one was meant for has begun. Drawn now,
        // the picture would be overwritten while the display sends it (torn
        // lines), unless it began only just now.
        frameStartUs = syncUs + (target - syncCount) * DISPLAY_FRAME_US;
        if (!synced || time_us_32() - frameStartUs > DRAW_START_LIMIT_US)
        {
            skipDraw = true;
#if R2_FRAME_STATS
            stats.late++;
            stats.behind++;
#endif
        }
    }
    // the frameskip: a late frame starts the every-other-picture mode; in
    // it, the frame after one that drew does not draw. The mode ends on a
    // frame after one that did not draw: one that drew, behind the display,
    // took the whole frame, so the frame after it is late by design and
    // would start the mode again at once.
    if (halfRate && halfRateExit && !prevDrawn && !skipDraw)
    {
        halfRate = false;
        halfRateExit = false;
    }
    if (skipDraw && !halfRate)
    {
        halfRate = true;
        halfRateExit = false;
        windowFrames = 0;
        windowEmuSum = windowDrawSum = windowDrawn = 0;
    }
    else if (halfRate && prevDrawn)
        skipDraw = true;
    drewThisFrame = !skipDraw;
    prevDrawn = drewThisFrame;
#if R2_FRAME_STATS
    const uint32_t idle = (uint32_t)(Frens::time_us() - w0);
    stats.idle_sum += idle;
    if (idle < stats.idle_min)
        stats.idle_min = idle;
#endif
}

// ---------------------------------------------------------------------------
// Once per frame
// ---------------------------------------------------------------------------
static void processPerFrame()
{
    paceFrame(false);

    // The frame rate: the game's frames counted over a second. The time
    // between two frame starts would not do: with the frameskip, the frame
    // after a picture drawn behind the display starts at once, to catch up.
    if (settings.flags.displayFrameRate)
    {
        static uint64_t fpsStart = 0;
        static uint32_t fpsFrames = 0;
        uint64_t now = Frens::time_us();
        uint64_t dt = now - lastFrameUs;
        lastFrameUs = now;
        if (fpsStart == 0 || now - fpsStart > 3000000)
        {
            fpsStart = now; /* first pass, or back from a menu */
            fpsFrames = 0;
        }
        else if (++fpsFrames, now - fpsStart >= 1000000)
        {
            fps = (uint32_t)(((uint64_t)fpsFrames * 1000000 + (now - fpsStart) / 2) / (now - fpsStart));
            fpsStart = now;
            fpsFrames = 0;
        }
#if R2_FRAME_STATS
        if (dt < overlayDtMin)
            overlayDtMin = (uint32_t)dt;
        if (dt > overlayDtMax)
            overlayDtMax = (uint32_t)dt;
        overlayPasses++;
#endif
    }

#if R2_FRAME_STATS
    xip_ctrl_hw->ctr_acc = 0; // saturating counters: cleared before each part
    xip_ctrl_hw->ctr_hit = 0;
#endif
    presentFrame(); // and, after its second band, the sound of an earlier frame
#if R2_FRAME_STATS
    {
        const uint32_t a = xip_ctrl_hw->ctr_acc, h = xip_ctrl_hw->ctr_hit;
        stats.xip_draw_acc += a;
        stats.xip_draw_miss += a - h;
    }
#endif

    Frens::pollHeadPhoneJack();

#if ENABLE_VU_METER
    // Fruit Jam Button 2 toggles the VU meter, as in the sibling emulators.
    if (isVUMeterToggleButtonPressed())
    {
        settings.flags.enableVUMeter = !settings.flags.enableVUMeter;
        FrensSettings::savesettings();
        turnOffAllLeds();
    }
#endif

    nespad_read_start();
    Frens::blinkLed((displayFrameCounter() >> 5) & 1);
    nespad_read_finish();

    tuh_task();
    uint16_t wii = 0;
#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
    wiipadPoll();
    wii = wiipad_read(); // boards without the Wii port do not link wiipad at all
#endif

    uint32_t p1 = 0, p2 = 0, g1 = 0, g2 = 0;
    readPads(wii, &p1, &p2, &g1, &g2);
    int settingsCombo = 0, fpsToggle = 0;
    const uint32_t in = r2_pads_map(&pads, p1, p2, g1, g2, settings.flags.rapidFireOnB, &settingsCombo, &fpsToggle);
    if (fpsToggle)
        settings.flags.displayFrameRate = !settings.flags.displayFrameRate;
    if (settingsCombo)
        showSettings = true;

    if (showSettings)
    {
        showSettings = false;
        waitSound(); // core1 idle: Reset Game resets the sound board from here
        audioPending = false;
        g_settings_visibility =
            (state == State::Game && navailable > 1) ? g_settings_visibility_tm_quit : g_settings_visibility_tm;
        int rval = showSettingsMenu(true);

        // menu.cpp saves only down the SAVE path; `settings` only ever holds
        // committed values, so writing again can never persist a cancelled edit.
        FrensSettings::savesettings();
        scaleMode8_7_ = Frens::applyScreenMode(settings.screenMode);
        EXT_AUDIO_SETVOLUME(settings.fruitjamVolumeLevel);

        // Without a set there is nothing to return to. Reboot, so a set just
        // copied onto the card in USB drive mode is picked up.
        if (state == State::NoSets)
        {
            printf("Rebooting to look for the ROM sets again...\n");
            watchdog_reboot(0, 0, 0);
            while (true)
                tight_loop_contents();
        }
        if (state == State::Game)
        {
            const bool newDips = dipsChanged;
            dipsChanged = false;
            if (newDips)
                r2_set_dips(dipPorts);
            if (rval == 3 && navailable > 1) // Quit game: back to the set menu
                enterChooser();
            else if (rval == 5 || newDips) // Reset Game, or the DIP switches changed
            {
                r2_reset();
                r2_sound_reset();
                r2_render_begin();
            }
        }
        else if (state == State::Chooser)
        {
            chooserDrawn = false;
        }
        else if (state == State::Failed)
        {
            enterSets();
        }
        r2_pads_reset(&pads);
        bordersValid = false; // the menu drew over the whole screen
        paceFrame(true);
        lastFrameUs = Frens::time_us();
        return;
    }

    switch (state)
    {
    case State::Game:
    {
        const uint64_t t0 = Frens::time_us();
#if R2_FRAME_STATS
        const uint32_t q11 = r2_prof[11], q12 = r2_prof[12], q7 = r2_prof[7];
        const uint32_t spins0 = r2_m68k_spins;
        m68kInsns = 0;
#endif
#if R2_FRAME_STATS
        xip_ctrl_hw->ctr_acc = 0;
        xip_ctrl_hw->ctr_hit = 0;
#endif
        r2_run_frame(in);
#if R2_FRAME_STATS
        {
            const uint32_t a = xip_ctrl_hw->ctr_acc, h = xip_ctrl_hw->ctr_hit;
            stats.xip_emu_acc += a;
            stats.xip_emu_miss += a - h;
        }
#endif
#if R2_FRAME_STATS
        const uint32_t ta = time_us_32();
        {
            const uint32_t mhz = clock_get_hz(clk_sys) / 1000000;
            const uint32_t c68 = (r2_prof[11] - q11) / mhz, cs = (r2_prof[12] - q12) / mhz,
                           c51 = (r2_prof[7] - q7) / mhz;
            if (c68 > stats.m68k_max)
            {
                stats.m68k_max = c68;
                stats.max_insns = m68kInsns;
                stats.max_spins = r2_m68k_spins - spins0;
            }
            if (stats.frames == 150)
                stats.med_insns = m68kInsns;
            if (cs > stats.slow_max)
                stats.slow_max = cs;
            if (c51 > stats.mcu_max)
                stats.mcu_max = c51;
        }
#endif
        makeSound();
        pushHdmiDue(); // before the wait for the display (see HDMI_TARGET)
#if R2_FRAME_STATS
        const uint32_t tb = time_us_32();
#endif
        r2_render_begin(); // the next draw's sprites and colours, from this frame
        lastEmuUs = (uint32_t)(Frens::time_us() - t0);
        frameskipUpdate(lastDrawWorkUs);
#if R2_FRAME_STATS
        {
            const uint32_t tc = time_us_32(), run = ta - (uint32_t)t0, post = tb - ta, begin = tc - tb;
            if (run > stats.run_max)
                stats.run_max = run;
            if (post > stats.post_max)
                stats.post_max = post;
            if (begin > stats.begin_max)
                stats.begin_max = begin;
        }
        statsAdd((uint32_t)(Frens::time_us() - t0), lastDrawUs);
#else
        (void)t0;
#endif
        break;
    }
    case State::Chooser:
    {
        // silence: pushed as audioBuf, core1 making nothing
        memset(audioBuf, 0, sizeof(audioBuf));
        if (!soundOnCore1)
            audioPending = true;
        const uint32_t pushed = p1 & ~chooserPrev;
        chooserPrev = p1;
        if (p1)
            chooserIdle = 0;
        if (pushed & (R2_PAD_UP | R2_PAD_DOWN))
        {
            const int dir = (pushed & R2_PAD_UP) ? -1 : 1;
            int s = chooserSel;
            for (int k = 0; k < R2_SET_COUNT; k++)
            {
                s = (s + dir + R2_SET_COUNT) % R2_SET_COUNT;
                if (available[s] >= 0)
                    break;
            }
            chooserSel = s;
        }
        drawChooser();
        if ((pushed & (R2_PAD_A | R2_PAD_START)) || ++chooserIdle >= CHOOSER_TIMEOUT_FRAMES)
        {
            startSet(chooserSel);
            bordersValid = false;
            paceFrame(true);
        }
        break;
    }
    case State::Failed:
#if FRENS_ATTRACT_APP
        // Attract mode: the reason on screen for a few seconds, then the
        // loader's next application
        {
            static int attractFailedFrames = 0;
            if (Frens::attractActive() && ++attractFailedFrames >= 5 * 60)
                Frens::attractNext();
        }
#endif
        if (p1 & R2_PAD_START)
        {
            enterSets();
            bordersValid = false;
        }
        break;
    case State::NoSets:
#if FRENS_ATTRACT_APP
        if (Frens::attractActive())
            Frens::attractNext(); // nothing to show
#endif
        break;
    }

}

int main()
{
    // The clock is fixed (see R2_CLOCKFREQ_KHZ): with the two limits equal
    // there is nothing to choose; initAll() reconciles the setting with
    // FlashParams.
    Frens::setOverclockLimits(R2_CLOCKFREQ_KHZ, R2_CLOCKFREQ_KHZ, R2_VOLTAGE, R2_VOLTAGE);
    Frens::setClocksAndStartStdio(R2_CLOCKFREQ_KHZ, R2_VOLTAGE);

    printf("==========================================================================================\n");
    printf("picoRoboCop2 %s\n", SWVERSION);
    printf("Build date: %s %s\n", __DATE__, __TIME__);
    printf("HW_CONFIG=%d  HSTX=%d  CPU freq: %lu kHz\n", HW_CONFIG, HSTX, (unsigned long)(clock_get_hz(clk_sys) / 1000));
    printf("==========================================================================================\n");

#if R2_FRAME_STATS
    statsStartCounter();
#endif
    FrensSettings::initSettings(FrensSettings::ARCADE);
    r2_init(R2_FMT_RGB555, SAMPLERATE);

    // No ROM is ever selected through the browser; the sets are read below.
    char dummyRom[FF_MAX_LFN];
    dummyRom[0] = 0;
    clearRestartMark();
    sdOk = Frens::initAll(dummyRom, R2_CLOCKFREQ_KHZ, 0, 0, AUDIOBUFFERSIZE, false, true);

    if (sdOk)
    {
        // loadsettings() inside initAll resets every setting when
        // settings.currentDir does not exist. There is no ROM browser to
        // create it, so make it (FR_EXIST later on is fine) and load again.
        f_mkdir("/roms");
        f_mkdir(ROMROOT);
        for (int s = 0; s < R2_SET_COUNT; s++)
        {
            char dir[48];
            setDir(s, dir, sizeof(dir));
            f_mkdir(dir);
        }
        FrensSettings::loadsettings();
    }
    // All arcade games share /settings_ARC.dat and with it currentDir. Keep it
    // at /roms/arcade, which every arcade game creates.
    strcpy(settings.currentDir, ROMROOT);
    g_settings_visibility = g_settings_visibility_tm;
    g_available_screen_modes = g_available_screen_modes_ct;
    if (!g_available_screen_modes[static_cast<int>(settings.screenMode)])
        settings.screenMode = ScreenMode::NOSCANLINE_1_1;
    scaleMode8_7_ = Frens::applyScreenMode(settings.screenMode);
    // Apply the saved DAC volume now; otherwise it only takes effect after the
    // settings menu has been opened and closed. No-op without a TLV320.
    EXT_AUDIO_SETVOLUME(settings.fruitjamVolumeLevel);

#if WII_PIN_SDA >= 0 and WII_PIN_SCL >= 0
    // after initAll(), so after the DAC: see wiipadPoll()
    if (!wiipad_is_connected())
        wiipad_begin();
#endif

    video_output_set_background_task(soundTask);
    soundOnCore1 = true;
    printf("Sound board on core1\n");

    printf("PSRAM: %s\n", Frens::isPsramEnabled()
                               ? (FlashStore::usePsram() ? "yes" : "yes, not used (FRENS_FLASH_STORE_TEST)")
                               : "no: the game runs from flash");
    FlashStore::open();
    probeSets();
    startedAfterCopy = FlashStore::takeRestartStart();
    if (startedAfterCopy >= R2_SET_COUNT)
        startedAfterCopy = -1;
    enterSets();

    paceFrame(true);
    lastFrameUs = Frens::time_us();
    while (true)
        processPerFrame();
}
