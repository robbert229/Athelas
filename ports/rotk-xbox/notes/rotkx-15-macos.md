# ROTK Xbox port, 15: the macOS app (2026-11-29)

M3-D (`notes/mac-linux-plan.md`, M3): the build, the `.app`, the app layer, the release and the docs for Apple
Silicon. Kernel (M3-A), ARM64 (M3-B) and Vulkan on Metal (M3-C) are the other streams'.

## What there is

- **Build.** `CMakePresets.json`: `macos-arm64` (Release) and `macos-debug`, on a Darwin host, `arm64`, macOS 13 at
  least. `build.sh` picks `macos-arm64` on a Mac and wants the Xcode command line tools (their clang and linker),
  cmake, ninja and Python 3. The tools (`xbe_recomp`, `xbe_symbols`) build and run on the Mac itself.
- **`XbeRecomp.cmake` on Apple.** SDL3's frameworks (Cocoa, IOKit, GameController, CoreHaptics, AudioToolbox,
  CoreAudio, Metal, QuartzCore, Carbon, ForceFeedback, CoreVideo, CoreFoundation, UniformTypeIdentifiers; the camera
  is off, so no AVFoundation or CoreMedia), Apple's own linker instead of `-fuse-ld=lld`, no `-march`. Each image is an
  `.app` (`xbe_mac_bundle`): `sdk/cmake/Info.plist.in` (bundle id `athelas.rotkxbox`, the port's version,
  `LSMinimumSystemVersion` from the deployment target, `NSHighResolutionCapable`, `GCSupportsControllerUserInteraction`
  with the extended gamepad profile, the action games category; no microphone or camera keys), its icon packed from
  Athelas' 256 and 1024 pixel PNGs by `sdk/cmake/make_icns.py` (no `iconutil`, so Linux and CI make it too), and
  `LICENSE.txt`, `THIRD_PARTY.txt` and ROTK's `lang/` in `Contents/Resources`.
