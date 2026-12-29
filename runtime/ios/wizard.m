// The setup pages (docs/ios.md), all on the phone:
//   1 Phone  what this copy of the app may do: address space, memory (iRAM+ turns both on), free space
//   2 Game   the player's own game, picked in the Files app
//   3 Build  the game files checked and written, the game code recompiled here
//   4 Start  the code the phone made has to be allowed to run: with JIT, or by installing the app again with it inside
// Each page says what is done, what is missing and the one next thing to press. A start with nothing missing shows none of it.
#include "../platform.h"
#ifdef RT_IOS
#import <Metal/Metal.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <SDL3/SDL.h>
#include <sys/stat.h>

#include "../rt.h"
#include "../settings.h"
#include "../version.h"
#include "ios_app.h"
#include "setup_ios.h"
#include "touch_view.h"

void ui_window_init(void);
SDL_Window *ui_window(void);

#define LIB "extracted/odyssey_game.dylib"
#define IPA @"SuperOdyssey-with-my-game.ipa"

typedef NS_ENUM(int, Page) { PagePhone, PageGame, PageBuild, PageStart };
static int g_result;  // 1 play, -1 closing

static double free_bytes(void) {
    NSNumber *n = [[NSURL fileURLWithPath:NSHomeDirectory()] resourceValuesForKeys:@[NSURLVolumeAvailableCapacityForImportantUsageKey] error:nil][NSURLVolumeAvailableCapacityForImportantUsageKey];
    return n.doubleValue;
}

static bool ios_gpu_ok(void) { return MTLCreateSystemDefaultDevice().supportsBCTextureCompression; }

@interface OdysseySetup : UIViewController <UIDocumentPickerDelegate>
@end

@implementation OdysseySetup {
    UIStackView *_body;
    UIScrollView *_scroll;
    Page _page;
    NSTimer *_timer;
    NSURL *_game, *_keys, *_update;
    NSMutableArray<NSURL *> *_open;  // (security scopes held while the work reads them)
    int _picking;                    // 1 game file, 2 folder, 3 keys, 4 update
    UIProgressView *_bar;
    UILabel *_step, *_left;
    CFTimeInterval _t0;
    float _f0;
    bool _wasBusy, _making, _jitShown;
    NSString *_note;
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskAll; }
- (UIStatusBarStyle)preferredStatusBarStyle { return UIStatusBarStyleDefault; }

- (void)viewDidLoad {
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemGroupedBackgroundColor;
    self.view.tintColor = [UIColor colorWithRed:0.82 green:0.16 blue:0.16 alpha:1];
    _open = [NSMutableArray new];
    _scroll = [UIScrollView new];
    _scroll.alwaysBounceVertical = YES;
    _scroll.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_scroll];
    _body = [UIStackView new];
    _body.axis = UILayoutConstraintAxisVertical;
    _body.spacing = 14;
    _body.translatesAutoresizingMaskIntoConstraints = NO;
    [_scroll addSubview:_body];
    UILayoutGuide *s = self.view.safeAreaLayoutGuide, *c = _scroll.contentLayoutGuide;
    NSLayoutConstraint *w = [_body.widthAnchor constraintEqualToAnchor:s.widthAnchor constant:-32];
    w.priority = UILayoutPriorityDefaultHigh;
    [NSLayoutConstraint activateConstraints:@[
        [_scroll.topAnchor constraintEqualToAnchor:s.topAnchor], [_scroll.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
        [_scroll.leadingAnchor constraintEqualToAnchor:s.leadingAnchor], [_scroll.trailingAnchor constraintEqualToAnchor:s.trailingAnchor],
        [_body.topAnchor constraintEqualToAnchor:c.topAnchor constant:20], [_body.bottomAnchor constraintEqualToAnchor:c.bottomAnchor constant:-32],
        [_body.centerXAnchor constraintEqualToAnchor:s.centerXAnchor], [_body.widthAnchor constraintLessThanOrEqualToConstant:600], w,
        // (never wider than the screen: a long line, as strong as `w`, made the page as wide as itself)
        [_body.widthAnchor constraintLessThanOrEqualToAnchor:s.widthAnchor constant:-32],
        [c.widthAnchor constraintEqualToAnchor:_scroll.frameLayoutGuide.widthAnchor]]];
    IosSetupState st;
    ios_setup_get(&st);
    const char *page = getenv("ODYSSEY_IOS_PAGE");  // (tools/ios/sim_shots.sh: one page, whatever is set up)
    if (page) { [self show:(Page)(atoi(page) & 3)]; return; }
    [self show:!g_ios_guest_ok ? PagePhone : !st.files ? PagePhone : !st.built ? PageBuild : PageStart];
    if (_page == PageBuild) ios_setup_begin(NULL, NULL, NULL);  // (an update of the app: the game files are there, new code is due)
    _timer = [NSTimer scheduledTimerWithTimeInterval:0.5 target:self selector:@selector(tick) userInfo:nil repeats:YES];
}

