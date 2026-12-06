/*
 * ISS Deluxe (SLES-00511): HUD layout, the player's own choice.
 *
 *   Screen edges     - score/flags and clock to the top corners, the player
 *                      name plates to the bottom corners; the radar stays
 *                      centred. Only differs from the original in 16:9.
 *   Original         - the game's centred 4:3 layout.
 *   Hidden           - no match HUD (score, clock, names, radar). Menus,
 *                      the pause menu and replay captions stay.
 *
 * Presentation only. Each frame, at the GPU linked-list DMA kick, the match
 * HUD packets in the ordering table are tagged with
 * psx_mod_present_hud_primitive: the OpenGL presenter draws them moved or
 * not at all, while the CPU raster that netplay keeps authoritative draws
 * them exactly where the game put them. The hook only reads guest memory and
 * always lets the stock kick run, so the plugin is netplay = "host_only":
 * each player keeps their own layout online, whatever the host chose.
 *
 * Layout of the match HUD (ordering-table entries, 256-wide screen):
 *   353 radar backdrop (flat rect)           355 radar dots
 *   354 radar frame, flags, clock icon       358 name plate backdrops
 *   368 font: score, clock, names
 * Rain and snow (op 0x75) also sort late; they are never HUD. Bottom-corner
 * pieces count as name plates only when they lie on one of the frame's 358
 * backdrops: the pause menu's quit dialog (Yes/No) shares the font entry and
 * reaches into the right corner.
 */
#include "cpu_state.h"
#include "mod_plugins.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define ISSD_HUD_PLUGIN  "issd.hud"
#define ISSD_HUD_PACKAGE "issd.enhancement.hud"
#define ISSD_HUD_FEATURE "hud"

#define GPU_DMA_KICK 0x800FB048u /* linked-list DMA start: a0 = chain head */
#define LAYER_FIRST  0x801E1958u /* pitch layer record; active flag first */

/* The game's two ordering tables (one per packet buffer). */
static const uint32_t k_ot_base[2] = {0x801CD9E8u, 0x801D6064u};
#define OT_HUD_FIRST 353u
#define OT_HUD_LAST  368u
#define OT_RADAR_BG  353u
#define OT_RADAR_FRAME 354u
#define OT_RADAR_DOT 355u
#define OT_PLATE_BG  358u
#define WALK_MAX     4096u
#define MAX_PLATES   8

/* Name plate backdrops of this frame (entry 358, bottom corners). */
typedef struct { int x0, x1, y0, y1; } Box;

enum { LAYOUT_ORIGINAL = 0, LAYOUT_EDGES = 1, LAYOUT_HIDDEN = 2 };

static int s_layout_last = -1;
static unsigned long s_tagged_last, s_frames, s_kicks, s_no_base, s_tagged_total;
static uint32_t s_head_last;
static int s_plates_last;

static int issd_hud_layout(void)
{
    char v[32];
    if (!psx_mod_option_value(ISSD_HUD_PACKAGE, ISSD_HUD_FEATURE, "layout", v, sizeof v))
        return LAYOUT_EDGES;
    if (!strcmp(v, "hidden"))
        return LAYOUT_HIDDEN;
    if (!strcmp(v, "original"))
        return LAYOUT_ORIGINAL;
    return LAYOUT_EDGES;
}

/* The table this kick sends: the chain head (draw-environment packets)
 * reaches one of the two tables within a few links. */
static uint32_t frame_ot_base(uint32_t head)
{
    uint32_t node = 0x80000000u | (head & 0x00FFFFFFu);
    for (int i = 0; i < 64; ++i) {
        if (node == k_ot_base[0] || node == k_ot_base[1])
            return node;
        const uint32_t next = psx_mod_read_word(node) & 0x00FFFFFFu;
        if (next == 0x00FFFFFFu || next == 0)
            return 0;
        node = 0x80000000u | next;
    }
    return 0;
}

/* Horizontal and vertical extent of one drawing command at `cmd`; 0 for
 * commands left alone. */
