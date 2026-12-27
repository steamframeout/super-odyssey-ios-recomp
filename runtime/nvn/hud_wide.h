// The game's HUD in a picture that isn't 16:9 (runtime/hle/odyssey_wide.c), for both renderers: which layout panes cover the
// screen, and how far the HUD's own layouts move to reach the picture's edges. Included once by each (vulkan/exec.c,
// renderer.m), after its draw state `st`, and `ui_mark` / `ui_anchored` (CMD_UI_MARK).
#pragma once
#include <math.h>
#include "settings.h"

// ---- the HUD at the edges of a wide picture (setting hud_position; runtime/hle/odyssey_wide.c makes the layouts' space
// wider, -640k..640k, and shows the 16:9 HUD in its middle). A layout anchored to the screen (odyssey_120.c layout_draw)
// whose panes stayed on one side of the middle in its last frame is moved by (k - 1) x 640 to that side: its corner
// of the 16:9 screen becomes the picture's corner. Its extent is gathered from its panes' ui2d vertex uniforms (the
// pane's rect through its model-view, layout units). A pane that covers the screen (stretched already) stays.
// The same in a picture narrower than 16:9 (16:10, 4:3, Fill on a Steam Deck; k < 1): there the HUD keeps its shape
// across the picture's width and is shorter than it, centred - the counters sat (1 / k - 1) x 360 units below the top
// (135 lines of 1080 at 4:3, 40 of a Steam Deck's 800). A layout whose panes stayed above or below the middle moves up
// or down by that much: to the picture's top or bottom edge, whatever the setting (it is for wide pictures).
// ODYSSEY_HUD_EDGES_Y=0: not in narrow pictures (as before).
#define HUD_NL 64
static struct {
    uint64_t id, frame;
    float lo, hi, plo, phi, cur, ylo, yhi, pylo, pyhi, cury;
    float olo, ohi, oylo, oyhi, polo, pohi, poylo, poyhi;  // (its other draws' origins: a layout with no pane draw)
} hud_lay[HUD_NL];
// The layouts' projection's x and y scale, from the last pane draw (its uniforms hold the projection, then the
// model-view): another kind of draw (128 bytes: the Power Moon row under the coins, CounterShine) holds the two
// multiplied - its translation over these is its origin in layout units.
static float hud_p00, hud_p11;
static float hud_edge_extent(const float *u, uint64_t size, float *lo, float *hi, float *ylo, float *yhi) {
    if (!u || size != 560 || !(u[0] > 0)) return 0;
    float w = u[132], h = u[133], l = u[134], t = u[135];
    if (!(w > 0) || !(h > 0) || !(w < 1e5f) || !(h < 1e5f)) return 0;
    *lo = *ylo = 1e9f, *hi = *yhi = -1e9f;
    for (int i = 0; i < 4; i++) {
        float x = l + (i & 1 ? w : 0), y = t - (i & 2 ? h : 0), X = u[16] * x + u[17] * y + u[19], Y = u[20] * x + u[21] * y + u[23];
        *lo = fminf(*lo, X), *hi = fmaxf(*hi, X), *ylo = fminf(*ylo, Y), *yhi = fmaxf(*yhi, Y);
    }
    return 1;
}
// layout units to move this draw by, to the right (k > 1) or up (k < 1) (0: none)
static float hud_edge_shift(float k, float *up) {
    *up = 0;
    static int narrow = -1;
    if (narrow < 0) { const char *e = getenv("ODYSSEY_HUD_EDGES_Y"); narrow = !e || !*e || atoi(e) != 0; }
    bool wide = k > 1.01f, tall = k < 0.99f && narrow;
    // (the option - "HUD position (wide)" - is for wide pictures: Centered keeps a 16:9 box there. A narrow picture has
    // no such box to keep: its HUD always goes to the top and bottom edges)
    if (!ui_mark || !ui_anchored || !(tall || (wide && g_settings.hud_edges))) return 0;
    uint64_t frame = renderer_present_count();
    int i = 0, free_i = -1, old = 0;
    for (; i < HUD_NL && hud_lay[i].id != ui_anchored; i++) {
        if (!hud_lay[i].id && free_i < 0) free_i = i;
        if (hud_lay[i].frame < hud_lay[old].frame) old = i;
    }
    if (i == HUD_NL) {
        i = free_i >= 0 ? free_i : old;
        hud_lay[i] = (typeof(hud_lay[0])){ui_anchored, frame, 1e9f, -1e9f, 1e9f, -1e9f, 0, 1e9f, -1e9f, 1e9f, -1e9f, 0,
                                          1e9f, -1e9f, 1e9f, -1e9f, 1e9f, -1e9f, 1e9f, -1e9f};
    }
    if (hud_lay[i].frame != frame) {  // a new frame: the last one's extent decides
        // (the last frame it was drawn in, however long ago: a layout skipped for a frame kept flipping between the
        // middle and the edge)
        if (hud_lay[i].lo <= hud_lay[i].hi) hud_lay[i].plo = hud_lay[i].lo, hud_lay[i].phi = hud_lay[i].hi;
        if (hud_lay[i].ylo <= hud_lay[i].yhi) hud_lay[i].pylo = hud_lay[i].ylo, hud_lay[i].pyhi = hud_lay[i].yhi;
        if (hud_lay[i].olo <= hud_lay[i].ohi) hud_lay[i].polo = hud_lay[i].olo, hud_lay[i].pohi = hud_lay[i].ohi;
        if (hud_lay[i].oylo <= hud_lay[i].oyhi) hud_lay[i].poylo = hud_lay[i].oylo, hud_lay[i].poyhi = hud_lay[i].oyhi;
        hud_lay[i].lo = hud_lay[i].ylo = 1e9f, hud_lay[i].hi = hud_lay[i].yhi = -1e9f, hud_lay[i].frame = frame;
        hud_lay[i].olo = hud_lay[i].oylo = 1e9f, hud_lay[i].ohi = hud_lay[i].oyhi = -1e9f;
        hud_lay[i].cur = hud_lay[i].cury = 0;
    }
    float lo, hi, ylo, yhi;
    const float *u = (const float *)(uintptr_t)st.ubuf[0][0].addr;
    bool pane = hud_edge_extent(u, st.ubuf[0][0].size, &lo, &hi, &ylo, &yhi);
    if (pane) hud_p00 = u[0], hud_p11 = u[5];
    // (another draw with its own matrix - projection x model-view, the projection's perspective row 0 0 -1 w: its origin)
    bool other = !pane && u && st.ubuf[0][0].size == 128 && hud_p00 > 0 && hud_p11 > 0 && fabsf(u[14] + 1) < 0.01f &&
                 fabsf(u[15]) > 1;
    float ox = other ? u[3] / hud_p00 : 0, oy = other ? u[7] / hud_p11 : 0;
    if (other && !(fabsf(ox) < 1e4f && fabsf(oy) < 1e4f)) other = false;
    if (other) {
        hud_lay[i].olo = fminf(hud_lay[i].olo, ox), hud_lay[i].ohi = fmaxf(hud_lay[i].ohi, ox);
        hud_lay[i].oylo = fminf(hud_lay[i].oylo, oy), hud_lay[i].oyhi = fmaxf(hud_lay[i].oyhi, oy);
    }
    float kx = wide ? k : 1.0f;  // (the layouts' space is 1280 kx wide, 720 high)
    bool across = pane && hi - lo >= 1280 * kx - 40, over = pane && yhi - ylo >= 720 - 40;
    if (!pane) lo = ylo = 1e9f, hi = yhi = -1e9f;
    if (across) lo = -1e8f, hi = 1e8f;  // (a pane across the screen: a screen, not the HUD)
    if (over) ylo = -1e8f, yhi = 1e8f;
    hud_lay[i].lo = fminf(hud_lay[i].lo, lo), hud_lay[i].hi = fmaxf(hud_lay[i].hi, hi);
    hud_lay[i].ylo = fminf(hud_lay[i].ylo, ylo), hud_lay[i].yhi = fmaxf(hud_lay[i].yhi, yhi);
    // a pane moves when it and its layout's last frame are on one side; another draw (text: its own uniforms) goes with
    // the pane before it - the first draw of a layout, or one after a pane across the screen, stays (a menu's picture)
    float shift = hud_lay[i].cur;
    // (a layout with no pane draw in its last frame - the Power Moon row, CounterShine: it stayed in the middle while the
    // coins above it went to the edge, kertel1991 2026-12-07 - goes by its other draws' origins)
    bool by_other = other && !(hud_lay[i].plo <= hud_lay[i].phi) && hud_lay[i].polo <= hud_lay[i].pohi;
    if (pane || by_other) {  // (the HUD's own layouts only - odyssey_120.c: by its middle; not one across the screen, nor a pane that is)
        float plo = by_other ? hud_lay[i].polo : hud_lay[i].plo, phi = by_other ? hud_lay[i].pohi : hud_lay[i].phi;
        float mid = (plo + phi) * 0.5f;
        bool known = wide && plo <= phi && phi - plo < 1280 * kx - 40 && !across;
        bool left = known && mid < -100, right = known && mid > 100;
        shift = hud_lay[i].cur = left ? -(k - 1) * 640.0f : right ? (k - 1) * 640.0f : 0;
        // (narrow: a pane across the width - a band along the bottom or top, stretched to the edge by draw_ - stays too)
        float pylo = by_other ? hud_lay[i].poylo : hud_lay[i].pylo, pyhi = by_other ? hud_lay[i].poyhi : hud_lay[i].pyhi;
        float ymid = (pylo + pyhi) * 0.5f;
        bool yknown = tall && pylo <= pyhi && pyhi - pylo < 720 - 40 && !over && hi - lo < 1280 - 40;
        bool below = yknown && ymid < -100, above = yknown && ymid > 100;
        hud_lay[i].cury = above ? (1 / k - 1) * 360.0f : below ? -(1 / k - 1) * 360.0f : 0;
    }
    *up = hud_lay[i].cury;
    static int lg = -1;
    if (lg < 0) lg = getenv("ODYSSEY_LOG_HUD_EDGES") != NULL;
    if (lg && frame % 120 == 0)
        LOG("[hud-edge] frame %llu layout %llx draw %s x %.0f..%.0f y %.0f..%.0f (size %llu), last frame x %.0f..%.0f y %.0f..%.0f: shift %.0f up %.0f\n",
            (unsigned long long)frame, (unsigned long long)ui_anchored, u && st.ubuf[0][0].size == 560 ? "pane" : "other",
            lo, hi, ylo, yhi, (unsigned long long)st.ubuf[0][0].size, hud_lay[i].plo, hud_lay[i].phi, hud_lay[i].pylo, hud_lay[i].pyhi,
            shift, *up);
    return shift;
}