// ---- pieces
- (UILabel *)text:(NSString *)t style:(UIFontTextStyle)style color:(UIColor *)c {
    UILabel *l = [UILabel new];
    l.text = t;
    l.numberOfLines = 0;
    l.font = [UIFont preferredFontForTextStyle:style];
    l.adjustsFontForContentSizeCategory = YES;
    l.textColor = c;
    return l;
}
- (UIView *)card:(NSArray<UIView *> *)views {
    UIStackView *s = [[UIStackView alloc] initWithArrangedSubviews:views];
    s.axis = UILayoutConstraintAxisVertical;
    s.spacing = 8;
    s.layoutMargins = UIEdgeInsetsMake(14, 16, 14, 16);
    s.layoutMarginsRelativeArrangement = YES;
    s.backgroundColor = UIColor.secondarySystemGroupedBackgroundColor;
    s.layer.cornerRadius = 14;
    s.layer.cornerCurve = kCACornerCurveContinuous;
    return s;
}
- (UIView *)row:(int)state title:(NSString *)title detail:(NSString *)detail {  // state: 1 fine, 0 could be better, -1 needed
    UIImageView *i = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:state > 0 ? @"checkmark.circle.fill" : state ? @"xmark.octagon.fill" : @"exclamationmark.triangle.fill"]];
    i.tintColor = state > 0 ? UIColor.systemGreenColor : state ? UIColor.systemRedColor : UIColor.systemOrangeColor;
    i.preferredSymbolConfiguration = [UIImageSymbolConfiguration configurationWithTextStyle:UIFontTextStyleTitle3];
    [i setContentHuggingPriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    [i setContentCompressionResistancePriority:UILayoutPriorityRequired forAxis:UILayoutConstraintAxisHorizontal];
    i.accessibilityLabel = state > 0 ? @"Ready" : state ? @"Needed" : @"Recommended";
    UIStackView *t = [[UIStackView alloc] initWithArrangedSubviews:@[[self text:title style:UIFontTextStyleHeadline color:UIColor.labelColor],
                                                                    [self text:detail style:UIFontTextStyleSubheadline color:UIColor.secondaryLabelColor]]];
    t.axis = UILayoutConstraintAxisVertical;
    t.spacing = 2;
    UIStackView *r = [[UIStackView alloc] initWithArrangedSubviews:@[i, t]];
    r.spacing = 12;
    r.alignment = UIStackViewAlignmentTop;
    return r;
}
- (UIButton *)button:(NSString *)t main:(bool)main action:(void (^)(void))f {
    UIButtonConfiguration *c = main ? [UIButtonConfiguration filledButtonConfiguration] : [UIButtonConfiguration tintedButtonConfiguration];
    c.title = t;
    c.cornerStyle = UIButtonConfigurationCornerStyleLarge;
    c.contentInsets = NSDirectionalEdgeInsetsMake(12, 16, 12, 16);
    return [UIButton buttonWithConfiguration:c primaryAction:[UIAction actionWithHandler:^(UIAction *a) { (void)a; f(); }]];
}
- (void)add:(UIView *)v { [_body addArrangedSubview:v]; }
- (void)head:(NSString *)t sub:(NSString *)sub {
    static NSString *const steps[] = {@"Phone", @"Game", @"Build", @"Start"};
    NSMutableAttributedString *a = [NSMutableAttributedString new];
    for (int i = 0; i < 4; i++) {
        NSDictionary *at = @{NSFontAttributeName: [UIFont preferredFontForTextStyle:i == _page ? UIFontTextStyleHeadline : UIFontTextStyleSubheadline],
                             NSForegroundColorAttributeName: i == _page ? self.view.tintColor : i < _page ? UIColor.labelColor : UIColor.tertiaryLabelColor};
        [a appendAttributedString:[[NSAttributedString alloc] initWithString:[NSString stringWithFormat:@"%d %@%@", i + 1, steps[i], i < 3 ? @"   " : @""] attributes:at]];
    }
    UILabel *l = [UILabel new];
    l.attributedText = a;
    l.accessibilityLabel = [NSString stringWithFormat:@"Step %d of 4, %@", _page + 1, steps[_page]];
    [self add:l];
    UILabel *h = [self text:t style:UIFontTextStyleLargeTitle color:UIColor.labelColor];
    h.font = [UIFontMetrics.defaultMetrics scaledFontForFont:[UIFont systemFontOfSize:30 weight:UIFontWeightBold]];
    h.accessibilityTraits = UIAccessibilityTraitHeader;
    [self add:h];
    if (sub) [self add:[self text:sub style:UIFontTextStyleBody color:UIColor.secondaryLabelColor]];
}
- (void)show:(Page)p {
    if (p == PageStart && !g_ios_guest_ok) p = PagePhone;
    _page = p;
    [self rebuild];
    [_scroll setContentOffset:CGPointZero animated:NO];
}
- (void)rebuild {
    for (UIView *v in _body.arrangedSubviews.copy) [v removeFromSuperview];
    _bar = nil, _step = _left = nil;
    switch (_page) {
    case PagePhone: [self phone]; break;
    case PageGame: [self gamePage]; break;
    case PageBuild: [self build]; break;
    case PageStart: [self start]; break;
    }
    [self add:[self text:[NSString stringWithFormat:@"Super Odyssey %s, build %s. Log: SuperOdysseyRecomp.log in this app's folder in Files.", APP_VERSION, ios_build()]
                   style:UIFontTextStyleFootnote color:UIColor.tertiaryLabelColor]];
}
- (void)open:(NSString *)url { [UIApplication.sharedApplication openURL:[NSURL URLWithString:url] options:@{} completionHandler:nil]; }

