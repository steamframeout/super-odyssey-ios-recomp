// Touch controls: drawn over (or under) the picture where layout.c puts them, and given to the game as a controller of SDL's
// virtual kind - so everything the port does with a controller (menus, remapping, motion, the walk modifier, vibration)
// works with them as it is. The phone's own motion sensors are that controller's, and its vibration is the phone's.
// While a real controller is connected they are gone, and the picture has the whole screen.
#include "flick.h"
#include "../platform.h"
#ifdef RT_IOS
#import <CoreHaptics/CoreHaptics.h>
#import <CoreMotion/CoreMotion.h>
#import <UIKit/UIKit.h>
#include <SDL3/SDL.h>
#include <math.h>
#include <stdatomic.h>

#include "../rt.h"
#include "../settings.h"
#include "ios_app.h"
#include "touch_view.h"

void input_flick(int kind);  // runtime/hle/input.c

static SDL_JoystickID g_id;
static SDL_Joystick *g_joy;
static _Atomic uint32_t g_rumble;  // low << 16 | high, from the game's thread

// ------------------------------------------------------------------ the controller
static bool SDLCALL rumble(void *u, Uint16 lo, Uint16 hi) {
    (void)u;
    atomic_store(&g_rumble, (uint32_t)lo << 16 | hi);
    return true;
}

static void pad_on(void) {
    if (g_id) return;
    static const SDL_VirtualJoystickSensorDesc sensors[] = {{SDL_SENSOR_GYRO, 100}, {SDL_SENSOR_ACCEL, 100}};
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_DPAD_RIGHT + 1;
    d.nsensors = 2, d.sensors = sensors;
    d.name = "Touch controls";
    d.Rumble = rumble;
    g_id = SDL_AttachVirtualJoystick(&d);
    g_joy = g_id ? SDL_OpenJoystick(g_id) : NULL;
    if (!g_joy) LOG("[touch] no virtual controller: %s\n", SDL_GetError());
    else for (int a = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; a <= SDL_GAMEPAD_AXIS_RIGHT_TRIGGER; a++) SDL_SetJoystickVirtualAxis(g_joy, a, SDL_JOYSTICK_AXIS_MIN);
}
static void pad_off(void) {
    if (g_joy) SDL_CloseJoystick(g_joy);
    if (g_id) SDL_DetachVirtualJoystick(g_id);
    g_joy = NULL, g_id = 0;
}
static bool real_pad(void) {
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    bool real = false;
    static SDL_JoystickID said;
    for (int i = 0; i < n; i++) {
        if (ids[i] == g_id) continue;
        real = true;
        if (said != ids[i]) said = ids[i], LOG("[touch] a controller is connected, the touch controls make way: %s\n", SDL_GetGamepadNameForID(ids[i]));
    }
    SDL_free(ids);
    if (getenv("ODYSSEY_IOS_PAGE")) return false;  // (tools/ios/sim_shots.sh pictures the touch controls)
    return real;
}

