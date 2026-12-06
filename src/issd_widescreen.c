/*
 * ISS Deluxe (SLES-00511) native-wide 16:9 plugin.
 *
 * The match pitch is not 3D: func_8001B31C draws one scrolling background
 * layer as 8x8 GP0 sprites into a pre-chained, double-buffered packet block of
 * exactly 1024 slots (a 256x240 view needs at most 33x31 = 1023 tiles), then
 * AddPrims() that block into the ordering table. Widening the projection does
 * nothing for it, and the block cannot hold the extra columns.
 *
 * 1. Side-band tiles. With widescreen active, the AddPrims() call (0x800F8860)
 *    that links that block is replaced for the tile block only: the stock
 *    tiles are already written, so this rebuilds just the tiles in the
 *    revealed side bands with the renderer's own arithmetic, writes them into
 *    a plugin-owned GPU-DMA arena, and links block -> extra tiles -> previous
 *    OT entry. The layer's draw-mode packet is added at the OT head
 *    afterwards, so the extra tiles inherit its texture page. Every other
 *    AddPrims call is declined and runs the original.
 *
 *    Some scenes (the coin toss) use a map that is only authored for the
 *    256-pixel view: beyond it the map holds tile 0, an empty filler. In such
 *    a "bounded" scene an empty band tile is continued from its own row's
 *    edge instead: the edge's repeating 2-tile pattern (the stands), its
 *    uniform edge tile, or else the nearest block of the view (the crowd).
 *
 * 2. Wrapped packets. The weather (rain/snow, OT entry 352) is a field that
 *    repeats every 256 pixels: each drop's x is (table x - scroll) & 0xFF.
 *    So does the screen wipe (OT entry 383, the fade to and from replays).
 *    The coin toss's stadium decorations (OT entry 255: waving flags, front-
 *    row fans, advertising boards) wrap at 256 the same way. Just before the
 *    frame's packet chain is sent to the GPU (0x800FB048, the linked-list DMA
 *    kick), each such packet that would show in a side band gets a copy
 *    shifted by 256. The copies are linked as one chain right after the OT
 *    entry's leading draw-mode packets, so they draw in the entry's mode and
 *    only links the game rewrites every frame are touched (the packet blocks
 *    themselves are chained once and must stay as the game left them).
 *
 * Both hooks are filters on leaf functions, so no guest code runs nested
 * inside them (save states and rewind stay available). At 4:3 (zero reveal)
 * the originals run alone.
 *
 * Netplay: a 16:9 match runs this renderer on every peer, in the shared
 * simulation (src/issd_netplay.c: the host's widescreen switch decides the
 * match view). Everything it writes is therefore part of the shared state,
 * and every decision is made from guest memory only: what one hook leaves
 * for the next (the frame's ordering table, the scene plan, the links it
 * redirected) lives in a small block of the arena, which is guest memory and
 * so travels with save states and rollback snapshots. Host-side variables
 * here are scratch buffers and diagnostics, never inputs.
 */
#include "cpu_state.h"
#include "mod_plugins.h"
#include "psx_netplay.h"

#include <stdint.h>
#include <stdio.h>

#define ISSD_WS_PLUGIN_ID "issd.widescreen"

/* Background layer records: one 0x803C-byte record, two 16 KiB packet blocks. */
#define LAYER_FIRST     0x801E1958u
#define LAYER_LIMIT     0x801E9994u
#define LAYER_SIZE      0x803Cu
#define LAYER_BLOCK_OFF 60u
#define LAYER_BLOCK_SZ  0x4000u
#define ADD_PRIMS       0x800F8860u /* AddPrims(ot, first, last) */
#define GPU_DMA_KICK    0x800FB048u /* linked-list DMA start: a0 = chain head */

/* Ordering-table entries (ot[k] at base + 4k; ot[0] is the pitch layer). */
#define OT_DECOR   255u  /* stadium decorations of bounded scenes */
#define OT_WEATHER 352u  /* rain / snow */
#define OT_WIPE    383u  /* screen wipe: 32 columns of 8x240 subtractive rects */

