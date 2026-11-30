# ROTK Xbox port, 18: ARM64, floating point and lockstep across architectures (2026-11-29)

M3-B (`notes/mac-linux-plan.md`, M3): ROTK built for 64-bit ARM Linux on the x86-64 PC and run under QEMU, fused
multiply-add turned off, and an x86-64 and an ARM64 build checked against each other in lockstep, by replay and in
online co-op. The Mac was unreachable throughout, so the same checks there are still to do (the end of this note).

## The aarch64 build

- **Toolchain:** `sdk/cmake/linux-aarch64.cmake`, clang and lld for `aarch64-linux-gnu` against an aarch64 root file
  system named by `XBE_AARCH64_SYSROOT`. The port's preset `linux-aarch64` uses it, with `linux-release`'s
  `xbe_recomp` (`XBE_HOST_TOOLS`) and its generated code, as `release-arm64` does on Windows. `-march=armv8-a`, so
  it runs on a Raspberry Pi 4 as well as Apple Silicon.
- **Root file system:** Fedora 44's, from dnf on the PC:
  `sudo dnf --installroot=<dir> --forcearch=aarch64 --releasever=44 --use-host-config --setopt=install_weak_deps=False install glibc-devel libstdc++-devel gcc-c++ libX11-devel libXext-devel libXrandr-devel libXcursor-devel libXi-devel libXfixes-devel libXScrnSaver-devel libXtst-devel wayland-devel libxkbcommon-devel libdecor-devel pipewire-devel pulseaudio-libs-devel alsa-lib-devel libudev-devel dbus-devel mesa-vulkan-drivers vulkan-loader`
  (165 packages; the last two give lavapipe and the Vulkan loader for QEMU runs).
- **Build:** `XBE_AARCH64_SYSROOT=<dir> cmake --preset linux-aarch64 && cmake --build out/build/linux-aarch64`, after
  `./build.sh linux-release`. 1 min 41 s from nothing on 16 threads, the dependencies included. SDL found X11,
  PipeWire, PulseAudio and ALSA in the root; not Wayland, whose `wayland-scanner` must run on the build machine.
- **No code change was needed.** The runtime was ARM-clean already: `render_thread.cpp`'s SSE compare is behind
  `__SSE4_1__`, `lockstep.cpp` and `threads.cpp` guard their MXCSR use, `crash_posix.cpp` and `system_info_posix.cpp`
  know `__aarch64__`, and the x87 and SSE emulation is plain C++.
- **The headless harness** cross-builds with `CXX='clang++ --target=aarch64-linux-gnu --sysroot=<dir> -fuse-ld=lld'
  ARCH='-march=armv8-a -DXBE_LOCKSTEP=1'` (`sdk/harness/README.md`). It hadn't linked since M1 and M2 (SDL's audio
  output and the button pictures); fixed. Lockstep needs `-DXBE_LOCKSTEP=1` in the harness too: without the
  safepoints a polling thread never passes the turn, and the run stops at boot.

### Running it under QEMU

`qemu-aarch64-static` is registered with binfmt_misc, so the aarch64 programs start as they are, with
`QEMU_LD_PREFIX=<dir>`.

- **The game** in an Xvfb of its own, on the root's lavapipe (`VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.aarch64.json`;
  QEMU finds the path inside the prefix): it logs `Build: ARM64`, `vulkan: llvmpipe (LLVM 22.1.8, 128 bits)`, SDL on
  x11, and plays the HELMFMV1 film correctly drawn, at 1.5 fps (the game and the Vulkan driver both emulated).
  Under QEMU, SDL didn't see the virtual pad (`vpad.py`). At 640x480 and `render_percent = "50"` it runs at 7 fps.
- **The harness** (null renderer) is far quicker: in lockstep, the film at its full pace and Helm's Deep at 4 to 6
  frames a second, against 60 natively. A replay of 14,000 reads (4 min of the game) took 18 minutes.

## Floating-point contraction

Clang fuses `a * b + c` into one fused multiply-add (one rounding) whenever the target has one: always on ARM64,
never on x86-64-v2. Nothing set `-ffp-contract` before.