static void button(int id, bool down) {
    // (SDL's names go by place: the south button is Nintendo's B)
    static const int8_t map[TC_COUNT] = {
        [TC_LSTICK] = -1, [TC_RSTICK] = -1, [TC_A] = SDL_GAMEPAD_BUTTON_EAST, [TC_B] = SDL_GAMEPAD_BUTTON_SOUTH, [TC_X] = SDL_GAMEPAD_BUTTON_NORTH,
        [TC_Y] = SDL_GAMEPAD_BUTTON_WEST, [TC_L] = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, [TC_R] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, [TC_ZL] = -1, [TC_ZR] = -1,
        [TC_UP] = SDL_GAMEPAD_BUTTON_DPAD_UP, [TC_DOWN] = SDL_GAMEPAD_BUTTON_DPAD_DOWN, [TC_LEFT] = SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        [TC_RIGHT] = SDL_GAMEPAD_BUTTON_DPAD_RIGHT, [TC_PLUS] = SDL_GAMEPAD_BUTTON_START, [TC_MINUS] = SDL_GAMEPAD_BUTTON_BACK,
        [TC_LCLICK] = SDL_GAMEPAD_BUTTON_LEFT_STICK, [TC_RCLICK] = SDL_GAMEPAD_BUTTON_RIGHT_STICK, [TC_MENU] = -1};
    if (!g_joy) return;
    if (id == TC_ZL || id == TC_ZR)
        SDL_SetJoystickVirtualAxis(g_joy, id == TC_ZL ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, down ? SDL_JOYSTICK_AXIS_MAX : SDL_JOYSTICK_AXIS_MIN);
    else if (map[id] >= 0) SDL_SetJoystickVirtualButton(g_joy, map[id], down);
}
static void stick(bool right, double x, double y) {
    if (!g_joy) return;
    double m = hypot(x, y);
    if (m > 1) x /= m, y /= m;
    SDL_SetJoystickVirtualAxis(g_joy, right ? SDL_GAMEPAD_AXIS_RIGHTX : SDL_GAMEPAD_AXIS_LEFTX, (Sint16)(x * 32767));
    SDL_SetJoystickVirtualAxis(g_joy, right ? SDL_GAMEPAD_AXIS_RIGHTY : SDL_GAMEPAD_AXIS_LEFTY, (Sint16)(y * 32767));
}

// ------------------------------------------------------------------ the view
@interface OdysseyTouchView : UIView
@end

typedef struct { __unsafe_unretained UITouch *t; int id; CGPoint from, last; } Finger;

@implementation OdysseyTouchView {
    Finger _f[10];
    LLayout _l;
    LScreen _s;
    CGPoint _stick, _look, _lookFrom;
    CGPoint _lookSpeed;   // the camera drag, points a tick
    bool _looking, _down[TC_COUNT];
    int _held[TC_COUNT];
    UIImpactFeedbackGenerator *_tick;
    CMMotionManager *_motion;
    CHHapticEngine *_haptics;
    id<CHHapticAdvancedPatternPlayer> _player;
    uint32_t _rumbleNow;
    int _n;
    int _style;  // kbprompts_style(): 2 Xbox, 3 PlayStation
}

