// A flick of the phone, found in its sensors' samples (touch.m), so that the game can be given the swing it takes for one:
// input_flick (hle/input.c), the same as the Shake, Spin throw and Up throw buttons'. The phone's own movement handed on as it was, a throw took a
// violent shake even at four times its strength. The game goes by the acceleration's size averaged over a tenth of a second,
// and takes a turn before that rise for the end of a swing (hle/input.c motion_push): made for a Joy-Con swung by the
// arm, where a wrist flicking a phone is over sooner, and turns first. Tested by tests/ios_flick_test.c.
#pragma once
#include <math.h>
#include <stdbool.h>

enum { FLICK_NONE, FLICK_SHAKE, FLICK_SIDE, FLICK_UP };  // (input_flick: a plain throw or a homing one, a spin throw, a throw upwards)

#define FLICK_TIME 0.25  // s: how long input_flick swings
#define FLICK_REST 0.10  // ... and the stillness after it, without which the next is no rise

typedef struct {
    double again;        // when the next one may start
    double turn[3];      // the latest turn: up / down, about the picture's face, sideways (its strongest, dying away)
    int above;           // samples in a row that are strong enough
    unsigned count;
} Flick;

// One sample (100 a second): t seconds; the hand's acceleration in G, gravity out; the turn rates in rad/s about the picture's right (+: its
// far edge up), its face and its up axis; `sensitivity` 1 = normal, 2 = half the force. Not FLICK_NONE as a flick begins.
static inline int flick_sample(Flick *k, double t, const double u[3], const double w[3], double sensitivity) {
    double a = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]), turn = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    for (int i = 0; i < 3; i++) {
        k->turn[i] *= 0.85;
        if (fabs(w[i]) > fabs(k->turn[i])) k->turn[i] = w[i];
    }
    double need = 0.8 / sensitivity;
    bool strong = a > need || (a > need * 0.4 && turn > 5.0 / sensitivity);
    k->above = strong ? k->above + 1 : 0;
    if (k->above < 2 || t < k->again) return FLICK_NONE;  // (two in a row: a tap on the glass is one)
    k->again = t + FLICK_TIME + FLICK_REST;
    k->count++;
    double up = k->turn[0], face = fabs(k->turn[1]), side = fabs(k->turn[2]);
    if (side > 3 && side > 1.4 * fabs(up) && side > 1.2 * face) return FLICK_SIDE;
    if (up > 5 && up > 1.6 * side && up > 1.4 * face) return FLICK_UP;
    return FLICK_SHAKE;
}

// What of the hand's movement the game still gets by itself: too little for a swing, so that one flick isn't two
static inline double flick_rest(const double u[3]) {
    double a = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    return a > 0.3 ? 0.3 / a : 1;
}
