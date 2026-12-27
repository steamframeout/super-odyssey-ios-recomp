// runtime/ios/layout.c on every screen it can meet: iPhone Duo's two displays, both ways up, flat and partly folded, and
// the other iPhones and iPads. Nothing off the screen, under a camera or on the fold; no two controls overlap; the picture
// fills what it is given. `ios_layout_test svg <file>` draws them all.
//   cc -Iruntime tests/ios_layout_test.c runtime/ios/layout.c runtime/nvn/... -lm (make test-ios-layout)
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/ios/layout.h"

static const struct { const char *name; LScreen s; bool full; } S[] = {
    {"Duo inner, landscape", {951, 669, 0, 24, 21, 24, {0}}, true},
    {"Duo inner, portrait", {669, 951, 24, 0, 21, 0, {0}}, false},
    {"Duo outer, landscape", {678, 466, 0, 48, 21, 0, {0}}, true},
    {"Duo outer, portrait", {466, 678, 48, 0, 21, 0, {0}}, false},
    {"Duo half folded, laptop", {669, 951, 24, 0, 21, 0, {0, 455.5, 669, 40}}, false},
    {"Duo half folded, book", {951, 669, 0, 24, 21, 24, {455.5, 0, 40, 669}}, true},
    {"iPhone 18 Pro, landscape", {874, 402, 0, 62, 20, 62, {0}}, true},
    {"iPhone 18 Pro, portrait", {402, 874, 62, 0, 34, 0, {0}}, false},
    {"iPhone Pro Max, landscape", {956, 440, 0, 62, 20, 62, {0}}, true},
    {"iPhone SE, landscape", {667, 375, 0, 0, 0, 0, {0}}, true},
    {"iPad 13, landscape", {1376, 1032, 24, 0, 20, 0, {0}}, true},
    {"iPad 13, portrait", {1032, 1376, 24, 0, 20, 0, {0}}, false},
};
#define N (int)(sizeof S / sizeof *S)
static const char *const NAMES[TC_COUNT] = {"L", "", "A", "B", "X", "Y", "L", "R", "ZL", "ZR", "", "", "", "", "+", "-", "l", "r", "="};
static int bad;
#define CHECK(c, ...) do { if (!(c)) { bad++; printf("FAILED %s%s%s: ", S[i].name, pad ? ", controller" : "", s.scale > 1 ? ", large" : ""); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(int argc, char **argv) {
    FILE *f = argc > 2 && !strcmp(argv[1], "svg") ? fopen(argv[2], "w") : NULL;
    if (f) fprintf(f, "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 3000 3900' font-family='sans-serif' text-anchor='middle'><rect width='3000' height='3900' fill='#fff'/>");
    double ox = 20, oy = 60, row = 0;
    for (int i = 0; i < N; i++)
        for (int v = 0; v < 6; v++) {
            LScreen s = S[i].s;
            bool pad = v & 1;
            s.pad = pad, s.scale = v / 2 == 0 ? 1 : v / 2 == 1 ? 1.4 : 0.7;
            LLayout l;
            ios_layout(&s, &l);
            LRect p = l.picture;
            CHECK(p.w > 0 && p.h > 0 && p.x >= 0 && p.y >= 0 && p.x + p.w <= s.w + .01 && p.y + p.h <= s.h + .01, "picture off the screen");
            CHECK(fabs(p.w - s.w) < .01, "the picture isn't as wide as the screen");
            if (S[i].full) CHECK(fabs(p.h - s.h) < .01, "the picture doesn't fill the screen");
            CHECK(p.w / p.h > 0.4, "the picture is %.2f", p.w / p.h);
            if (s.fold.w > s.fold.h) CHECK(p.y + p.h <= s.fold.y + .01, "the picture is on the fold");
            if (!S[i].full && !s.fold.w && pad) CHECK(fabs(p.h - s.h) < .01, "a controller, and the picture doesn't fill the screen");
            for (int a = 0; a < TC_COUNT; a++) {
                LControl *c = &l.c[a];
                CHECK(!(pad && c->on), "a touch control with a controller");
                if (!c->on) continue;
                CHECK(c->x - c->w / 2 >= s.left - .01 && c->x + c->w / 2 <= s.w - s.right + .01 && c->y - c->h / 2 >= s.top - .01 &&
                      c->y + c->h / 2 <= s.h - s.bottom + 0.35 * l.unit, "%s (%d) is off or under the system's edge", NAMES[a], a);
                if (s.fold.w > 0)
                    CHECK(c->x + c->w / 2 <= s.fold.x || c->x - c->w / 2 >= s.fold.x + s.fold.w || c->y + c->h / 2 <= s.fold.y || c->y - c->h / 2 >= s.fold.y + s.fold.h ||
                          a == TC_MENU, "%s (%d) is on the fold", NAMES[a], a);
                if (l.panel.w > 0) CHECK(c->y - c->h / 2 >= p.y + p.h, "%s (%d) is on the picture", NAMES[a], a);
                CHECK(ios_layout_hit(&l, c->x, c->y) == a, "%s (%d) can't be touched", NAMES[a], a);
                for (int b = 0; b < a; b++) {
                    LControl *d = &l.c[b];
                    if (!d->on) continue;
                    bool round = c->w == c->h && d->w == d->h;
                    bool clear = round ? hypot(c->x - d->x, c->y - d->y) >= (c->w + d->w) / 2 - .5
                                       : fabs(c->x - d->x) >= (c->w + d->w) / 2 - .5 || fabs(c->y - d->y) >= (c->h + d->h) / 2 - .5;
                    CHECK(clear, "%s (%d) and %s (%d) overlap", NAMES[a], a, NAMES[b], b);
                }
            }
            if (!pad) CHECK(l.unit >= 30, "the controls are tiny (%.0f)", l.unit);
            if (f && v == 0) {
                if (ox + s.w > 2980) ox = 20, oy += row + 70, row = 0;
                fprintf(f, "<g transform='translate(%.0f %.0f)'><text x='%.0f' y='-12' font-size='26'>%s  (picture %.0f x %.0f = %.2f)</text><rect width='%.0f' height='%.0f' rx='28' fill='#1b1b22'/>",
                        ox, oy, s.w / 2, S[i].name, p.w, p.h, p.w / p.h, s.w, s.h);
                fprintf(f, "<rect x='%.0f' y='%.0f' width='%.0f' height='%.0f' rx='10' fill='#5c94ee'/>", p.x, p.y, p.w, p.h);
                if (s.fold.w > 0) fprintf(f, "<rect x='%.0f' y='%.0f' width='%.0f' height='%.0f' fill='#000' opacity='.45'/>", s.fold.x, s.fold.y, s.fold.w, s.fold.h);
                for (int a = 0; a < TC_COUNT; a++)
                    if (l.c[a].on) fprintf(f, "<rect x='%.1f' y='%.1f' width='%.1f' height='%.1f' rx='%.1f' fill='#fff' fill-opacity='.3' stroke='#fff' stroke-width='2'/><text x='%.1f' y='%.1f' font-size='20' fill='#fff'>%s</text>",
                        l.c[a].x - l.c[a].w / 2, l.c[a].y - l.c[a].h / 2, l.c[a].w, l.c[a].h, fmin(l.c[a].w, l.c[a].h) / 2, l.c[a].x, l.c[a].y + 7, NAMES[a]);
                fprintf(f, "</g>");
                ox += s.w + 40, row = fmax(row, s.h);
            }
        }
    if (f) fprintf(f, "</svg>"), fclose(f);
    printf("ios layout: %d screens, %s\n", N, bad ? "FAILED" : "ok");
    return bad != 0;
}
