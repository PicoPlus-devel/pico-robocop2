/*
 * Host harness for the RoboCop 2 core: loads a set through the same loader as
 * the firmware, runs it, dumps frames as PPM and the audio as WAV, or plays
 * it in a window (live mode).
 *
 *   ./hosttest/r2_host <romroot> [set] <frames> <dump-every-N> [outdir] [options]
 *
 * <romroot> holds the set folder as on the SD card (ROBOCOP2);
 * [set] is the folder or MAME's set name.
 *
 * Options:
 *   --variant N    the version of the set (see r2_sets.c); by default the
 *                  first one found
 *   --wav FILE     write the audio (stereo, 16-bit, 44.1 kHz)
 *   --coin F       insert a coin at frame F (held for 6 frames)
 *   --start F      press 1P start at frame F (held for 6 frames)
 *   --play F       from frame F: mostly right, button 1 often, button 2 now
 *                  and then
 *   --keys F:MASK  hold inputs MASK (R2_IN_*, hex) from frame F for 6 frames
 *   --hold MASK F G  hold inputs MASK (hex) from frame F to frame G
 *   --video FILE   every frame, as raw RGB24 (320x240), for
 *                  ffmpeg -f rawvideo -pix_fmt rgb24 -s 320x240 -r 60 -i FILE
 *   --profile FILE write what the 68000 ran: instructions per 4 KB page of
 *                  its ROM (FILE.pages) and per handler of its core
 *                  (FILE.handlers) and per PC (FILE.pcs), most first
 *   --profile-from F  only from frame F on (after the boot's test)
 *   --framelog FILE   per frame, the 68000's instructions, those from ROM
 *                  outside the hot pages and those of handlers not in
 *                  robocop2/musashi/hot_handlers.txt
 *   --subprofile FILE the sound CPU (HuC6280): clocks run per address
 *   --sndmask MASK the sound chips heard: bit 0 the YM2203's SSG, 1 its FM,
 *                  2 the YM2151, 3 the first OKI6295, 4 the second
 *   --sndcmds F    from frame F, sound commands 1, 2, ... 255 to the sound
 *                  board, one every 300 frames, in place of the game's
 *   --switch F     at frame F, quit the game and start the next set found
 *                  (as the board's menu of sets does)
 *   --reset F      at frame F, reset the game (the settings menu's Reset
 *                  Game)
 *   --layers MASK  draw only these: bit 0 the text, 1 the first chip's second
 *                  playfield, 2 the second chip's first playfield (or the
 *                  combined layer), 3 its second playfield, 4 the sprites
 *   --trace F      print the CPUs' PCs at the end of frames F..F+59
 *   --dumpram F    write the RAM, video RAM and palette at the end of frame
 *                  F (outdir/ram_F_*.bin)
 *   --dsw1 N       the DIP switches of DSW1, instead of the set's default
 *   --dsw2 N, --dsw3 N  the same for DSW2 and DSW3 (N in decimal or 0x hex)
 *   --store        run from a copy made by the flash store (pico_shared's
 *                  flashstore_core.c), each part compared with the loader's;
 *                  --window N: its window (default: the board's smallest)
 *   --hash FILE    write, per frame, a CRC32 of the 68000's RAM and the video
 *                  RAM, for comparing two builds of the core
 *
 * Every dumped frame is outdir/frame_NNNNN.ppm (320x240, the picture as the
 * board shows it). A summary line per second reports the time spent per
 * frame and what the machine did.
 *
 * Live mode (built with SDL2, see build.sh):
 *
 *   ./hosttest/r2_host <romroot> [set] [frames] [dump-every-N] [outdir] --live [options]
 *
 * shows the frames in a window, plays the sound and reads the keyboard, in
 * real time. Without a frame count it runs until the window is closed; frames
 * are dumped with F12, and every Nth when N is given. Scripted input is ORed
 * with the keyboard, and --wav and --video record what was played.
 *   --scale N      window size, N times the picture (default 3)
 *   --mute         no sound output; paced on a timer
 * The keys are those of a USB keyboard on the board, mapped as on the board
 * (r2_input.c, a keyboard plays as a NES pad): arrows joystick, Z shoots
 * left, V shoots right, X or C jumps, A coin (when released), S start; also
 * MAME's 5 coin, 1 start, 2 two player start. A+S resets the game (the board
 * opens its settings menu). Space pauses, N steps a frame while paused, Tab
 * (held) fast-forwards, F12 dumps the frame on screen, Esc quits.
 *
 * From pico-salamander's sal_host.c.
 */
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include "r2.h"
#include "flashstore_host.h" /* --store */
#include "r2_input.h"
#include "r2_internal.h" /* --dumpram, --hash */
#include "miniz.h"
#if HOST_SDL
#include "host_sdl.h"
#endif

#define SAMPLERATE 44100
#define SAMPLES_PER_FRAME 735
#define MAX_KEYS 64
#define CANVAS_W 320
#define CANVAS_H 240
#define MAX_PIXELS (CANVAS_W * CANVAS_H)
static const int canvas_w = CANVAS_W, canvas_h = CANVAS_H;