- (instancetype)initWithFrame:(CGRect)r {
    if ((self = [super initWithFrame:r])) {
        self.multipleTouchEnabled = YES;
        self.opaque = NO;
        self.backgroundColor = UIColor.clearColor;
        self.contentMode = UIViewContentModeRedraw;
        self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        _tick = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
        CADisplayLink *dl = [CADisplayLink displayLinkWithTarget:self selector:@selector(frame:)];
        dl.preferredFrameRateRange = CAFrameRateRangeMake(60, 120, 60);
        [dl addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
        NSNotificationCenter *c = NSNotificationCenter.defaultCenter;
        [c addObserver:self selector:@selector(letGo) name:UIApplicationWillResignActiveNotification object:nil];
    }
    return self;
}

// ---- drawing: outlines and letters, no pictures
- (void)drawRect:(CGRect)rect {
    CGContextRef g = UIGraphicsGetCurrentContext();
    if (_s.pad) return;
    double k = _l.panel.w > 0 ? 0.9 : g_settings.touch_opacity / 100.0;
    if (_l.panel.w > 0) {  // (the space under the picture: the layer behind is the game's black)
        CGContextSetGrayFillColor(g, 0.09, 1);
        CGContextFillRect(g, CGRectMake(_l.panel.x, _l.panel.y, _l.panel.w, _l.panel.h));
    }
    static NSString *const names[TC_COUNT] = {[TC_A] = @"A", [TC_B] = @"B", [TC_X] = @"X", [TC_Y] = @"Y", [TC_L] = @"L", [TC_R] = @"R", [TC_ZL] = @"ZL",
        [TC_ZR] = @"ZR", [TC_PLUS] = @"+", [TC_MINUS] = @"\u2212", [TC_LCLICK] = @"L3", [TC_RCLICK] = @"R3", [TC_UP] = @"\u25B2", [TC_DOWN] = @"\u25BC",
        [TC_LEFT] = @"\u25C0\uFE0E", [TC_RIGHT] = @"\u25B6\uFE0E", [TC_MENU] = @"\u2261"};
    // the same names as the game's button prompts show (the buttons stay where they are)
    static NSString *const xbox[TC_COUNT] = {[TC_A] = @"B", [TC_B] = @"A", [TC_X] = @"Y", [TC_Y] = @"X", [TC_L] = @"LB", [TC_R] = @"RB", [TC_ZL] = @"LT",
        [TC_ZR] = @"RT", [TC_PLUS] = @"\u2630", [TC_MINUS] = @"\u29C9"};
    static NSString *const ps[TC_COUNT] = {[TC_A] = @"\u25CB", [TC_B] = @"\u2715", [TC_X] = @"\u25B3", [TC_Y] = @"\u25A1", [TC_L] = @"L1", [TC_R] = @"R1",
        [TC_ZL] = @"L2", [TC_ZR] = @"R2"};
    for (int i = 0; i < TC_COUNT; i++) {
        LControl c = _l.c[i];
        if (!c.on) continue;
        NSString *name = (_style == 2 ? xbox[i] : _style == 3 ? ps[i] : nil) ?: names[i];
        CGRect r = CGRectMake(c.x - c.w / 2, c.y - c.h / 2, c.w, c.h);
        UIBezierPath *p = [UIBezierPath bezierPathWithRoundedRect:CGRectInset(r, 1, 1) cornerRadius:MIN(c.w, c.h) / 2 - 1];
        [[UIColor colorWithWhite:_down[i] ? 1 : 0.08 alpha:(_down[i] ? 0.45 : 0.35) * k] setFill];
        [p fill];
        p.lineWidth = 1.5;
        [[UIColor colorWithWhite:1 alpha:0.75 * k] setStroke];
        [p stroke];
        if (i == TC_LSTICK) {
            double kr = c.w * 0.2, reach = c.w / 2 - kr * 0.6;
            CGPoint o = CGPointMake(c.x + _stick.x * reach, c.y + _stick.y * reach);
            [[UIColor colorWithWhite:1 alpha:0.6 * k] setFill];
            [[UIBezierPath bezierPathWithOvalInRect:CGRectMake(o.x - kr, o.y - kr, 2 * kr, 2 * kr)] fill];
            continue;
        }
        bool small = i == TC_LCLICK || i == TC_RCLICK || (i >= TC_UP && i <= TC_RIGHT);
        UIFont *f = [UIFont systemFontOfSize:MIN(c.w, c.h) * (small ? 0.42 : 0.5) weight:UIFontWeightSemibold];
        NSDictionary *a = @{NSFontAttributeName: f, NSForegroundColorAttributeName: [UIColor colorWithWhite:1 alpha:0.95 * k]};
        CGSize z = [name sizeWithAttributes:a];
        [name drawAtPoint:CGPointMake(c.x - z.width / 2, c.y - z.height / 2) withAttributes:a];
    }
    if (_looking) {
        [[UIColor colorWithWhite:1 alpha:0.35 * k] setStroke];
        UIBezierPath *p = [UIBezierPath bezierPathWithOvalInRect:CGRectMake(_look.x - 26, _look.y - 26, 52, 52)];
        p.lineWidth = 1.5;
        [p stroke];
    }
}

// ---- touches
- (UIView *)hitTest:(CGPoint)p withEvent:(UIEvent *)e {  // (elsewhere the touch is SDL's: the pointer in the game's menus)
    if (self.hidden || _s.pad || !self.userInteractionEnabled) return nil;
    return ios_layout_hit(&_l, p.x, p.y) >= 0 ? self : nil;
}
- (void)set:(int)id down:(bool)d {
    if (id < 0 || id >= TC_COUNT) return;
    _held[id] += d ? 1 : -1;
    bool on = _held[id] > 0;
    if (on == _down[id]) return;
    _down[id] = on;
    button(id, on);
    if (on && g_settings.touch_haptics) [_tick impactOccurredWithIntensity:0.6];
    if (on && id == TC_MENU) {
        extern void ios_menu_open(void);  // runtime/ui/menu.mm
        ios_menu_open();
    }
    [self setNeedsDisplay];
}
- (void)moveStick:(CGPoint)p {
    LControl c = _l.c[TC_LSTICK];
    double x = (p.x - c.x) / (c.w * 0.4), y = (p.y - c.y) / (c.w * 0.4), m = hypot(x, y);
    if (m > 1) x /= m, y /= m;
    _stick = CGPointMake(x, y);
    stick(false, x, y);
    [self setNeedsDisplay];
}
// A finger that slides from one button to the next presses that one (B to Y: run and jump); from the stick or the camera, none
static bool slides(int id) { return id >= TC_A && id <= TC_RIGHT; }
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)e {
    for (UITouch *t in touches) {
        CGPoint p = [t locationInView:self];
        int id = ios_layout_hit(&_l, p.x, p.y);
        for (int i = 0; i < 10 && id >= 0; i++) {
            if (_f[i].t) continue;
            _f[i] = (Finger){t, id, p, p};
            if (id == TC_LSTICK) [self moveStick:p];
            else if (id == TC_RSTICK) _looking = true, _look = _lookFrom = p;
            else [self set:id down:true];
            break;
        }
    }
}
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)e {
    for (UITouch *t in touches)
        for (int i = 0; i < 10; i++) {
            if (_f[i].t != t) continue;
            CGPoint p = [t locationInView:self];
            if (_f[i].id == TC_LSTICK) [self moveStick:p];
            else if (_f[i].id == TC_RSTICK) {
                _lookSpeed.x += p.x - _f[i].last.x, _lookSpeed.y += p.y - _f[i].last.y;
                _look = p;
                [self setNeedsDisplay];
            } else if (slides(_f[i].id)) {
                int id = ios_layout_hit(&_l, p.x, p.y);
                if (id != _f[i].id && slides(id)) {
                    [self set:_f[i].id down:false];
                    [self set:id down:true];
                    _f[i].id = id;
                }
            }
            _f[i].last = p;
        }
}
- (void)end:(int)i {
    int id = _f[i].id;
    _f[i].t = nil;
    if (id == TC_LSTICK) _stick = CGPointZero, stick(false, 0, 0);
    else if (id == TC_RSTICK) _looking = false, _lookSpeed = CGPointZero, stick(true, 0, 0);
    else [self set:id down:false];
    [self setNeedsDisplay];
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)e {
    for (UITouch *t in touches) for (int i = 0; i < 10; i++) if (_f[i].t == t) [self end:i];
}
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)e { [self touchesEnded:touches withEvent:e]; }
- (void)letGo {
    for (int i = 0; i < 10; i++) if (_f[i].t) [self end:i];
    [self rumbleTo:0];
}