static int command_box(uint32_t cmd, uint32_t words, int *x0, int *x1, int *y0, int *y1)
{
    const uint32_t op = psx_mod_read_word(cmd) >> 24;
    int idx[4], n = 0, w = 0, h = 0;
    if (op >= 0x20u && op < 0x40u) {            /* polygons */
        const int verts = (op & 0x08u) ? 4 : 3;
        const int shaded = (op & 0x10u) != 0, tex = (op & 0x04u) != 0;
        const int stride = 1 + tex + shaded;
        if ((int)words < 1 + verts * stride - shaded)
            return 0;
        for (int v = 0; v < verts; ++v)
            idx[n++] = 1 + v * stride;
    } else if (op >= 0x60u && op < 0x80u && op != 0x75u) { /* rects; 0x75 = weather */
        const uint32_t size = (op >> 3) & 3u;
        idx[n++] = 1;
        if (size == 0u) {                       /* free size: last word */
            const uint32_t wh = psx_mod_read_word(cmd + 4u * ((op & 4u) ? 3u : 2u));
            w = (int)(wh & 0x3FFu);
            h = (int)((wh >> 16) & 0x1FFu);
        } else {
            w = h = size == 1u ? 1 : size == 2u ? 8 : 16;
        }
    } else {
        return 0;
    }
    *x0 = *y0 = 32767;
    *x1 = *y1 = -32768;
    for (int i = 0; i < n; ++i) {
        const uint32_t xy = psx_mod_read_word(cmd + 4u * (uint32_t)idx[i]);
        const int x = (int16_t)(xy & 0xFFFFu), y = (int16_t)(xy >> 16);
        *x0 = x < *x0 ? x : *x0;
        *x1 = x > *x1 ? x : *x1;
        *y0 = y < *y0 ? y : *y0;
        *y1 = y > *y1 ? y : *y1;
    }
    if (w > 0) {
        *x1 = *x0 + w - 1;
        *y1 = *y0 + h - 1;
    }
    return 1;
}

/* Side of a bottom-row piece in the corner columns: -1 / +1. */
static int corner_side(int x0, int x1)
{
    return x1 <= 92 ? -1 : x0 >= 164 ? 1 : 0;
}

/* Edge of a match HUD piece: -1 left, +1 right, 0 centred (the radar), 3 not
 * HUD (the pause menu and anything else mid-screen). */
static int hud_edge(uint32_t k, int x0, int x1, int y0, int y1,
                    const Box *plates, int nplates)
{
    /* The radar spans x 89..168 (y 160+). The quit dialog's Yes/No box
     * (x 176..216) also draws its backdrop in the radar entry, from y 160. */
    const int in_radar = y0 >= 160 && x0 >= 80 && x1 <= 175;
    if (k == OT_RADAR_BG || k == OT_RADAR_DOT)
        return in_radar ? 0 : 3;
    /* The radar frame shares its entry with the flags and clock icon (top
     * row). Its right border is a 1-pixel column at x 167, inside the range
     * that would otherwise read as the right name plate. */
    if (k == OT_RADAR_FRAME && in_radar)
        return 0;
    if (y1 < 40)                                /* score and clock row */
        return x0 + x1 < 256 ? -1 : 1;
    if (y0 >= 165) {                            /* names and radar */
        const int side = corner_side(x0, x1);
        if (!side)
            return 0;
        /* A corner piece is a name plate only on a plate backdrop (its
         * text, and the position line just below it). The quit dialog's
         * Yes/No column reaches into the right corner too: its glyphs'
         * lower 8x8 halves start at y 165+ and must stay put. */
        for (int i = 0; i < nplates; ++i)
            if (corner_side(plates[i].x0, plates[i].x1) == side &&
                x0 >= plates[i].x0 - 4 && x1 <= plates[i].x1 + 4 &&
                y0 >= plates[i].y0 - 4)
                return side;
        return 3;
    }
    return 3;
}

/* The frame's name plate backdrops: corner rects at y 165+ in entry 358. */
static int collect_plates(uint32_t base, Box *plates)
{
    const uint32_t stop = (base + 4u * (OT_PLATE_BG + 1u)) & 0x00FFFFFFu;
    uint32_t node = base + 4u * OT_PLATE_BG, walked = 0;
    int n = 0;
    while (n < MAX_PLATES) {
        const uint32_t next = psx_mod_read_word(node) & 0x00FFFFFFu;
        if (next == stop || next == 0x00FFFFFFu || next == 0 || ++walked > WALK_MAX)
            break;
        node = 0x80000000u | next;
        const uint32_t words = psx_mod_read_word(node) >> 24;
        uint32_t at = node + 4u, left = words;
        while (left && (psx_mod_read_word(at) >> 24) >= 0xE0u) {
            at += 4u;
            --left;
        }
        Box b;
        if (left && command_box(at, left, &b.x0, &b.x1, &b.y0, &b.y1) &&
            b.y0 >= 165 && corner_side(b.x0, b.x1))
            plates[n++] = b;
    }
    return n;
}