/* --profile: the 68000's instructions per ROM page and per handler, from
 * Musashi's instruction hook (R2_M68K_PROFILE, m68kconf.h) */
#include "r2_m68k_dispatch.h"
#include "r2_m68k_names.h"
static int profiling;
static uint32_t page_count[128];
static uint32_t handler_count[R2_M68K_NHANDLERS];
static uint32_t pc_count[0x80000 / 2];
extern const uint16_t *r2_fetch_page[256];
/* --framelog: per frame, the instructions run and those fetched from ROM
 * pages not copied into SRAM (from PSRAM on the board) */
static FILE *framelog;
static const uint8_t *rom_lo, *rom_hi;
static uint32_t frame_insns, frame_cold, frame_coldh;
static uint8_t handler_hot[R2_M68K_NHANDLERS]; /* in musashi/hot_handlers.txt */
void r2_m68k_profile_hook(unsigned int pc)
{
    pc &= 0xffffff;
    if (framelog)
    {
        frame_insns++;
        const uint8_t *pg = (const uint8_t *)r2_fetch_page[(pc >> 12) & 0xff];
        if (pc < 0x100000 && pg >= rom_lo && pg < rom_hi)
            frame_cold++;
        const unsigned op = r2_fetch_page[(pc >> 12) & 0xff][(pc & 0xfff) >> 1];
        if (!handler_hot[r2_m68k_index[op]])
            frame_coldh++;
    }
    if (!profiling)
        return;
    if (pc < 0x80000)
    {
        page_count[pc >> 12]++;
        pc_count[pc >> 1]++;
    }
    const unsigned op = r2_fetch_page[(pc >> 12) & 0xff][(pc & 0xfff) >> 1];
    handler_count[r2_m68k_index[op]]++;
}

static int cmp_desc(const void *a, const void *b, const uint32_t *counts)
{
    const uint32_t ca = counts[*(const int *)a], cb = counts[*(const int *)b];
    return ca < cb ? 1 : ca > cb ? -1 : 0;
}
static int cmp_pages(const void *a, const void *b)
{
    return cmp_desc(a, b, page_count);
}
static int cmp_handlers(const void *a, const void *b)
{
    return cmp_desc(a, b, handler_count);
}

static void write_profile(const char *base)
{
    char path[1100];
    static int idx[R2_M68K_NHANDLERS];
    uint64_t total = 0;
    for (int i = 0; i < 128; i++)
    {
        idx[i] = i;
        total += page_count[i];
    }
    qsort(idx, 128, sizeof(int), cmp_pages);
    snprintf(path, sizeof(path), "%s.pages", base);
    FILE *f = fopen(path, "w");
    if (f)
    {
        fprintf(f, "# instructions fetched per 4 KB page of the ROM, most first: page count share\n");
        uint64_t acc = 0;
        for (int i = 0; i < 128 && page_count[idx[i]]; i++)
        {
            acc += page_count[idx[i]];
            fprintf(f, "%3d %10u %5.1f%% (%5.1f%% so far)\n", idx[i], page_count[idx[i]],
                    100.0 * page_count[idx[i]] / (double)total, 100.0 * acc / (double)total);
        }
        fclose(f);
    }
    for (int i = 0; i < R2_M68K_NHANDLERS; i++)
        idx[i] = i;
    qsort(idx, R2_M68K_NHANDLERS, sizeof(int), cmp_handlers);
    snprintf(path, sizeof(path), "%s.handlers", base);
    f = fopen(path, "w");
    if (f)
    {
        fprintf(f, "# instructions per handler of the 68000 core, most first (for tools/m68k_dispatch.py --hot)\n");
        uint64_t acc = 0;
        for (int i = 0; i < R2_M68K_NHANDLERS && handler_count[idx[i]]; i++)
        {
            acc += handler_count[idx[i]];
            fprintf(f, "%-32s # %10u %5.1f%% (%5.1f%% so far)\n", r2_m68k_names[idx[i]], handler_count[idx[i]],
                    100.0 * handler_count[idx[i]] / (double)total, 100.0 * acc / (double)total);
        }
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s.pcs", base);
    f = fopen(path, "w");
    if (f)
    {
        fprintf(f, "# instructions per PC, the 200 most run: pc count share\n");
        for (int k = 0; k < 200; k++)
        {
            int best = 0;
            for (int i = 1; i < 0x30000; i++)
                if (pc_count[i] > pc_count[best])
                    best = i;
            if (!pc_count[best])
                break;
            fprintf(f, "%06x %10u %5.2f%%\n", best * 2, pc_count[best], 100.0 * pc_count[best] / (double)total);
            pc_count[best] = 0;
        }
        fclose(f);
    }
    printf("profile: %llu instructions, %s.pages, %s.handlers and %s.pcs written\n", (unsigned long long)total, base,
           base, base);
}

#if R2_FRAME_STATS
/* the core's profiling (r2_internal.h): nanoseconds here */
uint32_t r2_cycles(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000000000ull + ts.tv_nsec);
}
#endif

