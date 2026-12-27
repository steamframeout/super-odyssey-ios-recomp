// The picture and the touch controls on an iPhone's screen (layout.h).
//
//   landscape (any iPhone, iPhone Duo's outer and inner display): the picture fills the screen, controls over it in the
//     lower corners, where thumbs are;
//   portrait: the picture across the top and the controls in the space below it - or, with a controller, the whole screen;
//   partly folded with the fold across (a small laptop): the picture on the upper half, the controls on the lower one, and
//     nothing on the fold. Folded like a book the picture stays whole: the fold runs down its middle and the
//     controls are at the sides anyway.
#include "layout.h"

#include <math.h>
#include <string.h>

static double clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

static void put(LLayout *l, int id, double x, double y, double w, double h) { l->c[id] = (LControl){x, y, w, h, true}; }

// The controls in r (already clear of the system's edges). `over`: they lie on the picture.
static void controls(LLayout *l, LRect r, double scale, bool over) {
    // One unit is a face button, 54 points on a phone held sideways. The groups need about 11.6 x 5.7 units side by side.
    double u = 54 * scale;
    u = fmin(u, fmin(r.w / 10.6, r.h / 5.75));
    l->unit = u;
    double x0 = r.x, x1 = r.x + r.w, y0 = r.y, y1 = r.y + r.h;
    // on a big screen the groups stay in reach of the thumbs: near the lower corners, not at mid-height
    double sx = x0 + 1.75 * u, sy = y1 - 1.75 * u - (over ? 0.35 * u : 0.15 * u);
    double fx = x1 - 1.85 * u, fy = sy;
    if (!over) {  // a panel of their own: centred in its height below the shoulder row
        double top = y0 + 1.15 * u, mid = (top + y1) / 2;
        sy = fy = clamp(mid - 0.45 * u, top + 1.6 * u, y1 - 1.6 * u);
    }
    put(l, TC_LSTICK, sx, sy, 3.0 * u, 3.0 * u);
    double k = 1.08 * u;  // Nintendo's diamond: A right, B down, X up, Y left
    put(l, TC_A, fx + k, fy, u, u);
    put(l, TC_B, fx, fy + k, u, u);
    put(l, TC_X, fx, fy - k, u, u);
    put(l, TC_Y, fx - k, fy, u, u);
    // the D-pad between the stick and the middle, low
    double dx = sx + 2.75 * u, dy = y1 - 1.0 * u, d = 0.62 * u;
    put(l, TC_UP, dx, dy - d, d, d);
    put(l, TC_DOWN, dx, dy + d, d, d);
    put(l, TC_LEFT, dx - d, dy, d, d);
    put(l, TC_RIGHT, dx + d, dy, d, d);
    // stick clicks: small, inside of the two groups
    put(l, TC_LCLICK, sx + 1.95 * u, sy - 1.35 * u, 0.66 * u, 0.66 * u);
    put(l, TC_RCLICK, fx - 2.45 * u, fy + 1.35 * u, 0.66 * u, 0.66 * u);
    // shoulders: over the thumbs' groups (landscape), or along the panel's top
    double bw = 1.45 * u, bh = 0.82 * u, by, by2;
    if (over) {
        by = sy - 2.35 * u, by2 = by;
        put(l, TC_ZL, x0 + 0.85 * u, by, bw, bh);
        put(l, TC_L, x0 + 2.45 * u, by2, bw, bh);
        put(l, TC_ZR, x1 - 0.85 * u, by, bw, bh);
        put(l, TC_R, x1 - 2.45 * u, by2, bw, bh);
    } else {
        by = y0 + 0.55 * u;
        put(l, TC_ZL, x0 + 0.8 * u, by, bw, bh);
        put(l, TC_L, x0 + 2.35 * u, by, bw, bh);
        put(l, TC_ZR, x1 - 0.8 * u, by, bw, bh);
        put(l, TC_R, x1 - 2.35 * u, by, bw, bh);
    }
    // - and + and the menu: the top edge over the picture, the middle of a panel
    double m = 0.68 * u, cx = (x0 + x1) / 2, my = over ? y0 + 0.5 * u : by;
    double gap = over ? 1.0 * u : fmin(1.0 * u, (r.w - 6.2 * u) / 2 - 0.45 * m);
    if (gap < m * 1.12) gap = m * 1.12;
    put(l, TC_MINUS, cx - gap, my, m, m);
    put(l, TC_MENU, cx, my, m, m);
    put(l, TC_PLUS, cx + gap, my, m, m);
    put(l, TC_RSTICK, 0, 0, 0, 0);
    l->c[TC_RSTICK].on = false;  // (drawn where the thumb goes down)
    l->look = (LRect){cx, over ? y0 + 1.0 * u : y0 + 1.05 * u, x1 - cx, 0};
    l->look.h = y1 - l->look.y;
}