// ---- motion: the phone as a controller lying flat with its screen up (x to the right of the picture, y out of the screen)
// Every sample of the phone's (100 a second), with the phone's own times: read once a screen refresh, half of a flick was missed.
- (void)motion:(CMDeviceMotion *)m {
    if (!m || !g_joy) return;
    UIInterfaceOrientation o = self.window.windowScene.effectiveGeometry.interfaceOrientation;
    double rx, ry, ux, uy;  // the picture's right and up in the phone's axes
    switch (o) {
    case UIInterfaceOrientationLandscapeLeft: rx = 0, ry = 1, ux = -1, uy = 0; break;
    case UIInterfaceOrientationLandscapeRight: rx = 0, ry = -1, ux = 1, uy = 0; break;
    case UIInterfaceOrientationPortraitUpsideDown: rx = -1, ry = 0, ux = 0, uy = -1; break;
    default: rx = 1, ry = 0, ux = 0, uy = 1; break;
    }
    double w[3] = {m.rotationRate.x, m.rotationRate.y, m.rotationRate.z};
    double u[3] = {m.userAcceleration.x, m.userAcceleration.y, m.userAcceleration.z};
    float gyro[3] = {(float)(w[0] * rx + w[1] * ry), (float)w[2], (float)-(w[0] * ux + w[1] * uy)};
    static Flick flick;
    double turn3[3] = {gyro[0], gyro[1], gyro[2]};
    int f = flick_sample(&flick, m.timestamp, u, turn3, g_settings.touch_shake / 100.0);
    if (f) input_flick(f);
    double k = flick_rest(u);
    // (Apple's accelerations have the other sign from SDL's, gravity's and the hand's alike: SDL_coremotionsensor.m)
    double a[3] = {-m.gravity.x - k * u[0], -m.gravity.y - k * u[1], -m.gravity.z - k * u[2]};
    float acc[3] = {(float)(a[0] * rx + a[1] * ry), (float)a[2], (float)-(a[0] * ux + a[1] * uy)};
    for (int i = 0; i < 3; i++) acc[i] *= SDL_STANDARD_GRAVITY;
    Uint64 ns = (Uint64)(m.timestamp * 1e9);
    SDL_SendJoystickVirtualSensorData(g_joy, SDL_SENSOR_ACCEL, ns, acc, 3);
    SDL_SendJoystickVirtualSensorData(g_joy, SDL_SENSOR_GYRO, ns, gyro, 3);
    // (the log says what came: how many samples, and the strongest movement)
    static int n, lines;
    static double top, turn, since;
    n++;
    top = fmax(top, sqrt(m.userAcceleration.x * m.userAcceleration.x + m.userAcceleration.y * m.userAcceleration.y + m.userAcceleration.z * m.userAcceleration.z));
    turn = fmax(turn, sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]));
    if (!since) since = m.timestamp;
    if (m.timestamp - since >= 10 && lines < 60) {
        LOG("[touch] motion: %.0f samples a second, strongest shake %.1f G, fastest turn %.1f rad/s, %u flicks so far, held %ld\n", n / (m.timestamp - since), top, turn, flick.count, (long)o);
        n = 0, top = turn = 0, since = m.timestamp, lines++;
    }
}

