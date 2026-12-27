// The setup's work (runtime/ui/setup.mm: the game files, the game code) for the iPhone's own pages (wizard.m).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    bool files;     // the game files are set up
    bool built;     // ... and there is game code for this version of the app
    bool inside;    // ... in the app itself, signed with it: runs without JIT
    bool busy, failed;
    float fraction;
    char step[200], head[200], hint[900];
} IosSetupState;
void ios_setup_init(const char *root);
void ios_setup_get(IosSetupState *out);
// game: a game file (then keys, and update or NULL) or an extracted folder; NULL: only the game code, from the files there
void ios_setup_begin(const char *game, const char *keys, const char *update);
void ios_setup_find_keys(const char *package, char *out, size_t size);
bool gamelib_in_app(void);  // runtime/gamelib.c
#ifdef __cplusplus
}
#endif
