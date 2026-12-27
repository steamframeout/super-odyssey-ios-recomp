// Where the picture and the touch controls go on any iPhone screen (layout.c): plain C, no UIKit, so tests/ios_layout_test.c
// can go through every screen, way up and fold on a PC. Everything in points, y down.
#pragma once
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct { double x, y, w, h; } LRect;

enum { PORTRAIT_AUTO = 0, PORTRAIT_FULL, PORTRAIT_ABOVE, PORTRAIT_COUNT };  // settings: portrait_picture

typedef struct {
    double w, h;                             // the window
    double top, left, bottom, right;         // the system's: status bar, cameras, home indicator, corners
    LRect fold;                              // the fold while the phone is partly folded (w = 0: flat, closed or no fold)
    bool pad;                                // a controller is in use: no touch controls
    int portrait;                            // PORTRAIT_*
    double scale;                            // the controls' size, 1 = as designed (0.7 .. 1.4)
} LScreen;

enum { TC_LSTICK, TC_RSTICK, TC_A, TC_B, TC_X, TC_Y, TC_L, TC_R, TC_ZL, TC_ZR, TC_UP, TC_DOWN, TC_LEFT, TC_RIGHT, TC_PLUS, TC_MINUS,
       TC_LCLICK, TC_RCLICK, TC_MENU, TC_COUNT };
typedef struct { double x, y, w, h; bool on; } LControl;  // centre and size

typedef struct {
    LRect picture;           // the game's picture
    LRect panel;             // the area given to the controls alone (w = 0: they are over the picture)
    LControl c[TC_COUNT];
    LRect look;              // a drag that starts here turns the camera (and isn't on a control)
    double unit;             // the size of a face button
} LLayout;

void ios_layout(const LScreen *s, LLayout *l);
// The control at a point (a little outside it counts), -1: none. In the look area: TC_RSTICK.
int ios_layout_hit(const LLayout *l, double x, double y);
#ifdef __cplusplus
}
#endif