// ---- vibration: one endless hum whose strength and sharpness follow the game's two motors
- (void)rumbleTo:(uint32_t)v {
    if (v == _rumbleNow) return;
    _rumbleNow = v;
    float lo = (v >> 16) / 65535.0f, hi = (v & 0xffff) / 65535.0f, s = fminf(1, fmaxf(lo, hi * 0.8f));
    if (!CHHapticEngine.capabilitiesForHardware.supportsHaptics) return;
    NSError *err = nil;
    if (s <= 0.01f) {
        [_player stopAtTime:0 error:&err];
        _player = nil;
        return;
    }
    if (!_haptics) {
        _haptics = [[CHHapticEngine alloc] initAndReturnError:&err];
        _haptics.playsHapticsOnly = YES;
        _haptics.autoShutdownEnabled = YES;
        __weak OdysseyTouchView *me = self;
        void (^gone)(void) = ^{ dispatch_async(dispatch_get_main_queue(), ^{ OdysseyTouchView *v = me; if (v) v->_player = nil, v->_rumbleNow = 0; }); };
        _haptics.resetHandler = gone;
        _haptics.stoppedHandler = ^(CHHapticEngineStoppedReason r) { (void)r; gone(); };
    }
    if (!_player) {
        CHHapticEvent *e = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:@[
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:1],
            [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:0.4]] relativeTime:0 duration:30];
        CHHapticPattern *p = [[CHHapticPattern alloc] initWithEvents:@[e] parameters:@[] error:&err];
        if (!p || ![_haptics startAndReturnError:&err]) return;
        _player = [_haptics createAdvancedPlayerWithPattern:p error:&err];
        _player.loopEnabled = YES;
        [_player startAtTime:0 error:&err];
    }
    [_player sendParameters:@[
        [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:s relativeTime:0],
        [[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticSharpnessControl value:(hi - lo) * 0.4f relativeTime:0]]
                      atTime:0 error:&err];
}