// ---- 1
- (void)phone {
    double limit = ios_memory_limit() / 1e9, ram = plat_total_ram() / 1e9, room = free_bytes() / 1e9;
    bool more = ios_entitlement("increased-memory-limit");
    [self head:@"Set up your phone" sub:@"Everything happens on this phone. Your game stays on it."];
    NSMutableArray *rows = [NSMutableArray new];
    [rows addObject:[self row:g_ios_guest_ok ? 1 : -1 title:@"Extended addressing"
        detail:g_ios_guest_ok ? @"On. The game's memory has its place."
             : ios_entitlement("extended-virtual-addressing") ? @"It is on, but the space the game needs is taken this time. Close the app completely and open it again."
             : @"Off. The game can't start without it: turn on Extended Virtual Addressing for this app in iRAM+, then install the app again."]];
    [rows addObject:[self row:more || limit >= 5.5 ? 1 : ram < 7 ? -1 : 0 title:@"Extra memory"
        detail:[NSString stringWithFormat:@"%@ iOS lets this app use %.1f GB of the phone's %.0f GB.%@", more ? @"On." : @"Off.", limit > 0 ? limit : ram / 2, ram,
                more || limit >= 5.5 ? @"" : @" The game needs 5 to 6 GB: turn on Increased Memory Limit in iRAM+ too."]]];
    IosSetupState st;
    ios_setup_get(&st);
    if (!st.files) [rows addObject:[self row:room > 14 ? 1 : room > 9 ? 0 : -1 title:@"Free space"
        detail:[NSString stringWithFormat:@"%.0f GB free. Setting up needs about 12 GB; the game keeps about 7 GB.", room]]];
    if (!ios_gpu_ok()) [rows addObject:[self row:-1 title:@"Graphics chip"
        detail:@"This one can't read the game's textures (BC formats). It takes an iPhone 15 Pro or later, or an iPad with an M chip."]];
    [self add:[self card:rows]];
    if (!g_ios_guest_ok || !more) {
        NSString *bid = NSBundle.mainBundle.bundleIdentifier;
        [self add:[self card:@[
            [self text:@"With iRAM+" style:UIFontTextStyleHeadline color:UIColor.labelColor],
            [self text:[NSString stringWithFormat:@"1. Install iRAM+ the way you installed this app, and sign in with the same Apple Account.\n"
                         "2. Under Entitlements turn on Increased Memory Limit and Extended Virtual Addressing.\n"
                         "3. Choose this app (%@) and add them.\n4. Install or refresh this app again in your signing app, then open it.", ios_live_container() ? @"LiveContainer: it runs this one" : bid]
                 style:UIFontTextStyleSubheadline color:UIColor.secondaryLabelColor],
            [self button:@"Get iRAM+" main:!g_ios_guest_ok action:^{ [self open:@"https://github.com/NexSideloading/iRAM-Plus"]; }]]]];
    }
    UIButton *b = [self button:st.files ? @"Continue" : @"Next: your game" main:g_ios_guest_ok action:^{
        if (!g_ios_guest_ok) { [self tell:@"Extended addressing is off" text:@"Setting up works, but the game can't start until it is on."]; }
        IosSetupState s;
        ios_setup_get(&s);
        [self show:s.built ? PageStart : s.files ? PageBuild : PageGame];
        if (self->_page == PageBuild && !s.busy) ios_setup_begin(NULL, NULL, NULL);
    }];
    [self add:b];
}

