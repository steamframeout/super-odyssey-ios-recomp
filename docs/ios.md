# iPhone and iPad

The app is one IPA with no game in it. Everything after installing it happens on the phone: it reads your own copy of the
game, rebuilds the game's code for the phone with the compiler inside the app, and starts it. No computer is involved.

**State: new.** It plays on one iPhone that we know of. What has been checked is under [Checked and not](#checked-and-not).

## What you need

- iPhone 15 Pro or later (A17 Pro: older iPhone chips can't read the game's compressed textures), or an iPad with an M chip; iOS 17 or later.
- About 12 GB free while setting up; about 7 GB stay used.
- Your own copy of the game, version 1.0.0 (1.4.1's update can be added): a folder with `exefs` and `romfs`, or an NSP/XCI with
  the `prod.keys` of your own console, somewhere the Files app can reach.
- An app that installs IPAs on the phone: SideStore, AltStore or LiveContainer.

## Setting it up

1. Install `SuperOdyssey-iOS.ipa`.
2. In [iRAM+](https://github.com/NexSideloading/iRAM-Plus) turn on **Increased Memory Limit** and **Extended Virtual Addressing** for
   it, then install or refresh the app again. The second one is a must: the game's memory lives at an address that a normal app can't use.
3. Open the app and follow its four pages:

   | Page | What happens |
   |---|---|
   | Phone | Checks addressing, memory and free space, and says what to turn on |
   | Game | You pick the game in the Files app |
   | Build | The files are checked and written, the code is rebuilt. Once; keep the app open and the phone plugged in |
   | Start | The new code has to be allowed to run, one of the ways below |

4. Play. From then on the app opens straight into the game (or on the Start page, if you use JIT and it is off).

### Letting the game's code run

iOS runs only code that was signed with an app, and the phone has just made some. Three ways:

- **Install it with the game inside** (no JIT from then on). The app writes `SuperOdyssey-with-my-game.ipa`; open it in the app you
  installed this one with. It has the same identifier, so it updates the app and your files stay. It holds code from your game: keep it to yourself.
- **LiveContainer** (no JIT from then on). The app puts the code in its own folder; then choose **Force Sign** in the app's settings in
  LiveContainer. The two entitlements have to be LiveContainer's own.
- **JIT**, each time the game starts: *Turn on JIT with StikDebug* opens StikDebug with this app and its universal script. The code is
  loaded into memory by the app itself (`runtime/ios/machojit.c`), which is what iOS 26 and 27 ask for.

An update of the app may need the game's code built again; the game files stay.

## iPhone Duo, rotation, iPad

The picture follows the display it is on. When you open, close, turn or partly fold the phone the app takes the new size, picks the
new resolution and shape for the picture, moves the touch controls and keeps playing. With **Screen shape: Fill** (the
default here) the game itself is drawn in the display's shape, so there are no bars: about 1.42:1 on the inner display and
1.45:1 on the outer one, either way up. Held upright it fills iPhone Duo's displays too; on a long phone the picture is above the controls. Display > iPhone screen >
*Upright picture* changes that. Partly
folded like a laptop, the picture stays above the fold and the controls below it.

Dynamic resolution and MetalFX are on by default.

## Touch controls

They show when no controller is connected, and give way to one. Size, opacity and vibration are in the settings menu, under
Display > iPhone screen. Moving the phone is the game's motion control.

## Building the IPA

`.github/workflows/ios.yml` builds it on GitHub's Macs from a push to the `ios` branch, or by hand from the Actions tab; the IPA is
the run's `SuperOdyssey-iOS` artifact. On a Mac with Xcode 27.1 or later (an older SDK gets only part of iPhone Duo's displays):

```
for p in libs python llvm; do tools/ios/deps.sh $p; done   # llvm: an hour or more, once
make IOS=1 && make IOS=1 ios-builder && tools/ios/package.sh
```

`tools/ios/package.sh` stops if anything of the game's would go into the IPA.

## How it works

| Part | Where |
|---|---|
| Same renderer as macOS (Metal), any picture shape | `runtime/nvn/metal.m`, `renderer.m`, `runtime/hle/odyssey_wide.c` |
| Screen, fold, picture place | `runtime/ios/display.m`, `fold.swift`, `layout.c` (`make test-ios-layout`) |
| Touch, vibration, controller | `runtime/ios/touch.m` |
| Setup pages | `runtime/ios/wizard.m`; the work itself is the PC app's, `runtime/ui/setup.mm` and `gamebuild.c` |
| The compiler in the app: clang, lld and CPython in one framework, called in place of programs | `ios/builder/`, `runtime/ios/toolproc.c` |
| `gen.py` without Unicorn and Capstone, which iOS won't run | `tools/ios/pyshim/` (`tools/ios/test_pyshim.py` compares it with the real ones) |
| Loading the code with JIT | `runtime/ios/machojit.c`, `jit.c` (`tools/ios/test_builder.sh`) |
| The IPA with the game inside | `runtime/ios/personal_ipa.m`, `zipwrite.c` |

## Checked and not

Checked on a PC, with small programs of our own instead of the game:

- the whole path from a Switch-format module to running code: `gen.py`, clang, lld, the JIT loader, run under qemu (`tools/ios/test_builder.sh`; with LLVM 18, the app has LLVM 23)
- `gen.py` without Unicorn gives the same results as with it, about 77,000 instructions a run (`tools/ios/test_pyshim.py`)
- the picture and the touch controls on 12 screens, both of iPhone Duo's among them, either way up and partly folded (`make test-ios-layout`)
- the writer of the IPA with the game inside: other unzip programs read its files back unchanged

In Apple's iPhone Duo simulator (outer display only, no game files): the setup pages fit, the touch controls are in place upright and
sideways, and the app's size follows the screen when it is turned and after leaving the app and coming back.

On a real iPhone, by its owner: the game starts and plays, and motion reaches it.

Not checked yet:

- speed, heat and memory over a longer time, on more than one iPhone
- how long the build of the game's code takes on a phone, and whether iOS leaves it enough memory
- StikDebug's script, SideStore's update in place and LiveContainer's Force Sign with this app
- folding and unfolding a real iPhone Duo while playing

If something fails, the app's log is `SuperOdysseyRecomp.log` in its folder in the Files app (the start before it: `-previous.log`).

## Thanks

What iOS allows was learned from the documentation or behaviour of StikDebug, LiveContainer, iRAM+ and other people's ports for the iPhone; none
of their code is here. Another iPhone version of this game exists, built on a Mac:
[super-mario-odyssey-ios](https://github.com/NicholasDominici/super-mario-odyssey-ios).
