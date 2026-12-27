// The screen the game is on, as it is now (ios_app.h). iPhone Duo moves the app's window between its outer and its inner
// display and resizes it when it is opened, closed or turned; an iPad does it with a finger. SDL's view fills the window, so a
// view inside it is told of every change by UIKit's own layout pass, with the new size, scale and safe area together.
#include "../platform.h"
#ifdef RT_IOS
#import <UIKit/UIKit.h>
#include <SDL3/SDL.h>
#include <os/lock.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>

#include "../settings.h"
#include "ios_app.h"
#include "layout.h"
#include "touch_view.h"

static os_unfair_lock g_lock = OS_UNFAIR_LOCK_INIT;
static IosScreen g_screen;
static bool g_changed;
static SDL_Window *g_window;

void ios_screen(IosScreen *out) {
    os_unfair_lock_lock(&g_lock);
    *out = g_screen;
    os_unfair_lock_unlock(&g_lock);
    if (out->px <= 0) out->px = 1;
}
bool ios_display_changed(void) {
    os_unfair_lock_lock(&g_lock);
    bool c = g_changed;
    g_changed = false;
    os_unfair_lock_unlock(&g_lock);
    return c;
}
void ios_screen_set_pad(bool on) {
    os_unfair_lock_lock(&g_lock);
    if (g_screen.pad != on) g_screen.pad = on, g_changed = true;
    os_unfair_lock_unlock(&g_lock);
}

void ios_screen_layout(LScreen *s) {  // (what layout.c takes)
    IosScreen i;
    ios_screen(&i);
    *s = (LScreen){.w = i.w / i.px, .h = i.h / i.px, .top = i.safe[0], .left = i.safe[1], .bottom = i.safe[2], .right = i.safe[3],
                   .fold = {i.fold[0], i.fold[1], i.fold[2], i.fold[3]}, .pad = i.pad, .portrait = g_settings.portrait_picture,
                   .scale = g_settings.touch_size / 100.0};
}
void ios_picture_rect(double w, double h, double *x, double *y, double *rw, double *rh) {
    LScreen s;
    ios_screen_layout(&s);
    *x = *y = 0, *rw = w, *rh = h;
    if (s.w <= 0 || s.h <= 0) return;
    LLayout l;
    ios_layout(&s, &l);
    // (in this drawable's pixels: for a frame or two after a fold it still has the old size)
    double kx = w / s.w, ky = h / s.h;
    *x = l.picture.x * kx, *y = l.picture.y * ky, *rw = l.picture.w * kx, *rh = l.picture.h * ky;
}

// ---- the fold (iOS 27.1, iPhone Duo): UIView's reserved regions of the "division" kind, there only while partly folded
void ios_fold_region(const void *view, double out[4]);  // (fold.swift)

// ---- in the background: iOS takes no GPU work from the app then, and tries its window in other sizes for the app switcher's pictures
static _Atomic bool g_away;
static _Atomic int g_waiting;
void ios_wait_foreground(void) {
    if (!atomic_load(&g_away) || pthread_main_np()) return;
    atomic_fetch_add(&g_waiting, 1);
    while (atomic_load(&g_away)) usleep(20000);
    atomic_fetch_sub(&g_waiting, 1);
}