// ---- 2
- (void)gamePage {
    [self head:@"Choose your game" sub:@"Your own copy of the game, version 1.0.0, or 1.4.1. Nothing from the game comes with this app."];
    bool file = _game && ![self isFolder:_game];
    [self add:[self card:@[
        [self row:_game ? 1 : -1 title:@"Game" detail:_game ? _game.lastPathComponent : @"A folder with exefs and romfs in it, or a game file (NSP, XCI)."],
        [self button:@"Choose folder" main:!_game action:^{ [self pick:2]; }], [self button:@"Choose game file" main:false action:^{ [self pick:1]; }]]]];
    if (file) {
        [self add:[self card:@[[self row:_keys ? 1 : -1 title:@"Your console's keys" detail:_keys ? _keys.lastPathComponent : @"A game file is read with the prod.keys of your own console. They are only read, never copied."],
                               [self button:_keys ? @"Choose others" : @"Choose prod.keys" main:!_keys action:^{ [self pick:3]; }]]]];
        [self add:[self card:@[[self row:1 title:@"Update (optional)" detail:_update ? _update.lastPathComponent : @"None: the game as it is, 1.0.0. The 1.4.1 update's NSP can be added."],
                               [self button:_update ? @"Remove" : @"Choose the update" main:false action:^{ if (self->_update) { self->_update = nil; [self rebuild]; } else [self pick:4]; }]]]];
    }
    if (_note) [self add:[self card:@[[self row:0 title:@"That can't be used" detail:_note]]]];
    UIButton *go = [self button:@"Install" main:true action:^{ [self install]; }];
    go.enabled = _game && (!file || _keys);
    [self add:go];
    [self add:[self button:@"Back" main:false action:^{ [self show:PagePhone]; }]];
}
- (bool)isFolder:(NSURL *)u {
    struct stat st;
    return stat(u.fileSystemRepresentation, &st) == 0 && S_ISDIR(st.st_mode);
}
- (void)pick:(int)what {
    _picking = what;
    UIDocumentPickerViewController *p = [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[what == 2 ? UTTypeFolder : UTTypeItem] asCopy:NO];
    p.delegate = self;
    [self presentViewController:p animated:YES completion:nil];
}
- (void)documentPicker:(UIDocumentPickerViewController *)c didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
    NSURL *u = urls.firstObject;
    if (!u) return;
    if ([u startAccessingSecurityScopedResource]) [_open addObject:u];  // (kept to the end of the setup)
    NSString *e = u.pathExtension.lowercaseString;
    _note = nil;
    if (_picking == 1) {
        if ([e isEqualToString:@"nsp"] || [e isEqualToString:@"xci"]) {
            _game = u;
            char k[1100];
            ios_setup_find_keys(u.fileSystemRepresentation, k, sizeof k);
            if (!_keys && k[0]) _keys = [NSURL fileURLWithPath:@(k)];
        } else _note = [e isEqualToString:@"nsz"] || [e isEqualToString:@"xcz"] ? @"Compressed NSZ and XCZ files aren't read here: use the NSP or XCI." : @"Choose an NSP or XCI file.";
    } else if (_picking == 2) _game = u;
    else if (_picking == 3) _keys = u;
    else if ([e isEqualToString:@"nsp"]) _update = u;
    else _note = @"The update is an NSP file.";
    [self rebuild];
}
- (void)install {
    bool file = ![self isFolder:_game];
    _t0 = 0;
    ios_setup_begin(_game.fileSystemRepresentation, file ? _keys.fileSystemRepresentation : NULL, file ? _update.fileSystemRepresentation : NULL);
    [self show:PageBuild];
}