void ios_layout(const LScreen *s, LLayout *l) {
    memset(l, 0, sizeof *l);
    double sc = clamp(s->scale > 0 ? s->scale : 1, 0.7, 1.4);
    LRect all = {0, 0, s->w, s->h};
    LRect safe = {s->left, s->top, s->w - s->left - s->right, s->h - s->top - s->bottom};
    bool folded = s->fold.w > 0 && s->fold.h > 0, across = folded && s->fold.w >= s->fold.h;
    if (across && s->fold.y > s->h * 0.25 && s->fold.y + s->fold.h < s->h * 0.75) {
        double under = s->fold.y + s->fold.h;
        l->picture = (LRect){0, 0, s->w, s->fold.y};
        if (s->pad) return;
        l->panel = (LRect){0, under, s->w, s->h - under};
        controls(l, (LRect){safe.x, under + 6, safe.w, s->h - s->bottom - under - 10}, sc, false);
        return;
    }
    bool portrait = s->h > s->w * 1.05;
    // (automatic: iPhone Duo's displays and an iPad are wide enough upright to be filled; a long phone is not, but for a controller)
    bool above = portrait && (s->portrait == PORTRAIT_ABOVE || (s->portrait == PORTRAIT_AUTO && !s->pad && s->h > s->w * 1.7));
    if (!above) {
        l->picture = all;
        if (!s->pad) {
            double m = 10;  // (a thumb's width from the glass's edge where the system asks for nothing)
            LRect r = {fmax(safe.x, m), fmax(safe.y, m), 0, 0};
            r.w = s->w - r.x - fmax(s->right, m), r.h = s->h - r.y - fmax(s->bottom, m);
            controls(l, r, sc, true);
        }
        return;
    }
    // The picture as tall as the controls leave it, between 16:9 and a little taller than 4:3 stood up (1.05): the game shows
    // more above and below rather than less at the sides (hle/odyssey_wide.c).
    double need = clamp(fmin(54 * sc, safe.w / 10.6) * 5.75 + 16, 210, s->h * 0.5);
    double ph = clamp(s->h - s->top - s->bottom - need, s->w * 9 / 16, s->w / 1.05);
    double panel_y = s->top + ph;
    l->picture = (LRect){0, s->top, s->w, ph};
    if (s->pad) {  // (asked for with a controller: in the middle, nothing under it)
        l->picture.y = clamp((s->h - ph) / 2, s->top, s->h - ph);
        return;
    }
    l->panel = (LRect){0, panel_y, s->w, s->h - panel_y};
    controls(l, (LRect){safe.x + 6, panel_y + 8, safe.w - 12, s->h - s->bottom - panel_y - 12}, sc, false);
}

int ios_layout_hit(const LLayout *l, double x, double y) {
    int best = -1;
    double bd = 1e9;
    for (int i = 0; i < TC_COUNT; i++) {
        const LControl *c = &l->c[i];
        if (!c->on) continue;
        // (how far outside, in the control's own half sizes: 1 is its edge; small ones forgive more)
        double slack = l->unit * (i == TC_LSTICK ? 0.45 : 0.16);
        double dx = fabs(x - c->x) / (c->w / 2 + slack), dy = fabs(y - c->y) / (c->h / 2 + slack);
        double d = c->w == c->h ? hypot(dx, dy) : fmax(dx, dy);
        if (d <= 1 && d < bd) bd = d, best = i;
    }
    if (best >= 0) return best;
    if (l->look.w > 0 && x >= l->look.x && x < l->look.x + l->look.w && y >= l->look.y && y < l->look.y + l->look.h) return TC_RSTICK;
    return -1;
}