@interface OdysseyScreenView : UIView
@end
@implementation OdysseyScreenView
- (void)away {
    atomic_store(&g_away, true);
    // (the frame being drawn gets to its end or to its next submission: the app is stopped soon after this returns)
    for (int i = 0; i < 50 && !atomic_load(&g_waiting); i++) usleep(5000);
}
- (void)back {
    atomic_store(&g_away, false);
    [self fit];
}
// The window, SDL's view and SDL's idea of them are the scene's size. SDL sets its view's frame from an old call that can tell the way
// the phone was held before, and its window's size from the display's mode, which is upright.
- (void)fit {
    UIWindow *w = self.window;
    UIView *root = w.rootViewController.view;
    if (!w || !root || atomic_load(&g_away)) return;
    CGSize s = w.windowScene.coordinateSpace.bounds.size;
    if (s.width < 1 || s.height < 1) return;
    if (!CGSizeEqualToSize(w.bounds.size, s)) w.frame = CGRectMake(0, 0, s.width, s.height);
    if (!CGSizeEqualToSize(root.bounds.size, w.bounds.size)) root.frame = w.bounds;
    CGFloat scale = self.traitCollection.displayScale;
    if (scale > 0 && root.layer.contentsScale != scale) root.layer.contentsScale = scale, [root setNeedsLayout];
    int sw = 0, sh = 0;
    if (g_window && SDL_GetWindowSize(g_window, &sw, &sh) && (sw != (int)root.bounds.size.width || sh != (int)root.bounds.size.height))
        [root setNeedsLayout];  // (its view controller tells SDL the size at each layout)
    [root layoutIfNeeded];
    [self note];
}
- (void)note {
    UIWindow *w = self.window;
    if (!w || atomic_load(&g_away)) return;
    CGSize s = self.bounds.size;
    CGFloat scale = self.traitCollection.displayScale > 0 ? self.traitCollection.displayScale : 1;
    UIEdgeInsets e = self.safeAreaInsets;
    double f[4] = {0};
    ios_fold_region((__bridge const void *)self, f);
    IosScreen n = {.w = (int)lround(s.width * scale), .h = (int)lround(s.height * scale), .px = (float)scale,
                   .safe = {(float)e.top, (float)e.left, (float)e.bottom, (float)e.right},
                   .fold = {(float)f[0], (float)f[1], (float)f[2], (float)f[3]}};
    os_unfair_lock_lock(&g_lock);
    n.pad = g_screen.pad;
    if (memcmp(&n, &g_screen, sizeof n)) g_screen = n, g_changed = true;
    os_unfair_lock_unlock(&g_lock);
}
- (void)layoutSubviews { [super layoutSubviews]; [self note]; }
- (void)safeAreaInsetsDidChange { [super safeAreaInsetsDidChange]; [self note]; }
- (void)didMoveToWindow { [super didMoveToWindow]; [self note]; }
@end

UIView *ios_root_view(void *sdl_window) {
    UIWindow *w = (__bridge UIWindow *)SDL_GetPointerProperty(SDL_GetWindowProperties(sdl_window), SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);
    return w.rootViewController.view;
}

const char *ios_build(void) {
    static char b[32];
    if (!b[0]) snprintf(b, sizeof b, "%s", [[NSBundle.mainBundle objectForInfoDictionaryKey:@"CFBundleVersion"] description].UTF8String ?: "?");
    return b;
}

static OdysseyScreenView *g_view;
void ios_display_sync(void) { [g_view fit]; }

void ios_display_attach(void *sdl_window) {
    UIView *root = ios_root_view(sdl_window);
    g_window = sdl_window;
    OdysseyScreenView *v = [[OdysseyScreenView alloc] initWithFrame:root.bounds];
    v.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    v.userInteractionEnabled = NO;
    v.backgroundColor = UIColor.clearColor;
    [root addSubview:v];
    g_view = v;
    NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
    [nc addObserver:v selector:@selector(away) name:UIApplicationDidEnterBackgroundNotification object:nil];
    [nc addObserver:v selector:@selector(back) name:UIApplicationWillEnterForegroundNotification object:nil];
    [nc addObserver:v selector:@selector(back) name:UIApplicationDidBecomeActiveNotification object:nil];
    [v layoutIfNeeded];
    [v note];
    if (@available(iOS 17.0, *))
        [v registerForTraitChanges:@[UITraitDisplayScale.class, UITraitHorizontalSizeClass.class, UITraitVerticalSizeClass.class] withAction:@selector(note)];
    // (folding the phone a little moves nothing else: the size stays, only the region comes or goes)
    [NSTimer scheduledTimerWithTimeInterval:0.2 repeats:YES block:^(NSTimer *t) { (void)t; [v note]; }];
    [UIApplication sharedApplication].idleTimerDisabled = YES;
}
#endif
