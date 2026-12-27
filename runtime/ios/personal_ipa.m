// The app with the player's own game code inside (ios_app.h): what makes JIT unnecessary. A signing app (SideStore, AltStore,
// LiveContainer) signs every library in Frameworks/ along with the app, so the game code becomes ordinary signed code. The
// phone writes that IPA from the installed app: everything in it but the old signature and the tools that aren't needed
// any more. Same bundle identifier, so installing it updates this app and keeps the game files and saves.
#include "../platform.h"
#ifdef RT_IOS
#import <Foundation/Foundation.h>
#include <sys/stat.h>

#include "ios_app.h"
#include "zipwrite.h"

static double g_total, g_done;
static void (*g_progress)(double);
static void moved(uint64_t n) { g_done += n; if (g_progress && g_total > 0) g_progress(MIN(1, g_done / g_total)); }

static bool left_out(NSString *rel) {
    static NSArray<NSString *> *no;
    if (!no) no = @[@"_CodeSignature", @"embedded.mobileprovision", @"SC_Info", @"builder", @"gamelib-src", @"Frameworks/OdysseyBuilder.framework",
                    @"Info.plist", @"Frameworks/odyssey_game.dylib", @"odyssey_game.dylib.id", @"LCAppInfo.plist"];
    for (NSString *n in no) if ([rel isEqualToString:n] || [rel hasPrefix:[n stringByAppendingString:@"/"]]) return true;
    return [rel containsString:@"_LiveContainerPatchBackUp"];
}

bool ios_personal_ipa(const char *library, const char *out, void (*progress)(double), char *why, size_t why_size) {
    @autoreleasepool {
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *app = NSBundle.mainBundle.bundlePath, *root = @"Payload/SuperOdyssey.app/", *exe = NSBundle.mainBundle.executablePath.lastPathComponent;
        NSMutableArray<NSString *> *files = [NSMutableArray new];
        struct stat st;
        g_total = g_done = 0, g_progress = progress;
        for (NSString *rel in [fm enumeratorAtPath:app]) {
            if (left_out(rel) || stat([app stringByAppendingPathComponent:rel].fileSystemRepresentation, &st) || !S_ISREG(st.st_mode)) continue;
            [files addObject:rel];
            g_total += st.st_size;
        }
        if (stat(library, &st)) { snprintf(why, why_size, "the game code isn't built yet"); return false; }
        g_total += st.st_size;
        NSNumber *room = [[NSURL fileURLWithPath:NSHomeDirectory()] resourceValuesForKeys:@[NSURLVolumeAvailableCapacityForImportantUsageKey] error:nil][NSURLVolumeAvailableCapacityForImportantUsageKey];
        if (room && room.doubleValue < g_total) { snprintf(why, why_size, "it needs %.1f GB free", g_total / 1e9); return false; }
        // (a signing app may have given the installed copy another identifier: the original one again, so it is the same app to it)
        NSMutableDictionary *info = [NSMutableDictionary dictionaryWithContentsOfFile:[app stringByAppendingPathComponent:@"Info.plist"]];
        if (info[@"OdysseyBundleIdentifier"]) info[@"CFBundleIdentifier"] = info[@"OdysseyBundleIdentifier"];
        NSString *plist = [NSTemporaryDirectory() stringByAppendingPathComponent:@"Info.plist"];
        [[NSPropertyListSerialization dataWithPropertyList:info format:NSPropertyListXMLFormat_v1_0 options:0 error:nil] writeToFile:plist atomically:YES];
        ZipOut *z = zip_create(out);
        if (!z) { snprintf(why, why_size, "the file can't be written"); return false; }
        bool ok = zip_add(z, [root stringByAppendingString:@"Info.plist"].UTF8String, plist.fileSystemRepresentation, 0644, false, NULL);
        for (NSString *rel in files) {
            if (!ok) break;
            bool stored = [@[@"png", @"zst", @"zip", @"car"] containsObject:rel.pathExtension.lowercaseString];
            ok = zip_add(z, [root stringByAppendingString:rel].UTF8String, [app stringByAppendingPathComponent:rel].fileSystemRepresentation,
                         [rel isEqualToString:exe] ? 0755 : 0644, stored, moved);
        }
        NSString *lib = @(library);
        ok = ok && zip_add(z, [root stringByAppendingString:@"Frameworks/odyssey_game.dylib"].UTF8String, library, 0755, false, moved);
        ok = ok && zip_add(z, [root stringByAppendingString:@"odyssey_game.dylib.id"].UTF8String, [lib stringByAppendingString:@".id"].fileSystemRepresentation, 0644, true, NULL);
        ok = zip_finish(z) && ok;
        if (!ok) snprintf(why, why_size, "writing it failed (is the phone full?)");
        return ok;
    }
}

bool ios_put_in_bundle(const char *library, char *why, size_t why_size) {
    @autoreleasepool {
        NSFileManager *fm = NSFileManager.defaultManager;
        NSString *app = NSBundle.mainBundle.bundlePath, *fw = [app stringByAppendingPathComponent:@"Frameworks"], *src = @(library);
        NSString *to = [fw stringByAppendingPathComponent:@"odyssey_game.dylib"], *idf = [app stringByAppendingPathComponent:@"odyssey_game.dylib.id"];
        NSError *e = nil;
        [fm createDirectoryAtPath:fw withIntermediateDirectories:YES attributes:nil error:nil];
        [fm removeItemAtPath:to error:nil];
        [fm removeItemAtPath:idf error:nil];
        bool ok = [fm copyItemAtPath:src toPath:to error:&e] && [fm copyItemAtPath:[src stringByAppendingString:@".id"] toPath:idf error:&e];
        if (!ok) snprintf(why, why_size, "%s", e.localizedDescription.UTF8String ?: "the app's folder can't be written");
        return ok;
    }
}
#endif