- **What fused in the ARM64 build (before):** 1575 fused instructions in 24 of the game's 150 objects. **None in the
  recompiled code:** each x86 instruction is a statement of its own, and clang's default (`on`) fuses only within an
  expression. The host files were another matter: Dear ImGui (775), `rotk_menu_art.cpp` (124), `menu_look.cpp`
  (110), `gpu/common.cpp` (107), `prompt_style.cpp` (98), `gpu/vertex.cpp` (88), `overlay.cpp` (77),
  `audio/reverb.cpp` (75), `xdk/dsound.cpp` (22), `rotk_fonts.cpp` (17), `rotk_eowyn_build.cpp` (5) and others. Most
  draw or play sound, but `rotk_eowyn_build.cpp` builds the files the game then reads (Éowyn in Faramir's place: a
  nearest-point search and an ellipse mask in doubles), so it reaches the game's memory.
- **Now:** `XbeRecomp.cmake` builds every target holding the runtime with `-ffp-contract=off` off Windows, and
  `harness/build.sh` likewise. **The ARM64 game has no fused instruction left** (0 of 150 objects). musl's maths
  (`third_party/musl_math/prelude.h`) already had `#pragma clang fp contract(off)`.
- **x86-64 is unchanged in its results.** The x86-64 Linux objects before and after: 130 of 149 byte-identical, all
  33 recompiled partitions among them. The 19 that differ are the files above: clang chooses other instructions
  (`mulps` for two `mulss`, another order) once it no longer sees fusable `fmuladd`s, with no fused instruction either
  way, since x86-64-v2 has none. The game, built with it, plays the film, Helm's Deep and the pause menu (llvmpipe,
  Xvfb).
- **The float state:** `ResetFloatState`, which puts MXCSR back to `0x1F80` on x86 whenever a lockstep participant
  takes the turn and after each present, now does the same on ARM64 off Windows with FPCR: round to nearest, no flush
  to zero (FZ, FZ16), no default NaN (DN).

### Windows (proposed, not changed)

The Windows ARM64 builds (`release-arm64`, `mingw-arm64`) contract today, with the same 24 host files fused. The flag
can't be added to every Windows build: on x86-64 it doesn't leave the code identical (19 files' instructions change,
as above), even though the results are. Proposal: add `-ffp-contract=off` to the two ARM64 presets' `CMAKE_C_FLAGS`
and `CMAKE_CXX_FLAGS` only. The x86-64 Windows builds stay byte for byte as they are, and a Windows on ARM player then
computes what everyone else does (the Éowyn option at least differs today).

## Lockstep: x86-64 against ARM64

Three checks, the x86-64 harness against the aarch64 harness under QEMU, both from this branch, both with
`XBE_LOCKSTEP=1`:

1. **Replay.** The x86-64 harness recorded a run with a pad script (`XBE_PAD_RECORD`): the logos, title, main menu,
   New Game, difficulty, the HELMFMV1 film (not skippable on a first start), then Helm's Deep with a move or attack
   every 45 frames. The replay file holds the controller and the game's memory hash every 60 reads (one second). The
   aarch64 harness replayed it (`XBE_PAD_REPLAY`), which logs `the game went its own way by read N` at the first
   second that differs.
2. **Every page, every step.** Both runs also wrote `ROTK_MEMHASH`: one hash for every 4 KB page of the 64 MB at
   every game step, compared step by step.
3. **Online co-op.** The x86-64 harness hosting (`XBE_NETPLAY=host:47311`, the pad script) and the aarch64 harness
   joining over 127.0.0.1 (`XBE_NETPLAY=join:127.0.0.1:47311`), with `XBE_NETPLAY_ANY_BUILD=1` (the exes differ). They
   exchange inputs every frame and compare memory hashes every second (`netplay: in step at frame N`, or `OUT OF STEP`).