#define PKT_BYTES   16u
#define ARENA_TILES 1024u           /* per buffer; a 32:9 band needs < 900 */
#define TILE_BYTES  (2u * ARENA_TILES * PKT_BYTES)
#define WRAP_BYTES  0x4000u         /* per buffer: wrapped packet copies */
#define META_BYTES  256u            /* hook-to-hook state, see META_* */
#define ARENA_BYTES (TILE_BYTES + 2u * WRAP_BYTES + META_BYTES)

/* Arena metadata words (guest memory, so snapshot- and rollback-safe). */
#define META_OT_BASE   0u   /* [2] &ot[0] of each packet buffer, from AddPrims */
#define META_PENDING   2u   /* buffer whose table the next DMA kick sends, +1 */
#define META_BOUNDED   3u   /* that frame's layer is a bounded scene */
#define META_STRIP_Y0  4u   /* screen y of strip row 0 */
#define META_STRIPS    5u   /* [10] 40 strip lengths, one byte each */
#define META_LINKS     15u  /* [2 buffers][WRAP_SLOTS] {node, original next} */
#define WRAP_SLOTS     3u   /* weather, decorations, wipe */
#define META_WORDS     (META_LINKS + 2u * 2u * WRAP_SLOTS)

static uint32_t s_arena;
static uint32_t s_packets[ARENA_TILES * 4u];
static uint32_t s_wrap[WRAP_BYTES / 4u];
static unsigned long s_frames_extended;
static unsigned long s_tiles_last, s_filled_last, s_wrapped_last;
static volatile int s_reveal_last;
static int s_bounded;               /* diagnostics: last tile build */

static uint32_t meta_addr(uint32_t i) { return s_arena + TILE_BYTES + 2u * WRAP_BYTES + 4u * i; }
static uint32_t meta_rd(uint32_t i) { return psx_mod_read_word(meta_addr(i)); }
static void meta_wr(uint32_t i, uint32_t v) { (void)psx_mod_write_gpu_draw_memory(meta_addr(i), &v, 4u); }

static int16_t rd_s16(uint32_t a) { return (int16_t)psx_mod_read_half(a); }

static int issd_ws_reveal(void)
{
    if (!s_arena)
        return 0;
    /* Configured reveal: from the fixed 16:9 aspect and the guest's display
     * width only, so every peer and every resimulated frame agrees. */
    const int32_t r = psx_mod_widescreen_view_x_margin();
    if (r <= 0)
        return 0;
    return r > 256 ? 256 : (int)r;
}

/* One extra tile, encoded exactly as the original's 0x8001B548..0x8001B584. */
static uint32_t tile_word(uint32_t clut_hi, uint32_t e)
{
    const uint32_t u = ((e >> 1) & 0x80u) + (e & 0xFu) * 8u;
    const uint32_t v = ((e & 0x200u) << 6) + ((e & 0xF0u) << 7);
    return clut_hi | u | v;
}

typedef struct {
    int map_w, map_h;
    uint32_t super_map, block_map, tile_map;
} LayerMap;

/* Tile entry at a non-negative, tile-aligned map pixel: the renderer's
 * super-block -> 4x4 block -> tile lookup. */
static uint32_t map_entry(const LayerMap *m, int mx, int my)
{
    if (mx < 0 || my < 0)
        return 0;
    const int bx = mx / 256, by = my / 256;
    const uint32_t super_id = psx_mod_read_half(
        m->super_map + 2u * (uint32_t)((by % m->map_h) * m->map_w + bx % m->map_w));
    const int col = ((mx / 8) - bx * 32) / 4;
    const int row = ((my / 8) - by * 32) / 4;
    const uint32_t block_id = psx_mod_read_half(
        m->block_map + 2u * (uint32_t)(row * 8 + (int)super_id * 64 + col));
    return psx_mod_read_half(m->tile_map + block_id * 32u +
                             (uint32_t)(((my / 8) % 4) * 8 + ((mx / 8) % 4) * 2));
}

/* Seam strip length of one map row of a bounded scene, 0 if none: the
 * scene is authored to wrap a little inside the view (column P+1 repeats
 * column 1, P just under ncols), so columns 0..ncols-P are the strip
 * between two repeats of the centre piece (the stand between the
 * scoreboards). Columns count from the left view edge tile. */