extern int r2_video_mask;

/* The machine's data is kept until the end: no leak reports for it. */
const char *__asan_default_options(void)
{
    return "detect_leaks=0";
}

/* --- stdio implementation of r2_io_t --------------------------------------- */

static int host_list_dir(void *ctx, const char *dir, r2_dir_cb cb, void *arg)
{
    (void)ctx;
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL)
    {
        if (e->d_name[0] == '.')
            continue;
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) != 0)
            continue;
        cb(arg, e->d_name, (uint32_t)st.st_size, S_ISDIR(st.st_mode));
    }
    closedir(d);
    return 1;
}

static void *host_open(void *ctx, const char *path)
{
    (void)ctx;
    return fopen(path, "rb");
}

static uint32_t host_size(void *ctx, void *f)
{
    (void)ctx;
    long cur = ftell((FILE *)f);
    fseek((FILE *)f, 0, SEEK_END);
    long n = ftell((FILE *)f);
    fseek((FILE *)f, cur, SEEK_SET);
    return (uint32_t)n;
}

static int host_read_at(void *ctx, void *f, uint32_t ofs, void *buf, uint32_t len)
{
    (void)ctx;
    if (fseek((FILE *)f, ofs, SEEK_SET) != 0)
        return -1;
    return (int)fread(buf, 1, len, (FILE *)f);
}

static void host_close(void *ctx, void *f)
{
    (void)ctx;
    fclose((FILE *)f);
}

/* The loader's scratch memory, counted. */
static uint32_t scratch_now, scratch_peak;

static void *scratch_alloc(void *ctx, uint32_t size)
{
    (void)ctx;
    uint32_t *p = malloc(size + 8);
    p[0] = size;
    scratch_now += size;
    if (scratch_now > scratch_peak)
        scratch_peak = scratch_now;
    return p + 2;
}

static void scratch_free(void *ctx, void *p)
{
    (void)ctx;
    uint32_t *h = (uint32_t *)p - 2;
    scratch_now -= h[0];
    free(h);
}

static const r2_io_t io = {NULL,         host_list_dir, host_open,     host_size,
                           host_read_at, host_close,    scratch_alloc, scratch_free};

/* The machine's data: PSRAM on the board, counted. */
static uint32_t data_total;
static void *host_alloc(uint32_t size)
{
    data_total += size;
    return malloc(size);
}

/* The board's SRAM for what the core keeps there. */
static void *fast_alloc(uint32_t size)
{
    return malloc(size);
}

/* --- output helpers ------------------------------------------------------ */

/* RGB555; bit 15 marks a shadowed pixel (r2_video.c), not a colour */
static uint32_t rgb555(uint16_t p)
{
    return (uint32_t)(((p >> 10) & 0x1f) * 255 / 31) << 16 | (uint32_t)(((p >> 5) & 0x1f) * 255 / 31) << 8 |
           (uint32_t)((p & 0x1f) * 255 / 31);
}

static void to_rgb32(const uint16_t *fb, uint32_t *out)
{
    for (int i = 0; i < canvas_w * canvas_h; i++)
        out[i] = rgb555(fb[i]);
}

static void put_rgb(FILE *f, const uint16_t *fb)
{
    static uint32_t px[MAX_PIXELS];
    static uint8_t rgb[MAX_PIXELS * 3];
    to_rgb32(fb, px);
    for (int i = 0; i < canvas_w * canvas_h; i++)
    {
        rgb[3 * i] = (uint8_t)(px[i] >> 16);
        rgb[3 * i + 1] = (uint8_t)(px[i] >> 8);
        rgb[3 * i + 2] = (uint8_t)px[i];
    }
    fwrite(rgb, 3, canvas_w * canvas_h, f);
}

