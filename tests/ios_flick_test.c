// runtime/ios/flick.h with made-up hands: `make test-ios-flick`.
#include <stdio.h>
#include <stdlib.h>

#include "ios/flick.h"

static double noise(void) { return rand() / (double)RAND_MAX * 2 - 1; }

// kind 0 one flick (g, rad/s, seconds), 1 shaking (g, rad/s, Hz), 2 taps on the glass (g, 2 samples long at half), 3 aiming slowly (rad/s),
// 4 walking about (g); axis: what it turns about (0 right, 1 face, 2 up), sign: which way first
static unsigned run(int kind, double g, double turn, double x, int axis, int sign, double sens, int *what) {
    Flick k = {0};
    srand(1);
    *what = FLICK_NONE;
    for (int i = 0; i < 400; i++) {
        double t = i / 100.0, u[3] = {0.02 * noise(), 0.02 * noise(), 0.02 * noise()}, w[3] = {0.05 * noise(), 0.05 * noise(), 0};
        if (kind == 0 && t >= 1 && t < 1 + x) u[1] += g * sin(2 * M_PI * (t - 1) / x), w[axis] += sign * turn * sin(M_PI * (t - 1) / x);
        if (kind == 1 && t >= 1 && t < 3) u[1] += g * sin(2 * M_PI * x * t), w[axis] += sign * turn * cos(2 * M_PI * x * t);
        if (kind == 2 && i % 25 < 2) u[2] += i % 25 ? g / 2 : g;
        if (kind == 3) w[2] += turn * sin(2 * M_PI * 0.5 * t), u[0] += 0.15 * sin(2 * M_PI * 0.5 * t);
        if (kind == 4) u[1] += g * sin(2 * M_PI * 2 * t), w[0] += 0.8 * sin(2 * M_PI * 2 * t);
        int f = flick_sample(&k, t, u, w, sens);
        if (f && !*what) *what = f;
    }
    return k.count;
}

int main(void) {
    static const char *const names[] = {"-", "shake", "sideways", "up"};
    static const struct { const char *name; int kind; double g, turn, x; int axis, sign; double sens; unsigned min, max; int what; } c[] = {
        {"a light flick, 1 G in 0.12 s", 0, 1, 2, 0.12, 0, 1, 1, 1, 1, FLICK_SHAKE},
        {"a wrist flick sideways, 0.6 G, 7 rad/s", 0, 0.6, 7, 0.14, 2, 1, 1, 1, 1, FLICK_SIDE},
        {"... the other way", 0, 0.6, 7, 0.14, 2, -1, 1, 1, 1, FLICK_SIDE},
        {"a wrist flick up, 0.8 G, 9 rad/s", 0, 0.8, 9, 0.16, 0, 1, 1, 1, 1, FLICK_UP},
        {"a wrist flick down", 0, 0.8, 9, 0.16, 0, -1, 1, 1, 1, FLICK_SHAKE},
        {"steering it like a wheel, quickly", 0, 0.8, 9, 0.16, 1, 1, 1, 1, 1, FLICK_SHAKE},
        {"a hard flick, 5 G in 0.2 s: one", 0, 5, 14, 0.2, 2, 1, 1, 1, 1, FLICK_SIDE},
        {"shaking for 2 s, 1.5 G at 4 Hz", 1, 1.5, 2, 4, 0, 1, 1, 5, 6, FLICK_SHAKE},
        {"taps on the glass, 0.7 G", 2, 0.7, 0, 0, 0, 1, 1, 0, 0, 0},
        {"hard taps, 1.4 G", 2, 1.4, 0, 0, 0, 1, 1, 0, 0, 0},
        {"aiming, 2.5 rad/s", 3, 0, 2.5, 0, 2, 1, 1, 0, 0, 0},
        {"walking, 0.35 G", 4, 0.35, 0, 0, 0, 1, 1, 0, 0, 0},
        {"half sensitivity: a light flick is none", 0, 1, 2, 0.12, 0, 1, 0.5, 0, 0, 0},
        {"double: a very light one, 0.5 G", 0, 0.5, 2, 0.12, 0, 1, 2, 1, 1, FLICK_SHAKE},
        {"double: taps on the glass, 0.7 G", 2, 0.7, 0, 0, 0, 1, 2, 0, 0, 0},
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        int what;
        unsigned n = run(c[i].kind, c[i].g, c[i].turn, c[i].x, c[i].axis, c[i].sign, c[i].sens, &what);
        bool ok = n >= c[i].min && n <= c[i].max && what == c[i].what;
        printf("%-4s %-42s %u  %s\n", ok ? "ok" : "BAD", c[i].name, n, names[what]);
        bad += !ok;
    }
    return bad != 0;
}