// ---- each screen refresh
- (void)frame:(CADisplayLink *)dl {
    if (_n++ % 30 == 0) {  // controllers coming and going; the settings menu's changes
        bool real = real_pad();
        if (real) pad_off(); else pad_on();
        ios_screen_set_pad(real);
        bool want = g_settings.motion && !real;
        if (want && !_motion) {
            _motion = [CMMotionManager new];
            _motion.deviceMotionUpdateInterval = 1.0 / 100;
            if (!_motion.deviceMotionAvailable) LOG("[touch] motion: this device has no gyro\n");
            __weak OdysseyTouchView *me = self;
            [_motion startDeviceMotionUpdatesToQueue:NSOperationQueue.mainQueue withHandler:^(CMDeviceMotion *m, NSError *e) {
                static bool said;
                if (e && !said) said = true, LOG("[touch] motion: %s\n", e.localizedDescription.UTF8String);
                [me motion:m];
            }];
        } else if (!want && _motion) {
            [_motion stopDeviceMotionUpdates];
            _motion = nil;
        }
    }
    extern int kbprompts_style(void);  // runtime/nvn/kbprompts.c
    int style = kbprompts_style();
    if (style != _style) _style = style, [self setNeedsDisplay];
    LScreen s;
    ios_screen_layout(&s);
    static int opacity;
    if (memcmp(&s, &_s, sizeof s) || opacity != g_settings.touch_opacity) {
        // (the fingers down are on controls that have just moved: let go, or Mario runs on after a fold)
        [self letGo];
        opacity = g_settings.touch_opacity;
        _s = s;
        ios_layout(&s, &_l);
        [self setNeedsDisplay];
    }
    if (_looking) {
        // A drag turns the camera as far as the finger went: its speed is the stick's tilt. 9 points a 60th is a full tilt.
        double dt = dl.targetTimestamp - dl.timestamp, full = 9 * (dt > 0 ? dt * 60 : 1);
        double x = _lookSpeed.x / full, y = _lookSpeed.y / full;
        _lookSpeed = CGPointMake(_lookSpeed.x * 0.35, _lookSpeed.y * 0.35);  // (a finger's samples come unevenly)
        stick(true, x, y);
    }
    [self rumbleTo:g_settings.touch_haptics && g_joy ? atomic_load(&g_rumble) : 0];
}
@end

static OdysseyTouchView *g_view;
static UIButton *g_close;  // while the settings menu is up: it is made for a controller's B or Esc
void ios_touch_attach(void *sdl_window) {
    if (g_view) return;
    UIView *root = ios_root_view(sdl_window);
    g_view = [[OdysseyTouchView alloc] initWithFrame:root.bounds];
    [root addSubview:g_view];
    UIButtonConfiguration *c = [UIButtonConfiguration filledButtonConfiguration];
    c.image = [UIImage systemImageNamed:@"xmark"];
    c.cornerStyle = UIButtonConfigurationCornerStyleCapsule;
    c.baseBackgroundColor = [UIColor colorWithWhite:0.1 alpha:0.75];
    g_close = [UIButton buttonWithConfiguration:c primaryAction:[UIAction actionWithHandler:^(UIAction *a) {
        (void)a;
        extern void ios_menu_close(void);
        ios_menu_close();
    }]];
    g_close.accessibilityLabel = @"Close settings";
    g_close.hidden = YES;
    g_close.translatesAutoresizingMaskIntoConstraints = NO;
    [root addSubview:g_close];
    UILayoutGuide *s = root.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [g_close.topAnchor constraintEqualToAnchor:s.topAnchor constant:8], [g_close.trailingAnchor constraintEqualToAnchor:s.trailingAnchor constant:-8],
        [g_close.widthAnchor constraintEqualToConstant:44], [g_close.heightAnchor constraintEqualToConstant:44]]];
}
void ios_touch_menu(bool open) {
    if (g_view.hidden != open) {
        if (open) [g_view letGo];
        g_view.hidden = open;
        g_close.hidden = !open;
    }
}
#endif