// (wide screen, draw_) A layout pane that covers the screen: its ui2d vertex uniforms (560 bytes: the projection in
// floats 0-15, the pane's model-view rows 16-27, its rect 132-135: width, height, left, top; y up) put it across all
// of the 16:9 screen's -640..640 (a background band, a dimmer, a fade, a captured image), or magnify it 2.5 times or
// more: the scene transitions' masks (a hole and the black around it, 5 panes scaled about 3 times: stretched
// together, each alone wouldn't cover the sides; the HUD itself is never above 1).
// tall (optional): it also covers the 16:9 screen's whole height (-360..360) - a background, not a band across it
static float ui2d_ylo, ui2d_yhi;  // (the last pane ui2d_covers_screen found across the screen: its bottom and top, -360..360)
static bool ui2d_covers_screen(const float *u, uint64_t size, bool *tall) {
    if (tall) *tall = false;
    ui2d_ylo = ui2d_yhi = 0;
    if (!u || size != 560) return false;
    if (!(u[0] > 0) || u[1] != 0 || u[2] != 0 || u[14] != -1 || u[12] != 0 || u[13] != 0) return false;  // (layouts' perspective)
    float w = u[132], h = u[133], l = u[134], t = u[135];
    if (!(w > 0) || !(h > 0) || !(w < 1e5f) || !(h < 1e5f)) return false;
    if (hypotf(u[16], u[20]) >= 2.5f || hypotf(u[17], u[21]) >= 2.5f) { if (tall) *tall = true; return true; }
    float lo = 1e9f, hi = -1e9f, ylo = 1e9f, yhi = -1e9f;
    for (int i = 0; i < 4; i++) {
        float x = l + (i & 1 ? w : 0), y = t - (i & 2 ? h : 0), X = u[16] * x + u[17] * y + u[19], Y = u[20] * x + u[21] * y + u[23];
        lo = fminf(lo, X), hi = fmaxf(hi, X), ylo = fminf(ylo, Y), yhi = fmaxf(yhi, Y);
    }
    if (tall) *tall = ylo <= -359.0f && yhi >= 359.0f;
    ui2d_ylo = ylo, ui2d_yhi = yhi;
    return lo <= -639.0f && hi >= 639.0f;
}