// ---- 3
- (void)build {
    IosSetupState s;
    ios_setup_get(&s);
    if (s.failed) {
        [self head:@(s.head) sub:@(s.hint)];
        [self add:[self button:@"Try again" main:true action:^{
            IosSetupState t;
            ios_setup_get(&t);
            if (t.files) { self->_t0 = 0; ios_setup_begin(NULL, NULL, NULL); [self show:PageBuild]; }
            else if (self->_game) [self install];
            else [self show:PageGame];
        }]];
        [self add:[self button:@"Choose the game again" main:false action:^{ [self show:PageGame]; }]];
        return;
    }
    [self head:@"Building your game" sub:@"The game's code is being rewritten for this phone. It takes a while, once: often 10 to 30 minutes. Keep the app open and the phone plugged in; it may get warm."];
    _bar = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    _step = [self text:@(s.step) style:UIFontTextStyleHeadline color:UIColor.labelColor];
    _left = [self text:@" " style:UIFontTextStyleSubheadline color:UIColor.secondaryLabelColor];
    [self add:[self card:@[_step, _bar, _left]]];
}

// ---- 4
- (void)start {
    IosSetupState s;
    ios_setup_get(&s);
    bool ready = s.inside || ios_jit_ready();
    _jitShown = ready;
    if (ready) {
        [self head:@"Ready to play" sub:s.inside ? @"The game's code is part of the app: it opens straight into the game from now on." : @"JIT is on."];
        [self add:[self card:@[[self row:1 title:@"Game" detail:@"Set up"], [self row:1 title:@"Game code" detail:s.inside ? @"Signed with the app. No JIT needed." : @"Loaded with JIT."]]]];
        [self add:[self button:@"Play" main:true action:^{ g_result = 1; }]];
        return;
    }
    [self head:@"One last thing" sub:@"iOS only runs code that was signed with an app, and this phone has just made some. Choose one of these."];
    if (ios_live_container()) {
        [self add:[self card:@[[self text:@"Sign it in LiveContainer (recommended)" style:UIFontTextStyleHeadline color:UIColor.labelColor],
            [self text:@"Once, and the game runs without JIT from then on. Press the button, close the app, hold it in LiveContainer, open its Settings and press Force Sign." style:UIFontTextStyleSubheadline color:UIColor.secondaryLabelColor],
            [self button:@"Put the game code in the app" main:true action:^{
                char why[300] = "";
                bool ok = ios_put_in_bundle(LIB, why, sizeof why);
                [self tell:ok ? @"Done" : @"That didn't work" text:ok ? @"Now close the app and press Force Sign in its LiveContainer settings." : @(why)];
            }]]]];
    } else {
        [self add:[self card:@[[self text:@"Install it with the game inside (recommended)" style:UIFontTextStyleHeadline color:UIColor.labelColor],
            [self text:@"Once, and the game runs at full speed without JIT from then on. The phone writes an app file with your game code in it; open it in the app you installed this one with (SideStore, AltStore). "
                        "It updates this app: your game files stay. The file has code from your game in it: don't share it." style:UIFontTextStyleSubheadline color:UIColor.secondaryLabelColor],
            [self button:_making ? @"Writing the file..." : @"Make the app file" main:true action:^{ [self makeIpa]; }]]]];
    }
    bool help = ios_jit_needs_help();
    [self add:[self card:@[[self text:@"Use JIT" style:UIFontTextStyleHeadline color:UIColor.labelColor],
        [self text:help ? @"Each time you start the game: open StikDebug and turn JIT on for this app with its universal script. On iOS 27 StikDebug pairs with the phone by itself, no computer needed."
                        : @"Each time you start the game: turn JIT on for this app in StikDebug or SideStore." style:UIFontTextStyleSubheadline color:UIColor.secondaryLabelColor],
        [self text:!ios_jit_on() ? @"JIT is off." : @"JIT is on, but the debugger has left: turn it on again with the universal script." style:UIFontTextStyleSubheadline color:UIColor.systemOrangeColor],
        [self button:@"Turn on JIT with StikDebug" main:false action:^{ [self jit]; }],
        [self button:@"Get StikDebug" main:false action:^{ [self open:@"https://github.com/StikDebug/StikDebug"]; }]]]];
}
- (void)jit {
    NSString *u = [NSString stringWithFormat:@"stikdebug://enable-jit?bundle-id=%@&pid=%d&script-name=universal.js", NSBundle.mainBundle.bundleIdentifier, getpid()];
    [UIApplication.sharedApplication openURL:[NSURL URLWithString:u] options:@{} completionHandler:^(BOOL ok) {
        if (!ok) [self tell:@"StikDebug isn't installed" text:@"Install it first, then come back here."];
    }];
}
- (void)makeIpa {
    if (_making) return;
    _making = true;
    [self rebuild];
    NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject, *out = [docs stringByAppendingPathComponent:IPA];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        char why[300] = "";
        bool ok = ios_personal_ipa(LIB, out.fileSystemRepresentation, NULL, why, sizeof why);
        NSString *w = @(why);
        dispatch_async(dispatch_get_main_queue(), ^{
            self->_making = false;
            [self rebuild];
            if (!ok) { [self tell:@"The app file wasn't made" text:w]; return; }
            UIActivityViewController *a = [[UIActivityViewController alloc] initWithActivityItems:@[[NSURL fileURLWithPath:out]] applicationActivities:nil];
            a.popoverPresentationController.sourceView = self.view;
            a.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(self.view.bounds), CGRectGetMidY(self.view.bounds), 1, 1);
            [self presentViewController:a animated:YES completion:nil];
        });
    });
}
- (void)tell:(NSString *)t text:(NSString *)x {
    UIAlertController *a = [UIAlertController alertControllerWithTitle:t message:x preferredStyle:UIAlertControllerStyleAlert];
    [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:a animated:YES completion:nil];
}