static int seam_len(const LayerMap *m, int left_edge, int ncols, int my)
{
    const uint32_t c1 = map_entry(m, left_edge + 8, my);
    if (c1 == 0)
        return 0; /* filler matches everything */
    for (int P = ncols - 2; P >= ncols - 5 && P > 2; --P)
        if (map_entry(m, left_edge + 8 * (P + 1), my) == c1)
            return ncols - P + 1;
    return 0;
}

#define MAX_ROWS 40
static int s_strip[MAX_ROWS]; /* per view tile row: seam strip length */
static int s_strip_y0;        /* screen y of s_strip[0] (the row above) */

/* Per-row band rule of a bounded scene. The seam strip is found from the
 * matching rows and applies to every row between the first and the last of
 * them (rows whose right edge holds different art still belong to the same
 * stand); tiling just that strip outwards keeps the scoreboard out. */
static void plan_strips(const LayerMap *m, int left_edge, int ncols, int row0,
                        int last_row)
{
    int votes[8] = {0}, first = -1, last = -1;
    for (int r = 0; r < MAX_ROWS; ++r) {
        /* Only the rows on screen. */
        s_strip[r] = r >= 1 && row0 + r <= last_row
                         ? seam_len(m, left_edge, ncols, (row0 + r) * 8) : 0;
        if (s_strip[r] > 0 && s_strip[r] < 8) {
            ++votes[s_strip[r]];
            if (first < 0)
                first = r;
            last = r;
        }
    }
    int len = 0;
    for (int l = 1; l < 8; ++l)
        if (votes[l] > votes[len])
            len = l;
    for (int r = 0; r < MAX_ROWS; ++r)
        s_strip[r] = (len && votes[len] >= 4 && r >= first && r <= last) ? len : 0;
}

/* Continue an empty band tile of a bounded scene from its row: the seam
 * strip tiled outwards, else the edge's 2-tile pattern, its uniform edge
 * tile, or the nearest block of the view (the unique crowd rows). */
static uint32_t edge_fill(const LayerMap *m, int left_edge, int right_edge,
                          int strip, int mx, int my, int reveal)
{
    const int ncols = (right_edge - left_edge) / 8 + 1;
    const int c = mx >= left_edge ? (mx - left_edge) / 8 : -((left_edge - mx + 7) / 8);
    if (strip > 0)
        return map_entry(m, left_edge + 8 * (((c % strip) + strip) % strip), my);
    const int dir = c < 0 ? -1 : 1;
    const int edge = c < 0 ? left_edge : right_edge;
    const int k = c < 0 ? -c - 1 : c - ncols; /* 0 = next to the view */
    uint32_t e[4];
    for (int j = 0; j < 4; ++j)
        e[j] = map_entry(m, edge - dir * 8 * j, my);
    int src;
    if (e[0] == e[2] && e[1] == e[3])
        src = edge - dir * 8 * ((k & 1) ? 0 : 1); /* repeating 2-tile pattern */
    else if (e[0] == e[1])
        src = edge;                               /* uniform edge */
    else {
        const int n = (reveal + 15) / 8;          /* nearest block of the view */
        src = edge - dir * 8 * (n - 1 - (k % n));
    }
    return map_entry(m, src, my);
}

/* Build the side-band tiles for one layer block into s_packets. The chain's
 * final tag is left for the caller. Returns the tile count. */
