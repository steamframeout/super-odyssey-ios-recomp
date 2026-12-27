// The iPhone / iPad app's own parts (runtime/ios/, docs/ios.md), for the shared code. RT_IOS only.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// ---- wizard.m: the setup pages. True: play; false: the app is closing. Main thread.
bool ios_setup(const char *root);

// ---- jit.c
bool ios_jit_on(void);         // the app may run code it made (a debugger is, or was, attached)
bool ios_jit_needs_help(void); // iOS 26 and later on most phones: each code page only with the debugger's help (StikDebug)
bool ios_jit_ready(void);      // ... and the game code can be loaded right now
bool ios_live_container(void);  // running inside LiveContainer
uint64_t ios_memory_limit(void);  // what iOS lets this app use in all, bytes (0: unknown)
bool ios_entitlement(const char *name);  // signed with it (com.apple.developer.kernel. is added)

// ---- toolproc.c: is the builder (OdysseyBuilder.framework) in this copy of the app?
bool ios_builder_there(void);
void ios_builder_error(char *out, size_t size);

// ---- personal_ipa.m: this app with the game code inside, for a signing app to install (no JIT needed then)
bool ios_personal_ipa(const char *library, const char *out, void (*progress)(double), char *why, size_t why_size);
// In LiveContainer the app's own folder can be written: the library goes there, and "Force Sign" does the rest.
bool ios_put_in_bundle(const char *library, char *why, size_t why_size);

// ---- display.m: the screen, whatever it is now - iPhone Duo's inner or outer display, any way up, any fold
typedef struct {
    int w, h;                    // drawable pixels
    float px;                    // pixels in a point
    float safe[4];               // points kept clear by the system: top, left, bottom, right
    float fold[4];               // the fold, in points: x, y, w, h (w = 0: flat or none)
    bool pad;                    // a controller is in use: no touch controls
} IosScreen;
void ios_screen(IosScreen *out);           // any thread: as of the last layout
void ios_display_attach(void *sdl_window);  // (main thread, once) follows the window from here on
bool ios_display_changed(void);             // since the last call
void ios_display_sync(void);                // main thread, each pass of the event loop: the window and its view are the screen's size
void ios_wait_foreground(void);             // any other thread: returns at once, or when the app is on screen again
// Where the game's picture goes in a drawable of w x h pixels (layout.c)
void ios_picture_rect(double w, double h, double *x, double *y, double *rw, double *rh);

const char *ios_build(void);                // this copy's build number (Info.plist)

// ---- touch.m
void ios_touch_attach(void *sdl_window);
void ios_touch_menu(bool open);  // the settings menu is up: touches go to it

#ifdef __cplusplus
}
#endif