- (void)tick {
    if (_page == PageStart) {
        IosSetupState s;
        ios_setup_get(&s);
        if ((s.inside || ios_jit_ready()) != _jitShown) [self rebuild];
        return;
    }
    if (_page != PageBuild) return;
    IosSetupState s;
    ios_setup_get(&s);
    if (_bar) {
        _bar.progress = s.fraction;
        if (![_step.text isEqualToString:@(s.step)]) _step.text = @(s.step);
        CFTimeInterval now = CACurrentMediaTime();
        if (_t0 == 0) _t0 = now, _f0 = s.fraction;
        double done = s.fraction - _f0, t = now - _t0;
        _left.text = done > 0.04 && t > 30 ? [NSString stringWithFormat:@"%.0f%%, about %.0f min left", s.fraction * 100, ceil(t / done * (1 - s.fraction) / 60)]
                                            : [NSString stringWithFormat:@"%.0f%%", s.fraction * 100];
    }
    if (_wasBusy && !s.busy) {
        if (s.failed) [self rebuild];
        else {
            for (NSURL *u in _open) [u stopAccessingSecurityScopedResource];
            [_open removeAllObjects];
            [self show:PageStart];
        }
    }
    _wasBusy = s.busy;
}
- (void)close { [_timer invalidate]; }
@end