static uint32_t issd_ws_build_bands(uint32_t layer, uint32_t db, int reveal)
{
    const uint32_t block = layer + LAYER_BLOCK_OFF + (db << 14);

    const int scx = rd_s16(layer + 14);
    const int scy = rd_s16(layer + 18);
    const int fx = scx % 32; /* MIPS/C truncating remainder, as the original */
    const int fy = scy % 32;
    LayerMap m;
    m.map_w = psx_mod_read_half(layer + 52);
    m.map_h = psx_mod_read_half(layer + 54);
    if (m.map_w <= 0 || m.map_h <= 0)
        return 0;
    m.super_map = psx_mod_read_word(layer + 40);
    m.block_map = psx_mod_read_word(layer + 44);
    m.tile_map = psx_mod_read_word(layer + 48);
    /* GetClut(0, y) at 0x800F86C4, shifted into the UV word's high half. */
    const uint32_t clut_hi = ((psx_mod_read_half(layer + 58) << 6) & 0xFFFFu) << 16;
    const uint32_t tag_len = psx_mod_read_word(block) & 0xFF000000u;
    const uint32_t cmd = psx_mod_read_word(block + 4);

    /* Bounded scene: the map holds only filler just outside the view. */
    const int left_edge = (scx / 8) * 8, right_edge = ((scx + 255) / 8) * 8;
    int filler = 0, probes = 0;
    if (scx >= 8 && scy >= 0) {
        for (int y = 0; y < 240; y += 8, probes += 2) {
            filler += map_entry(&m, left_edge - 8, scy + y) == 0;
            filler += map_entry(&m, right_edge + 8, scy + y) == 0;
        }
    }
    s_bounded = probes && filler * 5 >= probes * 4;
    const int row0 = scy / 8 - 1; /* s_strip[0] is the row above the view */
    if (s_bounded) {
        plan_strips(&m, left_edge, (right_edge - left_edge) / 8 + 1, row0,
                    (scy + 239) / 8);
        s_strip_y0 = row0 * 8 - scy;
    }
    /* The DMA kick wraps decorations by this plan: hand it over in guest
     * memory. */
    {
        uint32_t meta[2 + 10];
        meta[0] = (uint32_t)s_bounded;
        meta[1] = (uint32_t)(s_bounded ? s_strip_y0 : 0);
        for (int w = 0; w < 10; ++w) {
            meta[2 + w] = 0;
            for (int b = 0; b < 4; ++b)
                meta[2 + w] |= (uint32_t)(s_bounded ? (s_strip[4 * w + b] & 0xFF) : 0) << (8 * b);
        }
        (void)psx_mod_write_gpu_draw_memory(meta_addr(META_BOUNDED), meta, sizeof meta);
    }

    const int x_lo = -reveal - 7;      /* tile x range shown with the reveal */
    const int x_hi = 255 + reveal;
    const int t4_lo = -((reveal + 63) / 32) * 32;
    const int t4_hi = 288 + ((reveal + 31) / 32) * 32;
    const uint32_t out = s_arena + (db & 1u) * ARENA_TILES * PKT_BYTES;
    uint32_t n = 0, filled = 0;

    for (int t5 = 0; t5 < 288; t5 += 32) {
        for (int t4 = t4_lo; t4 < t4_hi; t4 += 32) {
            const int a1 = scx + t4;
            const int t0 = scy + t5;
            const int bx = a1 / 256;
            const int by = t0 / 256;
            const int sx = bx % m.map_w;
            const int sy = by % m.map_h;
            const uint32_t super_id =
                psx_mod_read_half(m.super_map + 2u * (uint32_t)(sy * m.map_w + sx));
            const int col = ((a1 / 8) - bx * 32) / 4;
            const int row = ((t0 / 8) - by * 32) / 4;
            const uint32_t block_id = psx_mod_read_half(
                m.block_map + 2u * (uint32_t)(row * 8 + (int)super_id * 64 + col));
            uint32_t entry = m.tile_map + block_id * 32u;
            const int stock_block = t4 >= 0 && t4 < 288;

            for (int y = t5 - fy; y < t5 - fy + 32; y += 8) {
                if ((uint32_t)(y + 7) >= 247u) {
                    entry += 8;
                    continue;
                }
                for (int x = t4 - fx; x < t4 - fx + 32; x += 8, entry += 2) {
                    if (x < x_lo || x > x_hi)
                        continue;
                    if (stock_block && (uint32_t)(x + 7) < 263u)
                        continue; /* the original already drew it */
                    if (n >= ARENA_TILES)
                        goto done;
                    uint32_t e = psx_mod_read_half(entry);
                    const int mx = scx + x, my = scy + y;
                    if (s_bounded && e == 0 && (mx < left_edge || mx > right_edge)) {
                        const int r = my / 8 - row0;
                        e = edge_fill(&m, left_edge, right_edge,
                                      (r >= 0 && r < MAX_ROWS) ? s_strip[r] : 0,
                                      mx, my, reveal);
                        ++filled;
                    }
                    uint32_t *p = &s_packets[n * 4u];
                    p[0] = tag_len | ((out + (n + 1u) * PKT_BYTES) & 0x00FFFFFFu);
                    p[1] = cmd;
                    p[2] = ((uint32_t)(uint16_t)y << 16) | (uint16_t)x;
                    p[3] = tile_word(clut_hi, e);
                    ++n;
                }
            }
        }
    }
done:
    s_tiles_last = n;
    s_filled_last = filled;
    return n;
}

