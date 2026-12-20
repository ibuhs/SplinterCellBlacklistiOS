# SplinterCellBlacklistiOS

**Tom Clancy's Splinter Cell: Blacklist for Xbox 360, statically recompiled to native ARM64 for iOS with direct Metal rendering.**

ReXGlue translates the game's executable. The app reads levels, movies and sound from the player's own two disc images. This repository contains the build scripts, host code and patches. Keep the image, generated sources, compiled app, signing material and shader recordings private.

The game is also in [Xenith](https://github.com/ibuhs/Xenith), one app for all of these ports.

## Contents

[Status](#status) · [How it works](#how-it-works) · [What you need](#what-you-need) · [Build](#build) · [Install and run](#install-and-run) · [Controls](#controls-hud-and-settings) · [Performance](#performance) · [Technical notes](#technical-notes) · [Repository layout](#repository-layout) · [License](#license)

## Status

The game runs on an iPhone Duo from the title through both disc changes of a new game into the opening mission. In a first launch of 7 minutes there was no crash, and 13 of 19 gameplay windows held the game's 30 FPS cap.

On a Mac, every campaign mission, the Paladin and eight side missions were opened and played for short stretches without a crash. Resuming at a checkpoint after a relaunch works there too.

### Known issues

No mission has been played through. On the Mac each campaign mission was opened at its checkpoints with a [test command](mac-app/test_commands.cpp) and played for about 15 seconds at a time. Spies vs. Mercs, online play and co-op with a second player were not tried. The game expects Xbox Live for them.

## How it works

```mermaid
flowchart LR
  ISO[Two disc images] --> V[Verify and stage]
  V --> X[default.xex]
  X --> R[ReXGlue] --> C[C++] --> A[ARM64 app]
  ISO --> A
  A --> M[XeniOS Metal renderer]
```

| Component | Role |
| --- | --- |
| CPU | ReXGlue 0.13.1 translates PowerPC functions ahead of time |
| GPU | The Metal driver translates Xbox 360 shaders and records pipelines |
| System | The patched runtime handles guest memory, files and input. RemoteIO plays sound on iOS |

## What you need

Use an Apple Silicon Mac with Xcode, the iPhoneOS SDK, CMake 3.25 or later, Ninja, Python 3, the ReXGlue 0.13.1 ARM64 SDK, MoltenVK and a Release Ninja build of XeniOS. The Metal driver requires iOS 26 or later. Use your own development signing identity and provisioning profile.

### Verified disc revisions

| Title ID | Media ID | Version | Disc |
| --- | --- | --- | --- |
| 555308B6 | 054F5A57 | 0.0.0.5 | 1 of 2 |
| 555308B6 | 5E86F600 | 0.0.0.5 | 2 of 2 |

[disc-manifest.json](disc-manifest.json) pins the executable hashes. Both executables translate to the same code, so one build runs either disc. **The game needs both discs**: a new game asks for Disc 2 before the first mission, and the missions alternate between them.

## Build

Run from the project root. Use a private working directory under `local/`.

### 1. Translate the game code

```sh
rexglue_sdk='/path/to/extracted/rexglue-sdk'
iso='/path/to/Splinter Cell Blacklist.iso'
python3 stage.py "$iso"
(cd local && "$rexglue_sdk/bin/rexglue" codegen scblacklist_manifest.toml)
```

`stage.py` verifies the disc and extracts `default.xex`. Codegen translates about 130,900 functions.

### 2. Build the iOS runtime

The released ReXGlue 0.13.1 libraries target macOS, so the runtime is built from source with the [runtime patches](runtime-patches) applied. Set `moltenvk_ios` to the full path of `static/MoltenVK.xcframework/ios-arm64/libMoltenVK.a` in the MoltenVK package.

```sh
git clone --branch v0.13.1 --recurse-submodules \
  https://github.com/rexglue/rexglue-sdk.git local/rexglue-source
for patch in runtime-patches/*.patch; do
  git -C local/rexglue-source apply "$PWD/$patch" || exit 1
done
moltenvk_ios='/path/to/ios-arm64/libMoltenVK.a'
ios_sdk=$(xcrun --sdk iphoneos --show-sdk-path)
cmake -S local/rexglue-source -B local/rexglue-source/out/build/ios-arm64 -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_MACOSX_BUNDLE=OFF \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_BUILD_TESTS=OFF -DREXGLUE_ENABLE_TRACY=OFF \
  -DIconv_IS_BUILT_IN=OFF -DIconv_LIBRARY="$ios_sdk/usr/lib/libiconv.tbd" \
  -DREXGLUE_IOS_MOLTENVK_LIBRARY="$moltenvk_ios"
cmake --build local/rexglue-source/out/build/ios-arm64 --parallel 8 --target \
  rexapp rexxam rexxbdm rexfilesystem rexapu rexhid rexui rexgpu-xenos-vulkan \
  rexapu-sdl3 rexhid-sdl3 rexui-sdl3
```

The app expects the finished `.dylib` files in `local/rexglue-source/out/ios-arm64`.

### 3. Build the Metal driver

Build XeniOS for iOS first. The driver applies the [renderer patches](metal-driver/patches) to local copies of the affected source files. When Xcode has replaced the SDK version the XeniOS build was configured with, the scripts use the installed SDK.

```sh
XENIOS_SOURCE='/path/to/XeniOS' \
XENIOS_BUILD='/path/to/XeniOS/ios-release-build' \
REXGLUE_SDK="$rexglue_sdk" \
  metal-driver/build-ios.sh
```

The result is `local/xenios-gpu/ios/librexgpu-xenos-metal.dylib`.

### 4. Build the app

```sh
cmake -S ios-app -B local/build-ios -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -DREXGLUE_SDK="$rexglue_sdk" -DREXGLUE_IOS_SOURCE="$PWD/local/rexglue-source" \
  -DSCBLACKLIST_METAL_DRIVER="$PWD/local/xenios-gpu/ios/librexgpu-xenos-metal.dylib"
cmake --build local/build-ios --parallel 8
```

Place your own recorded `555308B6.xsh` and `555308B6.metal.xpso` in `local/shader-store/` before configuring to bundle them. Without recordings the app builds each pipeline on first use. See [Shader compilation](#shader-compilation).

### Windowed macOS build for testing

Build XeniOS for macOS with Ninja and LTO disabled. Set `XENIOS_SOURCE` and `XENIOS_BUILD` to the source and Mac build directories, respectively.

```sh
REXGLUE_SDK="$rexglue_sdk" sh metal-driver/build-mac.sh
cmake -S local -B local/build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -Drexglue_DIR="$rexglue_sdk/lib/cmake/rexglue"
cmake --build local/build-mac --parallel 8
cp local/xenios-gpu/librexgpu-xenos-metal.dylib local/build-mac/
local/build-mac/scblacklist --app.root="$PWD/local/mac-run" --title.game_root="$iso" \
  --gpu.driver=metal --apu.mute=true --ui.fullscreen=false --hid.shared_pads=true --kernel.headless=true
```

`SCBLACKLIST_INPUT=<file>` attaches a scripted gamepad that plays the commands written to that file ([input_script.cpp](mac-app/input_script.cpp)). Disc 2 has to lie next to Disc 1 as `Splinter Cell Blacklist Disc 2.iso`.

## Install and run

Sign the libraries in `local/build-ios/scblacklist.app/Frameworks` first. Embed a development profile for `org.scblacklistrecomp.ios` and sign the app with matching entitlements. Install the signed app on the provisioned device. Use Finder file sharing to put both discs in the app's Documents folder, with exactly these names:

| File | Contents |
| --- | --- |
| `Splinter Cell Blacklist.iso` | Disc 1 |
| `Splinter Cell Blacklist Disc 2.iso` | Disc 2 |

The two images take 17.5 GB. Disc 2 also holds the optional HD Texture Pack. To use it, copy it off the disc and put the resulting 3.0 GB file in the same folder without renaming it:

```sh
python3 tools/extract_hd_pack.py '/path/to/Splinter Cell Blacklist Disc 2.iso' local/hd
```

The game checks the pack after the title screen ("Validating DLC"). That check reads the package's hash tables. With an uncached file on a slow external drive, these reads took about a minute on the Mac.

## Controls, HUD and settings

Use a gamepad or the touch controls. Press Start at the title. With a saved game, the game offers to resume at the last checkpoint or to return to the Paladin. The overlay includes a movable control layout, Fit and Fill modes, frame rate, memory and thermal status.

In Settings, **Background shader compilation** takes effect after fully closing and reopening the game. It defaults to off. Turning it on can reduce pauses when new effects appear, but some draws still have to wait and effects can briefly look wrong. Both modes prebuild recorded pipelines at launch.

## Performance

One window is 300 frames. The game runs at 30 FPS and shows its films at 60.

| Device | Session | Result |
| --- | --- | --- |
| iPhone Duo | First launch, 7 minutes, opening of a new game, thermal state 1 | 19 gameplay windows: mean 29.3 FPS, 13 at 29.9 or above, lowest 24.9, longest frame 114 ms, GPU 31–88% busy |
| Apple Silicon Mac | 7 minutes, eight missions opened in a row | 32 of 44 windows at the cap with the GPU 13–25% busy. The others hold the start, level loads and, once, new shaders |

Four of the six slower windows on the phone built pipelines that had not been recorded yet. Films ran at 60.0 FPS. The app used at most 2.1 GB there and had 1.3 GB left.

The first launch on the phone built 7,234 recorded pipelines in 59.8 s.

## Technical notes

The [manifest](scblacklist_manifest.toml) maps the register save and restore routines (`setjmp` at `0x834B1340`, `longjmp` at `0x834B1020`) and the five fiber routines of the system library, gives the main menu's jump table and translates `vexptefp` exactly. [game_fixes.cpp](game_fixes.cpp) holds the hooks into the game's code.

### The main menu's jump table

The function that handles menu events, `sub_8341AA70`, jumps through a table of halfword offsets that count in units of four bytes. The translator read it as another kind of table and produced 512 wrong targets for its 163 entries, and the game crashed at the title's first menu event. The manifest now names the table at `0x8341AAD4` with its register and its labels. A check of all 476 jump tables in the executable against their data found no other wrong one.

### Two discs

When a mission is on the other disc, the game calls `XamSwapDisc` and waits for an event that the console sends once the disc is in the drive. The runtime's version never sends it. The hook on the game's wrapper, `sub_83C28B20`, mounts the other image as a second device, points `game:` and `d:` at the requested disc and signals the event. The first disc stays mounted, so files still open on it keep working. Both directions were tested, also with a swap slowed down to six seconds: the game shows "Please insert Disc" for that time and then goes on by itself.

### Waiting for the GPU

Two loops ask the GPU for an answer again and again. The Direct3D library checks fences with `sub_8253F8E8`. The renderer's worker thread reads an occlusion query's result in `sub_832A4348` and, in some scenes, used 99% of a core doing so. Both now yield first and then sleep between checks (0.1 ms and 0.05 ms). In one such scene the worker thread went from 99% to 16–18% of a core, still at 30.0 FPS.

### Thread names

The game starts a thread and names it at once from outside. In the runtime the new thread stores its own first name at the same time, and when the two met, a string was freed twice and the app aborted. That happened once in about 50 starts on the Mac. A name that arrives before the thread has started is now dropped. Names only serve debuggers.

### HD Texture Pack

[install_content.h](install_content.h) registers the package where it lies, without unpacking it, at every start.

### Shader compilation

The app merges bundled recordings into its cache and displays **Preparing shaders** while Metal builds stored pipelines. A previously unseen shader can pause the game on first use. On macOS the store is under `~/Library/Caches/rexgpu-xenos-metal/shaders/shareable/`. Use [the merge tool](tools/merge_shader_store.py) with only this title's recordings. Keep the files private because they contain game code.

### Leaving the app

On iOS the app asks the Metal driver to finish its work and stop (`RexMetalSetPaused`) when it loses the foreground, and resumes it on return. On the Mac the scripted gamepad makes the same call: pauses of 5 s, 0.2 s, 0.1 s and 30 s each reported the GPU idle, and the game went on afterwards.

### Runtime patches

| Patch | Purpose |
| --- | --- |
| [0001](runtime-patches/0001-darwin-vm-region.patch) | Memory region queries on Darwin |
| [0002](runtime-patches/0002-ios-runtime-build.patch) | Build the runtime libraries for iPhoneOS |
| [0003](runtime-patches/0003-ios-metal-presentation.patch) | Present through the UIKit window's Metal layer |
| [0004](runtime-patches/0004-ios-guest-memory.patch) | Guest memory backing on iOS |
| [0005](runtime-patches/0005-stream-large-disc-images.patch) | Read large disc images in chunks when a whole-file mapping fails |
| [0006](runtime-patches/0006-ios-gpu-timing.patch) | GPU timing for the HUD |
| [0007](runtime-patches/0007-sdl-display-pixel-density.patch) | Selectable output pixel density |
| [0008](runtime-patches/0008-integer-resolve-destinations.patch) | Correct integer-format render-target copies |
| [0009](runtime-patches/0009-readback-size-limit.patch) | `gpu.xenos.readback_resolve_max_kb` |
| [0010](runtime-patches/0010-idle-yield-sleep.patch) | Idle workers sleep instead of spinning |
| [0011](runtime-patches/0011-guest-memory-uploads-at-submission-start.patch) | `gpu.vulkan.upload_guest_memory_at_submission_start` |
| [0012](runtime-patches/0012-pause-gpu-while-inactive.patch) | Stop GPU work while the app is not active |
| [0013](runtime-patches/0013-resolve-to-texture.patch) | `gpu.xenos.resolve_to_texture` |
| [0014](runtime-patches/0014-no-placeholder-pipelines.patch) | No render-thread stalls for shader compilation |
| [0015](runtime-patches/0015-reset-gpu-ring-on-initialization.patch) | Reset both GPU ring positions when a ring is initialized again |
| [0016](runtime-patches/0016-memexport-readback-changed-words.patch) | Copy back only the words a shader export changed |
| [0017](runtime-patches/0017-stream-large-packages.patch) | Read large STFS packages in chunks when a whole-file mapping fails |

Patches 0008, 0009 and 0011–0016 apply to the Vulkan fallback. On Metal, the app calls `RexMetalSetPaused` when it loses foreground access.

## Repository layout

| Path | Contents |
| --- | --- |
| `ios-app/`, `ios-cpu/` | UIKit host, controls, audio and CPU build |
| `mac-app/` | Windowed test host and scripted SDL gamepad |
| `metal-driver/` | Renderer adapter, patches and build scripts |
| `tools/`, `templates/` | Disc verification, shader merging and registration template |
| `local/` | Ignored private build files |

## License

The runtime patches and registration template retain the [ReXGlue license](third-party/ReXGlue-LICENSE). The driver headers mirror XeniOS and Xenia interfaces and retain their [license notice](third-party/XeniOS-LICENSE). The game and its assets belong to their respective owners.