static void dump_frame(const char *outdir, int frame, const uint16_t *fb)
{
    char path[1100];
    snprintf(path, sizeof(path), "%s/frame_%05d.ppm", outdir, frame);
    FILE *f = fopen(path, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", canvas_w, canvas_h);
    put_rgb(f, fb);
    fclose(f);
}

static void put16(FILE *f, uint16_t v)
{
    fputc(v & 0xff, f);
    fputc(v >> 8, f);
}

static void put32(FILE *f, uint32_t v)
{
    put16(f, v & 0xffff);
    put16(f, v >> 16);
}

static void wav_header(FILE *f, uint32_t samples)
{
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f);
    put32(f, 36 + samples * 4);
    fwrite("WAVEfmt ", 1, 8, f);
    put32(f, 16);
    put16(f, 1);
    put16(f, 2);
    put32(f, SAMPLERATE);
    put32(f, SAMPLERATE * 4);
    put16(f, 4);
    put16(f, 16);
    fwrite("data", 1, 4, f);
    put32(f, samples * 4);
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int set_by_name(const char *s)
{
    for (int i = 0; i < R2_SET_COUNT; i++)
        if (!strcasecmp(s, r2_sets[i].folder) || !strcasecmp(s, r2_sets[i].mameset))
            return i;
    return -1;
}

/* --- main ---------------------------------------------------------------- */

static int sndcmds_from = -1;
static const char *subprofile;

int main(int argc, char **argv)
{
    /* the positional arguments come before the options */
    const char *pos[5] = {NULL};
    int npos = 0, a = 1;
    for (; a < argc && argv[a][0] != '-'; a++)
    {
        if (npos == 5)
        {
            fprintf(stderr, "unexpected argument %s\n", argv[a]);
            return 1;
        }
        pos[npos++] = argv[a];
    }
    /* the set is optional: a number there is the frame count */
    if (npos >= 2 && isdigit((unsigned char)pos[1][0]) && set_by_name(pos[1]) < 0)
    {
        for (int i = npos; i > 1; i--)
            pos[i] = pos[i - 1];
        pos[1] = NULL;
        npos++;
    }
    int coin_at = -1, start_at = -1, play_at = -1, live = 0, scale = 0, mute = 0;
    int variant = -1, trace_at = -1, dumpram_at = -1, profile_from = 0, switch_at = -1, reset_at = -1;
    int hold_from = -1, hold_to = -1;
    uint32_t hold_bits = 0;
    int dsw[R2_DIP_PORTS] = {-1, -1};
    const char *profile_path = NULL;
    const char *video_path = NULL, *wav_path = NULL, *hash_path = NULL;
    int use_store = 0;          /* --store */
    uint32_t store_window = 0; /* --window */
    int key_at[MAX_KEYS], nkeys = 0;
    uint32_t key_mask[MAX_KEYS];
    for (; a < argc; a++)
    {
        if (!strcmp(argv[a], "--live"))
            live = 1;
        else if (!strcmp(argv[a], "--scale") && a + 1 < argc)
            scale = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--mute"))
            mute = 1;
        else if (!strcmp(argv[a], "--variant") && a + 1 < argc)
            variant = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--wav") && a + 1 < argc)
            wav_path = argv[++a];
        else if (!strcmp(argv[a], "--coin") && a + 1 < argc)
            coin_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--start") && a + 1 < argc)
            start_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--play") && a + 1 < argc)
            play_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--video") && a + 1 < argc)
            video_path = argv[++a];
        else if (!strncmp(argv[a], "--dsw", 5) && argv[a][5] >= '1' && argv[a][5] <= '2' && !argv[a][6] &&
                 a + 1 < argc)
        {
            const int port = argv[a][5] - '1';
            dsw[port] = (int)strtol(argv[++a], NULL, 0);
        }
        else if (!strcmp(argv[a], "--hold") && a + 3 < argc)
        {
            hold_bits = (uint32_t)strtoul(argv[++a], NULL, 16);
            hold_from = atoi(argv[++a]);
            hold_to = atoi(argv[++a]);
        }
        else if (!strcmp(argv[a], "--framelog") && a + 1 < argc)
        {
            framelog = fopen(argv[++a], "w");
            FILE *h = fopen("robocop2/musashi/hot_handlers.txt", "r");
            char line[128];
            while (h && fgets(line, sizeof(line), h))
            {
                line[strcspn(line, "\r\n")] = 0;
                for (int i = 0; i < R2_M68K_NHANDLERS; i++)
                    if (line[0] != '#' && !strcmp(line, r2_m68k_names[i]))
                        handler_hot[i] = 1;
            }
            if (h)
                fclose(h);
        }
        else if (!strcmp(argv[a], "--profile") && a + 1 < argc)
            profile_path = argv[++a];
        else if (!strcmp(argv[a], "--profile-from") && a + 1 < argc)
            profile_from = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--subprofile") && a + 1 < argc)
        {
            extern uint32_t *h6280_pc_clocks;
            h6280_pc_clocks = calloc(65536, sizeof(uint32_t));
            subprofile = argv[++a];
        }
        else if (!strcmp(argv[a], "--sndcmds") && a + 1 < argc)
            sndcmds_from = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--sndmask") && a + 1 < argc)
        {
            extern int r2_snd_mask;
            r2_snd_mask = (int)strtol(argv[++a], NULL, 0);
        }
        else if (!strcmp(argv[a], "--hash") && a + 1 < argc)
            hash_path = argv[++a];
        else if (!strcmp(argv[a], "--store"))
            use_store = 1;
        else if (!strcmp(argv[a], "--window") && a + 1 < argc)
            store_window = (uint32_t)atoi(argv[++a]);
        else if (!strcmp(argv[a], "--slots") && a + 1 < argc)
            fs_host_slots = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--switch") && a + 1 < argc)
            switch_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--reset") && a + 1 < argc)
            reset_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--layers") && a + 1 < argc)
            r2_video_mask = (int)strtol(argv[++a], NULL, 0);
        else if (!strcmp(argv[a], "--trace") && a + 1 < argc)
            trace_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--dumpram") && a + 1 < argc)
            dumpram_at = atoi(argv[++a]);
        else if (!strcmp(argv[a], "--keys") && a + 1 < argc && nkeys < MAX_KEYS)
        {
            if (sscanf(argv[++a], "%d:%x", &key_at[nkeys], &key_mask[nkeys]) == 2)
                nkeys++;
        }
        else
        {
            fprintf(stderr, "unknown option %s\n", argv[a]);
            return 1;
        }
    }
#if !HOST_SDL
    (void)scale;
    (void)mute;
    if (live)
    {
        fprintf(stderr,
                "%s: built without SDL2, so --live is not available.\n"
                "Install libsdl2-dev and rerun hosttest/build.sh.\n",
                argv[0]);
        return 1;
    }
#endif
    if (npos < (live ? 1 : 4))
    {
        fprintf(stderr,
                "usage: %s <romroot> [set] <frames> <dump-every-N> [outdir] [options]\n"
                "       %s <romroot> [set] [frames] [dump-every-N] [outdir] --live [options]\n",
                argv[0], argv[0]);
        return 1;
    }
    const char *romroot = pos[0];
    int set = pos[1] ? set_by_name(pos[1]) : -1;
    if (pos[1] && set < 0)
    {
        fprintf(stderr, "unknown set %s\n", pos[1]);
        return 1;
    }
    /* live: until the window is closed, frames dumped with F12 */
    const int frames = pos[2] ? atoi(pos[2]) : INT_MAX;
    const int every = pos[3] ? atoi(pos[3]) : 0;
    const char *outdir = pos[4] ? pos[4] : "hosttest/out";

    r2_init(R2_FMT_RGB555, SAMPLERATE);

    /* what is on the "card" */
    char dir[1024];
    r2_files_t found[R2_SET_COUNT];
    for (int s = 0; s < R2_SET_COUNT; s++)
    {
        const r2_set_info_t *si = &r2_sets[s];
        snprintf(dir, sizeof(dir), "%s/%s", romroot, si->folder);
        found[s] = r2_probe((r2_set_id_t)s, &io, dir);
        const int v = r2_variant_found((r2_set_id_t)s, found[s]);
        printf("%-17s %2d of %2d files: %s%s\n", si->title, __builtin_popcountll(found[s]), si->nfiles,
               v >= 0 ? "complete, " : "incomplete", v >= 0 ? si->variant_set[v] : "");
        for (int w = 0; w < si->nvariants; w++)
            if (r2_variant_found((r2_set_id_t)s, found[s] & r2_variant_files((r2_set_id_t)s, w)) == w)
                printf("  variant %d %-10s (%s) complete\n", w, si->variant_set[w], si->variant_name[w]);
        if (set < 0 && v >= 0)
            set = s;
    }
    if (set < 0)
    {
        fprintf(stderr, "no complete set under %s\n", romroot);
        return 2;
    }
    const r2_set_info_t *si0 = &r2_sets[set];
    const r2_set_info_t *si = si0;
    if (variant < 0)
        variant = r2_variant_found((r2_set_id_t)set, found[set]);
    if (variant < 0 || variant >= si->nvariants)
    {
        const int near = r2_variant_nearest((r2_set_id_t)set, found[set]);
        const r2_files_t missing = r2_variant_files((r2_set_id_t)set, near) & ~found[set];
        printf("%s is incomplete; for %s these are missing:\n", si->title, si->variant_set[near]);
        for (int i = 0; i < si->nfiles; i++)
            if (missing & ((r2_files_t)1 << i))
                printf("  %s (crc %08x)\n", si->files[i].name, si->files[i].crc);
        return 2;
    }

    snprintf(dir, sizeof(dir), "%s/%s", romroot, si->folder);
    const uint8_t *parts[R2_P_COUNT];
    uint32_t part_sizes[R2_P_COUNT];
    double t0 = now_s();
    const r2_files_t got = r2_load((r2_set_id_t)set, variant, &io, dir, host_alloc, free, parts, part_sizes);
    if (got != r2_variant_files((r2_set_id_t)set, variant))
    {
        printf("%s (%s): loading failed\n", si->title, si->variant_set[variant]);
        return 2;
    }
    const double t_load = now_s() - t0;
    if (use_store)
    {
        /* the same version copied by the flash store into a flash of its own,
         * compared with the loader's parts, and run from there: the board
         * without PSRAM */
        static fs_set_t fset;
        static r2_flash_ctx_t fctx;
        r2_flash_set(&fset, &fctx, (r2_set_id_t)set, variant, &io, dir);
        const uint8_t *sparts[FS_MAX_PARTS];
        uint32_t ssizes[FS_MAX_PARTS];
        if (fs_host_copy(&fset, store_window, parts, part_sizes, sparts, ssizes))
            return 2;
        for (int p = 0; p < R2_P_COUNT; p++)
            if (ssizes[p]) /* else the loader's: the game's RAM, not in the store */
            {
                parts[p] = sparts[p];
                part_sizes[p] = ssizes[p];
            }
    }
    t0 = now_s();
    rom_lo = parts[R2_P_MAIN];
    rom_hi = parts[R2_P_MAIN] + part_sizes[R2_P_MAIN];
    if (!r2_start((r2_set_id_t)set, variant, parts, part_sizes, fast_alloc, host_alloc))
    {
        printf("start failed\n");
        return 2;
    }
    uint8_t dips[R2_DIP_PORTS];
    r2_dip_defaults((r2_set_id_t)set, variant, dips);
    for (int p = 0; p < R2_DIP_PORTS; p++)
        if (dsw[p] >= 0)
            dips[p] = (uint8_t)dsw[p];
    r2_set_dips(dips);
    printf("%s (%s, %s): loaded in %.0f ms (%u KB of data), started in %.1f ms; %u bytes kept in SRAM\n",
           si->title, si->variant_set[variant], si->variant_name[variant], t_load * 1000, data_total / 1024,
           (now_s() - t0) * 1000, r2_fast_bytes());
    printf("ROM loader: at most %u bytes of scratch memory\n", scratch_peak);

    mkdir(outdir, 0755);

    FILE *wav = NULL;
    if (wav_path)
    {
        wav = fopen(wav_path, "wb");
        if (wav)
            wav_header(wav, 0);
    }
    FILE *video = video_path ? fopen(video_path, "wb") : NULL;
    FILE *hash = hash_path ? fopen(hash_path, "w") : NULL;

    static uint16_t fb[MAX_PIXELS];
    int16_t audio[2 * SAMPLES_PER_FRAME];
    uint32_t total_samples = 0;
    double t_emu = 0, t_snd = 0, t_render = 0, t_emu_max = 0, t_snd_max = 0, t_render_max = 0;
    int peak = 0;

#if HOST_SDL
    static uint32_t px[MAX_PIXELS];
    if (live)
    {
        if (!hsdl_init(canvas_w, canvas_h, 0, scale ? scale : 3, !mute, 16667))
            return 1;
    }
#endif

    r2_pads_t pads;
    r2_pads_reset(&pads);
    pads.wait_release = 0;
    profiling = profile_path != NULL && profile_from == 0;
    uint32_t pad = 0; /* live: the keyboard */
    int quit = 0;
    int max_events = 0; /* the most events in a frame (R2_MAX_EVENTS) */
    for (int f = 0; f < frames && !quit; f++)
    {
        int settings = 0, fps = 0;
        uint32_t in = r2_pads_map(&pads, pad, 0, r2_pads_roles(pad, 0), 0, 0, &settings, &fps);
        if (settings)
        {
            printf("frame %d: SELECT+START: reset\n", f);
            r2_reset();
            r2_sound_reset();
            r2_pads_reset(&pads);
        }
        if (coin_at >= 0 && f >= coin_at && f < coin_at + 6)
            in |= R2_IN_COIN1;
        if (start_at >= 0 && f >= start_at && f < start_at + 6)
            in |= R2_IN_START1;
        for (int k = 0; k < nkeys; k++)
            if (f >= key_at[k] && f < key_at[k] + 6)
                in |= key_mask[k];
        if (play_at >= 0 && f >= play_at)
        {
            /* mostly right, as the rounds go; attack often, jump now and then */
            static const uint32_t dirs[8] = {R2_IN_RIGHT, R2_IN_RIGHT, R2_IN_RIGHT | R2_IN_UP, R2_IN_RIGHT,
                                             R2_IN_LEFT,  R2_IN_DOWN,  R2_IN_RIGHT,            R2_IN_UP};
            const int p = f - play_at;
            if ((p & 7) < 3)
                in |= R2_IN_B1;
            if ((p % 90) < 6)
                in |= R2_IN_B2;
            in |= dirs[(p / 40) & 7];
        }
        /* --hold: these input bits (R2_IN_*), in place of the play's, from
         * one frame to another */
        if (hold_from >= 0 && f >= hold_from && f < hold_to)
            in = (in & ~0xffffu) | hold_bits;

        if (profile_path && f == profile_from)
            profiling = 1;
        if (f == reset_at)
        {
            /* as the board's Reset Game (main.cpp) */
            r2_reset();
            r2_sound_reset();
            r2_render_begin();
            printf("frame %d: reset\n", f);
        }
        if (f == switch_at)
        {
            int other = (set + 1) % R2_SET_COUNT;
            while (other != set && r2_variant_found((r2_set_id_t)other, found[other]) < 0)
                other = (other + 1) % R2_SET_COUNT;
            const int ov = r2_variant_found((r2_set_id_t)other, found[other]);
            if (ov < 0)
            {
                printf("--switch: the other set is not complete\n");
                return 2;
            }
            for (int p = 0; p < R2_P_COUNT; p++)
                if (parts[p])
                    free((void *)parts[p]);
            snprintf(dir, sizeof(dir), "%s/%s", romroot, r2_sets[other].folder);
            if (r2_load((r2_set_id_t)other, ov, &io, dir, host_alloc, free, parts, part_sizes) !=
                    r2_variant_files((r2_set_id_t)other, ov) ||
                !r2_start((r2_set_id_t)other, ov, parts, part_sizes, fast_alloc, host_alloc))
            {
                printf("--switch: loading %s failed\n", r2_sets[other].title);
                return 2;
            }
            r2_sound_reset();
            set = other;
            si = &r2_sets[set];
            printf("frame %d: switched to %s (%s)\n", f, si->title, si->variant_set[ov]);
        }
        double ta = now_s();
        frame_insns = frame_cold = frame_coldh = 0;
        r2_run_frame(in);
        if (framelog)
            fprintf(framelog, "%d %u %u %u\n", f, frame_insns, frame_cold, frame_coldh);
        double tb = now_s();
        const r2_event_t *ev;
        int nev = r2_take_events(&ev);
        /* --sndcmds F: from frame F, sound command 1, 2, ... 255 to the sound
         * board every 300 frames, in place of the game's */
        static r2_event_t injected[1];
        if (sndcmds_from >= 0 && f >= sndcmds_from)
        {
            const int k = (f - sndcmds_from) / 300 + 1;
            nev = 0;
            ev = injected;
            if ((f - sndcmds_from) % 300 == 0 && k < 256)
            {
                injected[0].cycle = 0;
                injected[0].kind = R2_EV_LATCH;
                injected[0].value = (uint8_t)k;
                nev = 1;
            }
        }
        if (nev > max_events)
            max_events = nev;
        r2_sound_frame(ev, nev, audio, SAMPLES_PER_FRAME);
        double tc = now_s();
        r2_render_begin();
        for (int y = 0; y < R2_H; y += 16) /* in bands, as the board draws */
            r2_render_rows(fb + (y + (CANVAS_H - R2_H) / 2) * CANVAS_W + (CANVAS_W - R2_W) / 2, CANVAS_W, y, y + 16);
        double td = now_s();
        t_emu += tb - ta;
        t_snd += tc - tb;
        t_render += td - tc;
        if (tb - ta > t_emu_max)
            t_emu_max = tb - ta;
        if (tc - tb > t_snd_max)
            t_snd_max = tc - tb;
        if (td - tc > t_render_max)
            t_render_max = td - tc;

        for (int i = 0; i < 2 * SAMPLES_PER_FRAME; i++)
        {
            int v = audio[i] < 0 ? -audio[i] : audio[i];
            if (v > peak)
                peak = v;
        }
        if (wav)
        {
            fwrite(audio, sizeof(int16_t), 2 * SAMPLES_PER_FRAME, wav);
            total_samples += SAMPLES_PER_FRAME;
        }
        if (video)
            put_rgb(video, fb);
        if (every > 0 && (f % every) == 0)
            dump_frame(outdir, f, fb);

#if HOST_SDL
        if (live)
        {
            to_rgb32(fb, px);
            hsdl_present(px);
            for (;;)
            {
                int evs = 0;
                pad = hsdl_poll(&evs);
                if (evs & HSDL_EV_DUMP)
                {
                    dump_frame(outdir, f, fb);
                    printf("LIVE: frame %d dumped to %s/frame_%05d.ppm\n", f, outdir, f);
                }
                if (evs & HSDL_EV_QUIT)
                {
                    quit = 1;
                    break;
                }
                hsdl_status(si->title, f);
                if (!hsdl_paused() || (evs & HSDL_EV_STEP))
                    break;
                hsdl_idle();
            }
            if (!quit)
            {
                hsdl_audio(audio, SAMPLES_PER_FRAME);
                hsdl_pace();
            }
        }
#endif
        if (hash)
        {
            uint32_t c = (uint32_t)mz_crc32(MZ_CRC32_INIT, (const uint8_t *)m.ram, sizeof(m.ram));
            c = (uint32_t)mz_crc32(c, (const uint8_t *)m.spr, sizeof(m.spr));
            c = (uint32_t)mz_crc32(c, (const uint8_t *)m.deco, sizeof(m.deco));
            c = (uint32_t)mz_crc32(c, (const uint8_t *)m.pal, sizeof(m.pal));
            c = (uint32_t)mz_crc32(c, (const uint8_t *)m.changes, sizeof(m.changes[0]) * (size_t)m.nchanges);
            fprintf(hash, "%d %08x %06x\n", f, c, r2_stats()->main_pc);
        }
        if (getenv("R2_SLOWSCAN"))
        {
            extern uint32_t r2_slow_count[256][2];
            static uint32_t worst;
            uint32_t tot = 0;
            for (int pg = 0; pg < 256; pg++)
                tot += r2_slow_count[pg][0] + r2_slow_count[pg][1];
            if (tot > worst || (getenv("R2_SLOWALL") && f >= atoi(getenv("R2_SLOWALL"))))
            {
                worst = tot;
                printf("slow frame %d: %u accesses:", f, tot);
                for (int pg = 0; pg < 256; pg++)
                    if (r2_slow_count[pg][0] + r2_slow_count[pg][1])
                        printf(" %02x:%u/%u", pg, r2_slow_count[pg][0], r2_slow_count[pg][1]);
                printf("\n");
            }
            memset(r2_slow_count, 0, sizeof(r2_slow_count));
        }
        if (getenv("R2_PFSCAN") && f % 30 == 0)
        {
            printf("pf frame %d pri %04x changes %d", f, m.pri, m.nchanges);
            for (int i = 0; i < 2; i++)
            {
                printf(" | chip %d:", i);
                for (int r = 0; r < 8; r++)
                    printf(" %04x", m.ctrl_top[i][r]);
            }
            printf("\n");
        }
        if (f == dumpram_at)
        {
            static const struct
            {
                const char *name;
                const void *p;
                size_t n;
            } dumps[] = {{"ram", m.ram, sizeof(m.ram)},     {"spr", m.spr, sizeof(m.spr)},
                         {"sprbuf", m.sprbuf, sizeof(m.sprbuf)}, {"deco", m.deco, sizeof(m.deco)},
                         {"pal", m.pal, sizeof(m.pal)}};
            for (size_t i = 0; i < sizeof(dumps) / sizeof(dumps[0]); i++)
            {
                char path[1100];
                snprintf(path, sizeof(path), "%s/ram_%d_%s.bin", outdir, f, dumps[i].name);
                FILE *df = fopen(path, "wb");
                if (df)
                {
                    fwrite(dumps[i].p, 1, dumps[i].n, df);
                    fclose(df);
                }
            }
            printf("frame %d: RAM dumped to %s/ram_%d_*.bin\n", f, outdir, f);
        }
        if (trace_at >= 0 && f >= trace_at && f < trace_at + 60)
        {
            const r2_stats_t *st = r2_stats();
            printf("trace frame %d: main pc %06x, sound pc %04x, pri %04x, raster irqs %u, splits %u\n", f,
                   st->main_pc, st->sound_pc, m.pri, st->raster_irqs, st->control_splits);
        }
        if ((f + 1) % 60 == 0)
        {
            const r2_stats_t *st = r2_stats();
            printf("frame %5d  cpu %.2f ms (max %.2f)  sound %.2f (max %.2f)  render %.2f (max %.2f)  peak %5d  "
                   "pc %06x/%04x  latch %u irq %u/%u  raster %u splits %u  sprites %u  events max %u  spins %u\n",
                   f + 1, t_emu * 1000 / 60, t_emu_max * 1000, t_snd * 1000 / 60, t_snd_max * 1000,
                   t_render * 1000 / 60, t_render_max * 1000, peak, st->main_pc, st->sound_pc, st->latch_writes,
                   st->main_irqs, st->sound_irqs, st->raster_irqs, st->control_splits, st->sprites_drawn,
                   st->max_events, st->m68k_spins);
#if R2_FRAME_STATS
            printf("  parts us a frame: cpu %u, sound %u (YM2203 %u, YM2151 %u, OKI6295s %u), draw %u (sprites %u)\n",
                   r2_prof[0] / 60000, r2_prof[1] / 60000, r2_prof[2] / 60000, r2_prof[3] / 60000,
                   r2_prof[5] / 60000, r2_prof[4] / 60000, r2_prof[6] / 60000);
            memset(r2_prof, 0, sizeof(r2_prof));
#endif
            t_emu = t_snd = t_render = t_emu_max = t_snd_max = t_render_max = 0;
            peak = 0;
        }
    }

    printf("most events in a frame: %d (room for %d)\n", max_events, R2_MAX_EVENTS);
    printf("most sprite tiles in a frame: %u\n", (unsigned)r2_stats()->max_sprite_tiles);
    if (subprofile)
    {
        extern uint32_t *h6280_pc_clocks;
        FILE *pf = fopen(subprofile, "w");
        for (int pc = 0; pc < 65536; pc++)
            if (h6280_pc_clocks[pc])
                fprintf(pf, "%04x %u\n", pc, h6280_pc_clocks[pc]);
        fclose(pf);
    }
    {
        extern uint32_t r2_snd_writes[4];
        printf("sound writes: YM2203 data %u, YM2151 data %u, OKI6295s %u and %u\n", r2_snd_writes[0],
               r2_snd_writes[1], r2_snd_writes[2], r2_snd_writes[3]);
    }
    if (profile_path)
        write_profile(profile_path);
    if (wav)
    {
        wav_header(wav, total_samples);
        fclose(wav);
    }
    if (video)
        fclose(video);
    if (hash)
        fclose(hash);
#if HOST_SDL
    if (live)
        hsdl_quit();
#endif
    return 0;
}