static int issd_ws_add_prims(struct CPUState *cpu, uint32_t address)
{
    /* Revision guard: AddPrims must start with lui a3, 0xff. */
    if (psx_mod_read_word(0x80000000u | (address & 0x1FFFFFFFu)) != 0x3C0700FFu)
        return 0;
    const uint32_t ot = cpu->gpr[4];
    const uint32_t first = cpu->gpr[5];
    const uint32_t last = cpu->gpr[6];
    const int reveal = issd_ws_reveal();
    s_reveal_last = reveal;
    if (!reveal)
        return 0;
    uint32_t layer = 0, db = 0;
    for (uint32_t l = LAYER_FIRST; l < LAYER_LIMIT; l += LAYER_SIZE) {
        for (uint32_t b = 0; b < 2; ++b) {
            const uint32_t block = l + LAYER_BLOCK_OFF + (b << 14);
            if (first == block && last == block + LAYER_BLOCK_SZ - PKT_BYTES) {
                layer = l;
                db = b;
            }
        }
    }
    if (!layer)
        return 0; /* not the pitch tile block: run the stock AddPrims */

    /* The pitch layer sits in ot[0]: this buffer's table base, for the DMA
     * kick that sends it. */
    meta_wr(META_OT_BASE + db, 0x80000000u | (ot & 0x1FFFFFFFu));
    meta_wr(META_PENDING, db + 1u);

    const uint32_t n = issd_ws_build_bands(layer, db, reveal);
    const uint32_t ot_word = psx_mod_read_word(ot);
    const uint32_t last_tag = psx_mod_read_word(last);
    uint32_t last_next = ot_word & 0x00FFFFFFu; /* stock: last -> old OT head */
    if (n) {
        const uint32_t out = s_arena + db * ARENA_TILES * PKT_BYTES;
        const uint32_t len = s_packets[0] & 0xFF000000u;
        s_packets[(n - 1u) * 4u] = len | (ot_word & 0x00FFFFFFu);
        if (psx_mod_write_gpu_draw_memory(out, s_packets, n * PKT_BYTES)) {
            (void)psx_mod_set_host_gpu_draw_range(0, s_arena, ARENA_BYTES);
            last_next = out & 0x00FFFFFFu;
            ++s_frames_extended;
        }
    }
    /* AddPrims: last -> (extra tiles ->) old head; OT head -> first. */
    psx_mod_write_word(last, (last_tag & 0xFF000000u) | last_next);
    psx_mod_write_word(ot, (ot_word & 0xFF000000u) | (first & 0x00FFFFFFu));
    return 1;
}

/* Word indices (after the tag) of a drawing packet's vertex xy words, and a
 * sprite's width. Returns the vertex count, 0 for packets left alone. */
static int packet_xs(uint32_t op, uint32_t words, int idx[4], int *sprite_w)
{
    *sprite_w = 0;
    if (op >= 0x20u && op < 0x40u) {            /* polygons */
        const int verts = (op & 0x08u) ? 4 : 3;
        const int shaded = (op & 0x10u) != 0, tex = (op & 0x04u) != 0;
        const int stride = 1 + tex + shaded;    /* [colour] xy [uv] per vertex */
        if ((int)words != 1 + verts * stride - shaded)
            return 0;
        for (int v = 0; v < verts; ++v)
            idx[v] = 1 + v * stride;
        return verts;
    }
    if (op >= 0x60u && op < 0x80u && words >= 2u) { /* rectangles / sprites */
        const uint32_t size = (op >> 3) & 3u;
        *sprite_w = size == 1u ? 1 : size == 2u ? 8 : size == 3u ? 16 : -1;
        idx[0] = 1;
        return 1;
    }
    return 0;
}

#define WRAP_MAX_PACKETS 1024

