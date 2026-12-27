// Between the iPhone's Objective-C files.
#pragma once
#import <UIKit/UIKit.h>
#include "layout.h"
UIView *ios_root_view(void *sdl_window);          // display.m
void ios_screen_layout(LScreen *s);                // display.m
void ios_screen_set_pad(bool on);                  // display.m: a controller is (not) in use