- **Data and game** (`sdk/runtime/app/bundle_sdl.cpp`, decision 1). A `.app`'s executable must be the game itself (a
  start script would break the signature), so the exe applies `linux/rotkxbox.sh`'s rules itself, with the same names:
  `~/Library/Application Support/Athelas/rotk-xbox` (`ROTKXBOX_DATA` to move it, `portable.txt` beside the `.app` to
  keep it there); the game from `--game`, `ROTKXBOX_GAME`, `assets` or an `.iso` beside the `.app`, the player's
  remembered choice (`game.txt` in the data folder), then an `assets` folder above the `.app` (a build tree's). With
  none, a message box says where to put it, with Choose Folder... and Choose Disc Image... (SDL's file dialogs); a
  choice that holds the xbe or an `.iso` is remembered and the exe starts again with it. Outside an `.app` nothing
  changes. `ResourceDir()` (new in `app.h`) is where `lang/`, `subtitles/` and the splash are read: a `.app`'s
  `Contents/Resources`, else beside the exe as before.
- **App Translocation.** A downloaded `.app` opened from the folder it was unzipped in runs from a random read-only
  copy until Finder moves it, so "beside the `.app`" would be empty. `Beside()` asks Security.framework's
  `SecTranslocateCreateOriginalPathForURL` (looked up at run time) for the original's folder; the log's `OS:` line says
  `(translocated)`.
- **Window** (`main_sdl.cpp`):
  - Retina: the window was already `SDL_WINDOW_HIGH_PIXEL_DENSITY`, the swapchain at `SDL_GetWindowSizeInPixels`, and
    the in-game menu drawn in pixels with the mouse scaled to them, its font sized by the picture's height
    (`UiScale`). On a 2x screen that is the same size as at point size, and sharp; kept as on the other systems.
  - Fullscreen: **macOS Spaces** (`SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES`, SDL's default, set so it stays). Borderless
    and desktop-mode fullscreen become a Space of their own: the green button, the Window menu, Mission Control and
    the swipe between Spaces work, the menu bar shows at the top edge, and on a notched MacBook the picture sits below
    the notch instead of under it. Borderless without Spaces would cover the notch and fight the system's own
    fullscreen gestures. A fullscreen mode at another size is SDL's Space-less exclusive kind on its own.
  - Cmd+F toggles windowed and the fullscreen mode it left, and saves it; the green button and SDL's Window menu item
    (Ctrl+Cmd+F) do the same through `SDL_EVENT_WINDOW_ENTER/LEAVE_FULLSCREEN`, so the setting follows the window.
  - Cmd+Q is SDL's application menu (it gives a minimal one: About, Hide, Quit, Window), which sends
    `SDL_EVENT_QUIT`: the same `WM_CLOSE` path as the close button, so the exit is the usual clean one.
  - Other Cmd keys reach the game as the Windows key does on Windows.
  - Without `/proc`: the exe's path from `_NSGetExecutablePath`, argv for the smoke test from `_NSGetArgv`. The frame
    cap sleeps with `mach_wait_until` (no `clock_nanosleep`). The SIGINT/SIGTERM thread is woken through a pipe:
    `sem_init` fails on macOS, which left the game with no clean signal exit there.
- **System info** (`system_info_posix.cpp`): `OS: macOS 15.3 (24D60, Darwin 24.3.0), from a .app`, the CPU's brand
  and its performance and efficiency cores, RAM from `hw.memsize`, the GPU's model and cores from the I/O Registry
  (IOAccelerator), "started over SSH" in the session line. `[system] one_core` has no affinity to set on macOS.
- **Discord**: macOS's Discord puts `discord-ipc-N` in `$TMPDIR`, which was already searched; the socket is now
  close-on-exec there too.
- **Release** (`release_mac.sh`): builds `macos-arm64`, copies the `.app`, puts the Vulkan loader
  (`libvulkan.1.dylib`) and each driver's dylib in `Contents/Frameworks` and their ICD JSON in
  `Contents/Resources/vulkan/icd.d` (where the loader looks inside a bundle, `library_path` rewritten to
  `../../../Frameworks/...`), from `VULKAN_DIR` laid out as the LunarG SDK's `macOS` folder (`VULKAN_ICDS` picks
  drivers). `dsymutil` then `strip -S`; ad-hoc signing (`codesign -s -`, dylibs first) or `SIGN_IDENTITY` with the
  hardened runtime and a timestamp (decision 4 is the user's: notarisation would also need `xcrun notarytool`); a
  check that no game file went in; `ROTKXbox-<version>-macos-arm64.zip` (a folder with the `.app` and
  `mac/README.txt`), a `.dmg` of the same when `hdiutil` works, `.sha256` files and the `.dSYM` zipped.
- **CI**: `build.yml`'s `macos` job on `macos-14`: `xbe_smoke` and `xbe_port_check` built for macOS 13, started
  (no Vulkan run: the runner has no driver), the icon and `Info.plist.in` checked. Actions isn't on for the fork.
- **Docs**: the port README's macOS sections (playing, Gatekeeper's Open Anyway, files, building), `dist-files`'
  native Mac section, `mac/README.txt` for the download.

## Checked on Linux

- `./build.sh linux-release`: built; the game in headless gamescope on the RTX 3080 Ti started borderless 1280x800,
  played the Helm's Deep film at its 30 fps cap and ended `Exit (0)` on SIGTERM.
- The `.app` code exercised on Linux: the Linux exe copied into `Test/ROTKXbox.app/Contents/MacOS` with `lang/` in
  `Resources`, a home of its own, Xvfb and llvmpipe:
  - game in `Test/assets`: settings, `logs`, `saves`, `shadercache` and `Screenshots` in `Library/Application
    Support/Athelas/rotk-xbox`, the game found beside the `.app`, the film played, `Exit (0)`;
  - no game, `--no-dialogs`: `Game: none beside ROTKXbox.app (in .../Test), and none chosen before`, `Exit (2)`;
  - `game.txt` in the data folder naming the game: found there, played, `Exit (0)`;
  - `portable.txt` beside the `.app`: `settings.toml` and `logs` beside it; with no game there it waited at the
    message box.
- `xbe_smoke` and `xbe_port_check` (exit 2, no game) build and run; `wincheck.sh` on every `app/*.cpp` and
  `rotk_lang.cpp`, and `wincross.sh` (the Windows link), pass.
- The headless harness doesn't link on `integration/m3`: SDL's audio calls (`audio/sdl_audio.cpp`) and the prompt
  pictures' functions (`app/prompt_style.cpp`) are missing from its source list. None of the missing symbols is this
  work's (`ResourceDir` has its stand-in in `app_headless.cpp`).

## Mac checklist

On the M1-class Mac (macOS 13 or newer), with `~/athelas-m3/shared/README.txt`'s toolchain:

1. `./build.sh` (macos-arm64): builds; `lipo -archs` says `arm64`; `otool -l` shows `minos 13.0`; no linker warning
   about the frameworks or the weak functions (M3-A's check).
2. `open out/build/macos-arm64/ROTKXbox.app`: the icon in the Dock, "ROTK Xbox" in the menu bar; the log in
   `~/Library/Application Support/Athelas/rotk-xbox/logs/rotkx.log` says `OS: macOS ..., from a .app`, the CPU with
   its core kinds, the GPU from the I/O Registry, and `Game: default.xbe in .../assets` (a build tree's).
3. Windowed 1280x720 on a Retina screen: `display: windowed ... 2560x1440 pixels` (the picture at pixel size), the
   in-game menu (F10) sharp and the mouse on it where the pointer is.
4. Cmd+F: fullscreen as its own Space, the picture fills the screen (below the notch on a MacBook); Cmd+F again:
   back to the window; the green button and Window > Enter Full Screen the same; `settings.toml`'s `mode` follows.
5. Cmd+Q in the menus and in Helm's Deep: the log ends `Exit (0)`; the window's close button the same.
6. Sound plays (`audio: SDL coreaudio, ...`); a pad (Xbox or DualSense over Bluetooth) is found
   (`input: controller 1 plugged in`) and plays; the keyboard plays.
7. The film, Helm's Deep, level 1: an fps figure from the log's `fps:` lines at 60.
8. `VULKAN_DIR=... ./release_mac.sh`: the `.zip` (and `.dmg`), `codesign --verify --deep --strict` passes, `spctl -a
   -vv` says rejected (no Developer ID, as expected).
9. The `.zip` downloaded (quarantined: `xattr -w com.apple.quarantine ...` on a copy), unzipped, the game beside the
   `.app`: blocked at first, Open Anyway works, and the game is found beside the translocated `.app` (`OS: ...
   (translocated)`).
10. No game beside it: the message box; Choose Folder... picks the assets folder, the game starts, and the next start
    finds it again without asking.

## Mac pending

The Mac (192.168.2.4) didn't answer at all during M3-D's first session (no ping, no SSH), so nothing above has been
compiled or run on macOS yet: the shared Mac setup (`~/athelas-m3/shared/README.txt`, the toolchain, the game files),
the checklist, the CI steps by hand and the exit test are still to do.