/* Links this plugin redirected, per packet buffer and wrapped entry (arena
 * metadata): a draw-mode packet the game does not re-link every frame still
 * points at the previous copies, and the walk follows its original
 * successor. */
static uint32_t link_node(uint32_t db, uint32_t slot) { return meta_rd(META_LINKS + (db * WRAP_SLOTS + slot) * 2u); }
static uint32_t link_orig(uint32_t db, uint32_t slot) { return meta_rd(META_LINKS + (db * WRAP_SLOTS + slot) * 2u + 1u); }
static void link_set(uint32_t db, uint32_t slot, uint32_t node, uint32_t orig)
{
    const uint32_t v[2] = {node, orig};
    (void)psx_mod_write_gpu_draw_memory(meta_addr(META_LINKS + (db * WRAP_SLOTS + slot) * 2u), v, sizeof v);
}

typedef struct {
    int strip_y0;
    uint8_t strip[MAX_ROWS];
} DecorPlan;

static int in_arena(uint32_t addr24)
{
    const uint32_t a = 0x80000000u | addr24, lo = s_arena;
    return s_arena && a >= lo && a < lo + ARENA_BYTES;
}

/* Copy the packets of ot[k] that would show in a side band, shifted by 256
 * pixels, and link the copies as one chain right after the entry's leading
 * draw-mode packets: they draw in the entry's own mode, and only links the
 * game rewrites every frame (the OT word, AddPrim'd draw-mode tags) change. */
static void wrap_ot_entry(uint32_t base, uint32_t k, int reveal, uint32_t out,
                          uint32_t *used, uint32_t cap, unsigned *copies,
                          uint32_t db, uint32_t slot, const DecorPlan *plan)
{
    const uint32_t lnode = link_node(db, slot), lorig = link_orig(db, slot);
    static uint32_t list[WRAP_MAX_PACKETS];
    const uint32_t stop = (base + 4u * (k + 1u)) & 0x00FFFFFFu;
    uint32_t count = 0;
    uint32_t node = base + 4u * k, insert_at = node;
    int leading = 1;
    for (;;) {
        uint32_t next = psx_mod_read_word(node) & 0x00FFFFFFu;
        if (in_arena(next) && node == lnode)
            next = lorig; /* our link from an earlier frame */
        /* The table's last entry (the wipe) ends the whole chain. */
        if (next == stop || next == 0x00FFFFFFu)
            break;
        if (next == 0 || count == WRAP_MAX_PACKETS || in_arena(next))
            return; /* malformed: leave it alone */
        node = 0x80000000u | next;
        const uint32_t words = psx_mod_read_word(node) >> 24;
        const uint32_t op = words ? psx_mod_read_word(node + 4u) >> 24 : 0u;
        if (leading && (words == 0u || op >= 0xE0u)) {
            insert_at = node; /* draw-mode / empty packet: insert after it */
            continue;
        }
        leading = 0;
        list[count++] = node;
    }
    const uint32_t start = *used;
    uint32_t prev_off = 0, n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t pkt = list[i];
        const uint32_t words = psx_mod_read_word(pkt) >> 24;
        if (words < 2u || words > 15u)
            continue;
        const uint32_t op = psx_mod_read_word(pkt + 4u) >> 24;
        int idx[4], sw = 0;
        const int nv = packet_xs(op, words, idx, &sw);
        if (!nv)
            continue;
        int x0 = 32767, x1 = -32768;
        for (int v = 0; v < nv; ++v) {
            const int x = (int16_t)(psx_mod_read_word(pkt + 4u * (uint32_t)(idx[v] + 1)) & 0xFFFFu);
            x0 = x < x0 ? x : x0;
            x1 = x > x1 ? x : x1;
        }
        if (sw < 0) /* free-size rectangle: width in the last word */
            sw = (int)(psx_mod_read_word(pkt + 4u * words) & 0x3FFu);
        if (sw > 0)
            x1 = x0 + sw - 1;
        if (plan) {
            /* Decorations in seam rows wrap only from the stand strip at
             * the view edges; the centre piece's own (the scoreboard
             * clock) stays single. */
            const int y = (int16_t)(psx_mod_read_word(pkt + 4u * (uint32_t)(idx[0] + 1)) >> 16);
            const int r = (y - plan->strip_y0) >> 3;
            const int strip = (r >= 0 && r < MAX_ROWS) ? plan->strip[r] : 0;
            if (strip && x0 >= strip * 8 && x1 <= 255 - strip * 8)
                continue;
        }
        for (int s = -256; s <= 256; s += 512) {
            if (x1 + s < -reveal || x0 + s > 255 + reveal)
                continue; /* the copy would not reach a band */
            const uint32_t bytes = (words + 1u) * 4u;
            if (*used + bytes > cap)
                goto link;
            uint32_t *c = &s_wrap[*used / 4u];
            for (uint32_t w = 1; w <= words; ++w)
                c[w] = psx_mod_read_word(pkt + 4u * w);
            for (int v = 0; v < nv; ++v) {
                uint32_t *xy = &c[idx[v] + 1];
                *xy = (*xy & 0xFFFF0000u) | (uint16_t)((int16_t)(*xy & 0xFFFFu) + s);
            }
            c[0] = words << 24;
            if (n) /* previous copy -> this copy */
                s_wrap[prev_off / 4u] |= (out + *used) & 0x00FFFFFFu;
            prev_off = *used;
            *used += bytes;
            ++n;
        }
    }