void ios_controls_shown(void *w) {
    ios_touch_attach(w);
    CALayer *pic = [CALayer layer];
    pic.backgroundColor = [UIColor colorWithRed:0.35 green:0.55 blue:0.75 alpha:1].CGColor;
    [ios_root_view(w).layer insertSublayer:pic atIndex:0];
    [NSTimer scheduledTimerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *t) {
        (void)t;
        IosScreen s;
        ios_screen(&s);
        static int lw, lh, lsw, lsh;  // (what sim_shots.sh compares: the screen's size, and SDL's)
        int sw = 0, sh = 0;
        SDL_GetWindowSizeInPixels(w, &sw, &sh);
        int pw0 = 0, ph0 = 0;
        SDL_GetWindowSize(w, &pw0, &ph0);
        if (lw != s.w || lh != s.h || lsw != pw0 || lsh != ph0)
            LOG("[ios] test: screen %d x %d px, SDL %d x %d px, %d x %d points, %.0f a point\n", s.w, s.h, sw, sh, pw0, ph0, s.px);
        lw = s.w, lh = s.h, lsw = pw0, lsh = ph0;
        double x, y, pw, ph;
        ios_picture_rect(s.w / s.px, s.h / s.px, &x, &y, &pw, &ph);
        pic.frame = CGRectMake(x, y, pw, ph);
    }];
}

bool ios_setup(const char *root) {
    ui_window_init();
    settings_load();
    ios_setup_init(root);
    IosSetupState s;
    ios_setup_get(&s);
    LOG("[ios] build %s, %s, game files %d, game code %d (in the app %d), JIT %d (needs help %d), memory limit %llu MB, LiveContainer %d, builder %d\n",
        ios_build(), g_ios_guest_ok ? "guest window ok" : "NO guest window", s.files, s.built, s.inside, ios_jit_on(), ios_jit_needs_help(),
        (unsigned long long)(ios_memory_limit() >> 20), ios_live_container(), ios_builder_there());
    if (s.inside) {  // (installed with the game code inside: the file it came from can go. The code itself stays: an update of the app
        NSString *docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;  // comes without it)
        [NSFileManager.defaultManager removeItemAtPath:[docs stringByAppendingPathComponent:IPA] error:nil];
    }
    if (g_ios_guest_ok && s.built && (s.inside || ios_jit_ready()) && !getenv("ODYSSEY_IOS_SETUP")) return true;
    const char *page = getenv("ODYSSEY_IOS_PAGE");
    if (page && atoi(page) >= 5) {  // (the touch controls round an empty picture: sim_shots.sh)
        void ios_controls_shown(void *w);
        ios_controls_shown(ui_window());
        if (atoi(page) == 6) {  // (held sideways)
            UIWindowScene *sc = ios_root_view(ui_window()).window.windowScene;
            [sc requestGeometryUpdateWithPreferences:[[UIWindowSceneGeometryPreferencesIOS alloc] initWithInterfaceOrientations:UIInterfaceOrientationMaskLandscapeRight]
                                        errorHandler:^(NSError *e) { LOG("[ios] test: %s\n", e.localizedDescription.UTF8String); }];
        }
        for (;;) { SDL_Event e; while (SDL_PollEvent(&e)) {} ios_display_sync(); [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]]; }
    }
    UIViewController *top = ios_root_view(ui_window()).window.rootViewController;
    OdysseySetup *v = [OdysseySetup new];
    v.modalPresentationStyle = UIModalPresentationFullScreen;
    g_result = 0;
    [top presentViewController:v animated:NO completion:nil];
    while (!g_result) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) if (e.type == SDL_EVENT_QUIT) g_result = -1;
        [NSRunLoop.mainRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.02]];
    }
    [v close];
    [v dismissViewControllerAnimated:NO completion:nil];
    return g_result > 0;
}
#endif
