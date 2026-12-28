// A flick of the phone made into a swing the game takes (touch.m). The game (al::JoyPadAccelPoseAnalyzer: hle/input.c motion_push)
// goes by the size of the acceleration averaged over six updates against the six before, a tenth of a second each: made
// for a Joy-Con swung by the arm. A phone is flicked by the wrist, in less time than that, and turns more than it moves.
// So the flick is found here - by the movement, or by the turn with some movement - and the game gets a swing as long and
// as strong as the PC app's Shake button gives (100 ms on, 100 ms still, 3.5 G), in the flick's own direction; shaken on
// and on, one after another. The turn rate, which says what kind of throw it is, stays the phone's own. Tested by tests/ios_flick_test.c.
#pragma once
#include <math.h>
#include <stdbool.h>

#define FLICK_SIZE 3.5  // G
#define FLICK_ON 0.11   // s
#define FLICK_OFF 0.10

typedef struct {
    double dir[3], until, again;  // the swing given now: its direction, its end, and when the next one may start
    int above;                    // samples in a row that are strong enough
    unsigned swings;
} Flick;

// One sample (100 a second): t seconds, the hand's acceleration in G (gravity out), the turn rate in rad/s; `sensitivity` 1 = normal, 2 = half
// the force. u is changed to what the game is to get.
static inline bool flick_sample(Flick *k, double t, double u[3], const double w[3], double sensitivity) {
    double a = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]), turn = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    double need = 1.0 / sensitivity;
    bool strong = a > need || (a > need * 0.4 && turn > 6.0 / sensitivity);
    k->above = strong ? k->above + 1 : 0;
    if (t >= k->until && t >= k->again && k->above >= 2) {  // (two in a row: a tap on the glass is one)
        k->until = t + FLICK_ON;
        k->again = k->until + FLICK_OFF;
        for (int i = 0; i < 3; i++) k->dir[i] = u[i] / a;
        k->swings++;
    }
    if (t < k->until) {
        if (a > 0.3) for (int i = 0; i < 3; i++) k->dir[i] = u[i] / a;
        double size = a > FLICK_SIZE ? a : FLICK_SIZE;
        for (int i = 0; i < 3; i++) u[i] = k->dir[i] * size;
        return true;
    }
    // (between swings little gets through, so that the next one is a rise again)
    double most = t < k->again ? 0.3 : 1.0;
    if (a > most) for (int i = 0; i < 3; i++) u[i] *= most / a;
    return false;
}