link:
    {
        /* insert_at -> copies -> its original successor (or, with no
         * copies this frame, restore the original link). */
        const uint32_t at_tag = psx_mod_read_word(insert_at);
        uint32_t orig = at_tag & 0x00FFFFFFu;
        if (in_arena(orig) && insert_at == lnode)
            orig = lorig;
        if (!n) {
            if (orig != (at_tag & 0x00FFFFFFu))
                psx_mod_write_word(insert_at, (at_tag & 0xFF000000u) | orig);
            if (lnode)
                link_set(db, slot, 0, 0);
            return;
        }
        s_wrap[prev_off / 4u] |= orig;
        psx_mod_write_word(insert_at, (at_tag & 0xFF000000u) | ((out + start) & 0x00FFFFFFu));
        link_set(db, slot, insert_at, orig);
        *copies += n;
    }
}

static int issd_ws_world_scene(void);

/* GPU linked-list DMA kick: the frame's ordering table is complete. */
static int issd_ws_dma_kick(struct CPUState *cpu, uint32_t address)
{
    (void)cpu;
    /* Revision guard: lui v1, 0x400 */
    if (psx_mod_read_word(0x80000000u | (address & 0x1FFFFFFFu)) != 0x3C030400u)
        return 0;
    if (!s_arena)
        return 0;
    const int reveal = issd_ws_reveal();
    if (!reveal) {
        /* No reveal (the display left the wide configuration): restore any
         * draw-mode link still pointing at old copies. Decided from guest
         * memory alone, so every peer does the same. */
        for (uint32_t b = 0; b < 2; ++b)
            for (uint32_t k = 0; k < WRAP_SLOTS; ++k) {
                const uint32_t node = link_node(b, k);
                if (!node)
                    continue;
                const uint32_t tag = psx_mod_read_word(node);
                if (in_arena(tag & 0x00FFFFFFu))
                    psx_mod_write_word(node, (tag & 0xFF000000u) | link_orig(b, k));
                link_set(b, k, 0, 0);
            }
        return 0;
    }
    const uint32_t pending = meta_rd(META_PENDING);
    if (pending < 1u || pending > 2u)
        return 0;
    const uint32_t db = pending - 1u;
    const uint32_t base = meta_rd(META_OT_BASE + db);
    meta_wr(META_PENDING, 0); /* consumed: the next layer AddPrims sets it */
    if (!base)
        return 0;
    const uint32_t out = s_arena + TILE_BYTES + db * WRAP_BYTES;
    uint32_t used = 0;
    unsigned copies = 0;
    wrap_ot_entry(base, OT_WEATHER, reveal, out, &used, WRAP_BYTES, &copies, db, 0, NULL);
    if (meta_rd(META_BOUNDED)) {
        DecorPlan plan;
        plan.strip_y0 = (int32_t)meta_rd(META_STRIP_Y0);
        for (uint32_t w = 0; w < 10; ++w) {
            const uint32_t v = meta_rd(META_STRIPS + w);
            for (uint32_t b = 0; b < 4; ++b)
                plan.strip[4 * w + b] = (uint8_t)(v >> (8 * b));
        }
        wrap_ot_entry(base, OT_DECOR, reveal, out, &used, WRAP_BYTES, &copies, db, 1, &plan);
    }
    /* The fade-to-black wipe (pause menu -> replay and back): its columns
     * only span the 256-pixel view, so the bands would keep showing the
     * pitch and HUD beside a black screen. The wipe repeats every 256
     * pixels like the weather. */
    wrap_ot_entry(base, OT_WIPE, reveal, out, &used, WRAP_BYTES, &copies, db, 2, NULL);
    if (used && psx_mod_write_gpu_draw_memory(out, s_wrap, used))
        (void)psx_mod_set_host_gpu_draw_range(0, s_arena, ARENA_BYTES);
    s_wrapped_last = copies;
    return 0; /* the original kick runs */
}