static int issd_hud_kick(struct CPUState *cpu, uint32_t address)
{
    /* Revision guard: lui v1, 0x400 */
    if (psx_mod_read_word(0x80000000u | (address & 0x1FFFFFFFu)) != 0x3C030400u)
        return 0;
    const int layout = issd_hud_layout();
    if (layout != s_layout_last) {
        fprintf(stdout, "issd: HUD layout %s\n", layout == LAYOUT_HIDDEN ? "hidden"
                        : layout == LAYOUT_ORIGINAL ? "original" : "screen edges");
        s_layout_last = layout;
    }
    /* Only matches have a HUD; no pitch layer, nothing to place. */
    if (layout == LAYOUT_ORIGINAL || (int16_t)psx_mod_read_half(LAYER_FIRST) == 0)
        return 0;
    ++s_kicks;
    s_head_last = cpu->gpr[4];
    const uint32_t base = frame_ot_base(cpu->gpr[4]);
    if (!base) {
        ++s_no_base;
        return 0;
    }
    Box plates[MAX_PLATES];
    const int nplates = collect_plates(base, plates);
    s_plates_last = nplates;
    unsigned long tagged = 0;
    uint32_t walked = 0;
    for (uint32_t k = OT_HUD_FIRST; k <= OT_HUD_LAST; ++k) {
        const uint32_t stop = (base + 4u * (k + 1u)) & 0x00FFFFFFu;
        uint32_t node = base + 4u * k;
        for (;;) {
            const uint32_t next = psx_mod_read_word(node) & 0x00FFFFFFu;
            if (next == stop || next == 0x00FFFFFFu || next == 0 || ++walked > WALK_MAX)
                break;
            node = 0x80000000u | next;
            const uint32_t words = psx_mod_read_word(node) >> 24;
            /* Skip leading draw-mode words of a compound packet. */
            uint32_t at = node + 4u, left = words;
            while (left && (psx_mod_read_word(at) >> 24) >= 0xE0u) {
                at += 4u;
                --left;
            }
            int x0, x1, y0, y1;
            if (!left || !command_box(at, left, &x0, &x1, &y0, &y1))
                continue;
            const int edge = hud_edge(k, x0, x1, y0, y1, plates, nplates);
            if (edge == 3 || (edge == 0 && layout == LAYOUT_EDGES))
                continue;
            psx_mod_present_hud_primitive(at - 4u, layout == LAYOUT_HIDDEN
                                                       ? PSX_MOD_PRESENT_HUD_HIDDEN : edge);
            ++tagged;
        }
    }
    s_tagged_last = tagged;
    s_tagged_total += tagged;
    ++s_frames;
    return 0; /* the original kick runs */
}

static void issd_hud_activate(void)
{
    s_layout_last = -1;
}

/* The layout is read every frame, so a live change (the in-game menu, also
 * mid-match online) applies from the next frame. */
static int issd_hud_option_changed(const char *option_id, const char *value)
{
    (void)value;
    return option_id && !strcmp(option_id, "layout");
}

/* {"cmd":"mod_cmd","name":"issd_hud"} reports; args "set=<edges|original|hidden>"
 * switches the layout live, as the in-game menu would. */
static int issd_hud_command(const char *args, char *reply, int cap)
{
    if (args && !strncmp(args, "set=", 4)) {
        const int rc = psx_mod_set_option_live(ISSD_HUD_PACKAGE, ISSD_HUD_FEATURE,
                                               "layout", args + 4);
        return snprintf(reply, (size_t)cap, "{\"set\":%d}", rc);
    }
    return snprintf(reply, (size_t)cap,
                    "{\"layout\":%d,\"frames\":%lu,\"kicks\":%lu,\"no_base\":%lu,"
                    "\"head_last\":\"0x%08X\",\"tagged_last\":%lu,\"tagged_total\":%lu,"
                    "\"plates_last\":%d}",
                    s_layout_last, s_frames, s_kicks, s_no_base, s_head_last,
                    s_tagged_last, s_tagged_total, s_plates_last);
}

PSX_MOD_CONSTRUCTOR(issd_register_hud_plugin)
{
    const int rc_act = psx_mod_register_activation_plugin(ISSD_HUD_PLUGIN, issd_hud_activate);
    const int rc_kick = psx_mod_register_function_filter_plugin(ISSD_HUD_PLUGIN, GPU_DMA_KICK,
                                                                issd_hud_kick);
    (void)psx_mod_register_option_changed_plugin(ISSD_HUD_PLUGIN, issd_hud_option_changed);
    if (!rc_act || !rc_kick)
        fprintf(stderr, "issd: HUD plugin registration failed (%d/%d)\n", rc_act, rc_kick);
    /* Read-only status: {"cmd":"mod_cmd","name":"issd_hud"} */
    (void)psx_mod_register_command("issd_hud", issd_hud_command);
}