| Check | Flags | Length | Result |
| --- | --- | --- | --- |
| x86-64 replays its own recording | | 10,185 reads, 170 checks | all match |
| x86-64 replay with `ROTK_DAMAGE=99` (negative control) | | | `went its own way by read 239` |
| aarch64 replays the x86-64 recording | before: contraction on | 10,185 reads, 170 checks (film, 2 min of fighting) | all match |
| aarch64 replays the x86-64 recording | `-ffp-contract=off` | 13,980 reads, 233 checks (film, 4 min of fighting) | all match |
| The same again on the final tree (M3-A's kernel work included), a new recording | `-ffp-contract=off` | 15,045 reads, 251 checks | all match |
| `ROTK_MEMHASH` in the 13,980-read runs | `-ffp-contract=off` | 12,000 steps, 196,608,000 page hashes | all equal |
| Online co-op, x86-64 harness hosts, aarch64 harness joins | `-ffp-contract=off` | 51,360 frames, 40 min (the film, 7 min of fighting, then standing) | in step: a hash compared every second, never `OUT OF STEP` |
| Online co-op, x86-64 game hosts, aarch64 game joins (llvmpipe and lavapipe) | `-ffp-contract=off` | 7,257 frames in 30 min, all in the film: the aarch64 game ran at 0.8 to 10 fps, and a time limit stopped it before Helm's Deep | in step: never `OUT OF STEP` (about 120 checks) |
| Control: a harness against a game, both x86-64 | | | `OUT OF STEP at frame 59` |

A harness and a game never stay in step, even on one architecture (the last row): the harness is a test build
(`XBE_HEADLESS`, the button pictures stood in), and the game's memory differs from the first second. Pair like with
like (two x86-64 games together stayed in step, as did the harnesses). That is also why the Windows x86-64 build under Wine, which is a game, couldn't be checked against the aarch64
harness (`OUT OF STEP at frame 59` too).

So an x86-64 and an ARM64 Linux build compute the same game, bit for bit, through the film and into Helm's Deep, and
did so even before the flag: the generated code has nothing to fuse, and the fused host code didn't reach these
scenes. Why the rest agrees: the x87 is emulated in doubles with every rounding, comparison and conversion written
out (`cpu/x86_ops.h`: out-of-range conversions give the integer indefinite value by test, not by C++'s undefined
cast); `rcpps` and `rsqrtps` are exact divisions; the transcendentals are musl's in lockstep (`cpu/det_math.cpp`,
contraction off); GPU read-backs are skipped in lockstep; and the float state is reset on both.

**What could still part them:** NaNs. An invalid operation (`0 * inf`, `inf - inf`) gives x86's negative default NaN
(`0xFFC00000`) but ARM's positive one (`0x7FC00000`), and which of two NaN operands is kept depends on the operand
order clang picks. If the game ever stores such a NaN, the two would differ in its sign or payload. None did in
these runs (the page hashes would show it). The mixed-architecture check of a whole playthrough, and the Mac, are
the next steps.

## The mixed-architecture co-op rule

Today player 1 lets in only the same exe file (`ExeHash`, the FNV of the program's own file): an x86-64 and an ARM64
player can't join each other, nor Linux and Windows, nor two versions. This note doesn't change that.

What the tests show: the architecture itself doesn't part the games, when both builds use `-ffp-contract=off`. So a
build identity both exes share (the open M2 question) could let them in. It would have to name everything that
decides the game's bits:

- the game (the xbe's SHA-1, `kImageSha1`) and the recompiled code (a hash of the generated sources, or the
  recompiler's version and config);
- the runtime and the port's host code (the Athelas version, with a dirty-tree flag for builds of a checkout);
- the lockstep protocol's version (inputs, hashes, the settings exchange);
- the floating-point model: `-ffp-contract=off` and musl's maths. A build without it (the Windows ARM64 builds today)
  must carry another model and be refused;
- the architecture, until a mixed run passes on the Mac and on Windows on ARM: x86-64 and arm64 kept apart by
  default, and let in together once those checks pass.

Until such an identity exists, mixed-architecture co-op stays refused, as everything but the same exe is.

## On the Mac (still to do)

The Mac (192.168.2.4) didn't answer ssh or ping during this work. To do there, with M3-D's `macos-arm64` build:

- the same replay: `XBE_LOCKSTEP=1 XBE_PAD_REPLAY=<x86-2.replay>` with the harness, or the game with the pad
  script's presses, and `ROTK_MEMHASH` against the PC's (`/var/mnt/games/athelas-m1/m3-b/runs/x86-rec2/mh/hashes.bin`);
- online co-op between the Mac and this PC over the LAN (Mac 192.168.2.x, PC 192.168.100.x, routed): UDP port 47100
  (or any) reachable both ways, and the macOS firewall's "allow incoming" for the app;
- Apple clang against Fedora's clang: the same flag, but another compiler and libm (musl's in lockstep, so libm
  shouldn't matter).