/* Native-wide world classifier: the match is built from 8x8 sprites with no
 * GTE geometry, so the generic classifier presents it as a 4:3 2D screen.
 * The pitch layer's active flag marks the scenes this plugin widens. */
static int issd_ws_world_scene(void)
{
    return s_arena && rd_s16(LAYER_FIRST) != 0;
}

static void issd_ws_activate(void)
{
    (void)psx_mod_set_fixed_display_aspect(16, 9);
    if (!s_arena) {
        s_arena = psx_mod_alloc_gpu_dma_memory(ARENA_BYTES, 16);
        if (!s_arena)
            fprintf(stderr, "issd: widescreen packet arena unavailable; "
                            "pitch edges stay 4:3\n");
        else {
            static const uint32_t zero[META_BYTES / 4u];
            (void)psx_mod_write_gpu_draw_memory(meta_addr(0), zero, META_BYTES);
        }
    }
    psx_mod_set_world_scene_predicate(issd_ws_world_scene);
    fprintf(stdout, "issd: widescreen 16:9 active (arena 0x%08X)\n", s_arena);
}

static int issd_ws_command(const char *args, char *reply, int cap)
{
    (void)args;
    char strips[MAX_ROWS + 1];
    for (int r = 0; r < MAX_ROWS; ++r)
        strips[r] = (char)('0' + (s_strip[r] < 10 ? s_strip[r] : 9));
    strips[MAX_ROWS] = 0;
    return snprintf(reply, (size_t)cap,
                    "{\"arena\":\"0x%08X\",\"reveal\":%d,\"frames\":%lu,"
                    "\"tiles_last\":%lu,\"bounded\":%d,\"filled_last\":%lu,"
                    "\"wrapped_last\":%lu,\"strips\":\"%s\",\"strip_y0\":%d}",
                    s_arena, s_reveal_last, s_frames_extended, s_tiles_last,
                    s_bounded, s_filled_last, s_wrapped_last, s_bounded ? strips : "",
                    s_strip_y0);
}

PSX_MOD_CONSTRUCTOR(issd_register_widescreen_plugin)
{
    const int rc_act =
        psx_mod_register_activation_plugin(ISSD_WS_PLUGIN_ID, issd_ws_activate);
    /* Filter hooks (not function overrides): own-view netplay plugins may
     * only use entry/filter hooks, which run inside this peer's local-view
     * draw. Both addresses are in [recompiler] mod_function_entry_funcs. */
    const int rc_filter = psx_mod_register_function_filter_plugin(
        ISSD_WS_PLUGIN_ID, ADD_PRIMS, issd_ws_add_prims);
    const int rc_kick = psx_mod_register_function_filter_plugin(
        ISSD_WS_PLUGIN_ID, GPU_DMA_KICK, issd_ws_dma_kick);
    if (!rc_act || !rc_filter || !rc_kick) /* registration returns 1 on success */
        fprintf(stderr, "issd: widescreen plugin registration failed "
                        "(activation %d, filters %d/%d)\n", rc_act, rc_filter, rc_kick);
    /* Read-only status: {"cmd":"mod_cmd","name":"issd_ws"} */
    (void)psx_mod_register_command("issd_ws", issd_ws_command);
}
