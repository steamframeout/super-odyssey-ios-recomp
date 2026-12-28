// runtime/ios/flick.h with made-up hands: `make test-ios-flick`. What the game measures (the acceleration's size averaged over six updates
// less the six before) is worked out for what the first version sent and for what is sent now.
#include <stdio.h>
#include <stdlib.h>

#include "ios/flick.h"

static double noise(void) { return rand() / (double)RAND_MAX * 2 - 1; }
typedef struct { double peak_old, peak_new; unsigned swings; } Result;

// kind 0 one flick (g, rad/s, seconds), 1 shaking (g, rad/s, Hz), 2 taps on the glass (g), 3 aiming slowly (rad/s), 4 walking about (g)
static Result run(int kind, double g, double turn, double x, double sens) {
    enum { N = 400 };
    static double oldv[N], newv[N];
    Flick k = {0};
    srand(1);
    for (int i = 0; i < N; i++) {
        double t = i / 100.0, u[3] = {0.02 * noise(), 0.02 * noise(), 0.02 * noise()}, w[3] = {0.05 * noise(), 0.05 * noise(), 0};
        if (kind == 0 && t >= 1 && t < 1 + x) u[1] += g * sin(2 * M_PI * (t - 1) / x), w[0] += turn * sin(M_PI * (t - 1) / x);
        if (kind == 1 && t >= 1 && t < 3) u[1] += g * sin(2 * M_PI * x * t), w[0] += turn * cos(2 * M_PI * x * t);
        if (kind == 2 && i % 25 == 0) u[2] += g;
        if (kind == 3) w[1] += turn * sin(2 * M_PI * 0.5 * t), u[0] += 0.15 * sin(2 * M_PI * 0.5 * t);
        if (kind == 4) u[1] += g * sin(2 * M_PI * 2 * t), w[0] += 0.8 * sin(2 * M_PI * 2 * t);
        oldv[i] = 1.7 * sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        flick_sample(&k, t, u, w, sens);
        newv[i] = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    }
    Result r = {0, 0, k.swings};
    for (int i = 20; i + 10 < N; i++) {
        double o1 = 0, o0 = 0, n1 = 0, n0 = 0;
        for (int j = 0; j < 10; j++) o1 += oldv[i + j], o0 += oldv[i + j - 10], n1 += newv[i + j], n0 += newv[i + j - 10];
        r.peak_old = fmax(r.peak_old, (o1 - o0) / 10), r.peak_new = fmax(r.peak_new, (n1 - n0) / 10);
    }
    return r;
}

int main(void) {
    static const struct { const char *name; int kind; double g, turn, x, sens; unsigned min, max; } c[] = {
        {"a light flick, 1.3 G in 0.12 s", 0, 1.3, 8, 0.12, 1, 1, 1},
        {"a wrist flick, 0.7 G and 9 rad/s", 0, 0.7, 9, 0.14, 1, 1, 1},
        {"a normal flick, 2 G in 0.15 s", 0, 2, 10, 0.15, 1, 1, 1},
        {"a hard flick, 5 G in 0.2 s", 0, 5, 14, 0.2, 1, 1, 1},
        {"shaking for 2 s, 1.5 G at 4 Hz", 1, 1.5, 6, 4, 1, 6, 10},
        {"taps on the glass, 1.5 G", 2, 1.5, 0, 0, 1, 0, 0},
        {"aiming, 2.5 rad/s", 3, 0, 2.5, 0, 1, 0, 0},
        {"walking, 0.35 G", 4, 0.35, 0, 0, 1, 0, 0},
        {"half sensitivity: a light flick is none", 0, 1.3, 8, 0.12, 0.5, 0, 0},
        {"double: a very light one, 0.7 G", 0, 0.7, 3, 0.12, 2, 1, 1},
        {"double: taps on the glass", 2, 1.5, 0, 0, 2, 0, 0},
    };
    int bad = 0;
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        Result r = run(c[i].kind, c[i].g, c[i].turn, c[i].x, c[i].sens);
        bool ok = r.swings >= c[i].min && r.swings <= c[i].max && (!c[i].min || r.peak_new > 2.5);
        printf("%-4s %-42s swings %2u   rise the game sees: before %.2f G, now %.2f G\n", ok ? "ok" : "BAD", c[i].name, r.swings, r.peak_old, r.peak_new);
        bad += !ok;
    }
    return bad != 0;
}
