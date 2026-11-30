# ROTK Xbox port, 16: the kernel on macOS (2026-11-29)

M3-A (`notes/mac-linux-plan.md`, M3): guest memory, threads, the relaunch, the crash log and the weak-symbol check
for Apple Silicon, each tried on the Linux PC first. The Mac was unreachable throughout, so the checks there are
still to do (the end of this note).

## Guest memory (`kernel/memory.cpp`)

- **RAM.** Linux keeps its memfd. macOS has none: the 80 MB of physical memory is a POSIX shared memory object
  (`shm_open` of `/athelas-ram-<pid>-<n>`, unlinked at once, `ftruncate`), mapped at `0x80000000` and `0xF0000000`
  as on Linux. `shm_open` rather than `mach_vm_remap`, because the same code then runs on Linux: `XBE_RAM_SHM=1` takes
  it there. The fd is closed once both views are mapped.
- **Base.** The 4 GB guest space tries fixed hints in turn, as Windows does, and logs where it landed (in every log:
  `memory: guest space at 0x..., RAM through shm_open, 16 KB host pages`). Linux: `0x100000000`, `0x200000000`,
  `0x300000000`, then anywhere. macOS: `0x2000000000` (128 GB), `0x4000000000`, `0x8000000000`, then anywhere, as
  arm64 macOS's `__PAGEZERO` covers the low 4 GB and the program, its stacks and the shared cache (from
  `0x180000000`) sit just above it.
- **Host pages.** The guest commits in 4 KB pages; `mprotect` wants host pages (16 KB on Apple Silicon and Asahi).
  The host page comes from `sysconf(_SC_PAGESIZE)`, and `XBE_HOST_PAGE=16384` simulates a bigger one on a 4 KB PC.
  A commit opens whole host pages; a host page stays open until all its guest pages are decommitted; a guest page
  newly committed in a host page that was already open is zeroed, as a fresh page would be. The commit map stays per
  4 KB page, so `MmIsAddressValid` and `NtQueryVirtualMemory` answer as before. With 4 KB pages none of this runs, and
  Linux does what it did.
- **Decommit on macOS** maps fresh anonymous pages over the range: Darwin's `MADV_DONTNEED` keeps the contents, and a
  recommitted page must read zero.
- **Logged, not failed:** a commit that leaves guest pages of a host page uncommitted but open; a decommit that keeps
  a host page open for a neighbour; a protection change (`NtProtectVirtualMemory`, `MmSetAddressProtect`; the kernel
  keeps every page read write anyway) that doesn't fill its host pages. The first of each kind is logged;
  `XBE_MEM_TRACE=1` logs them all.

**What ROTK does with 16 KB pages** (headless harness, `XBE_HOST_PAGE=16384 XBE_MEM_TRACE=1`, a first start through
the Helm's Deep film, a fight, Exit To Menu, the main menu): 369 changes that don't fill their host pages, none of
them a problem.

| Kind | Count | Where |
| --- | --- | --- |
| commit leaves part of a host page open | 360 | the system pool (`ExAllocatePool`, `MmAllocateSystemMemory`, the thread blocks): 349 of one page, 7 of two, 3 of `0x5E000`, 1 of three |
| commit leaves part of a host page open | 7 | `NtAllocateVirtualMemory` at boot, `0x00200000` to `0x009B0000`: one of `0x1000`, five of `0x11000`, one of `0xA1000` |
| protection change ignored | 2 | `MmSetAddressProtect` on the Helm's Deep film's buffer (`0x835C5500+0x2FD000`), contiguous physical memory, which is always mapped |
| decommit keeps a shared host page | 0 | |

So ROTK never relies on a fault in a 4 KB page beside a committed one: the only effect of 16 KB pages is that a few
uncommitted guest pages are readable.

## Threads (`kernel/threads.cpp`)

- Names: on macOS `pthread_setname_np(name)` names the calling thread only, which is what every caller does
  (`NameHostThread` runs on the new thread).
- Affinity is a no-op on macOS (no `cpu_set_t`); the mask from the settings is logged once as ignored.
- The game's threads (`Spawn`: every guest thread and host thread running guest code) are created at QoS user
  interactive (`pthread_attr_set_qos_class_np`), so they stay off the efficiency cores. The mixer's feeding thread
  (`audio/sdl_audio.cpp`) sets it on itself; SDL's own device thread is Core Audio's real-time one. The Vulkan
  renderer has no thread of its own (it draws on the title's).
- The 64 MB stack (`pthread_attr_setstacksize`) is a multiple of the 16 KB page; a refusal is logged.

## Other POSIX calls

- `kernel::ExePath()`: `/proc/self/exe` on Linux, `_NSGetExecutablePath` (symbolic links resolved) on macOS. The
  relaunch (`boot.cpp`) uses it and takes its arguments from `_NSGetArgv` on macOS instead of `/proc/self/cmdline`;
  the co-op build hash (`netplay.cpp`) reads the exe through it on macOS.
- `app/crash_posix.cpp`: `<sys/ucontext.h>` and `uc_mcontext->__ss.__pc` on macOS (`__rip` on an Intel Mac). On
  arm64, Linux and macOS, the first line gives the link register after the pc (`, lr 0x... (exe+0x...)`): the caller
  of a leaf function that faulted. The host stack line says `atos -o <exe> -l <load address> <address>` for macOS.
- Sockets (`harness/compat/winsock2.h`, used by `xnet.cpp` and `netplay.cpp` off Windows): macOS has no
  `SOCK_CLOEXEC`, `accept4` or `MSG_NOSIGNAL`. There, every socket made through it gets `FD_CLOEXEC` when asked and
  `SO_NOSIGPIPE` always.
- Nothing else in `kernel/`, `cpu/`, `core/` or `xdk/` is Linux-only: no `eventfd`, `epoll`, `prctl`, `sched_*` or
  Linux clock ids; `memfd_create` and `/proc` are the ones above.

## Weak functions and Apple's linker

`sdk/smoke/weak_link/weak_link.sh` links a weak function (`X86_WEAK_FUNC`), a strong override calling the original
through `__imp__`, and a caller in the weak function's own file, four ways (objects only, the recompiled code in a
static library, the override in one, both), runs each and exits 0 when every call went to the override.

- lld and GNU ld on Linux: all four pass.
- `ld64.lld` (Mach-O, arm64, object-level as there is no SDK on the PC): in all four the override is the one
  `_sub_00011000` (`external`, not `weak external`), and the `bl` in the recompiled file's caller goes to it.
- Apple's `ld`: still to run (below).

In the Mach-O output every recompiled function the override doesn't replace stays a `weak external` symbol of the
executable. If dyld's weak binding makes a slow start of the real game (tens of thousands of weak definitions),
hidden visibility on the recompiled functions keeps them out of the export trie without changing which one wins.

## Linux runs

On integration/m3 (with M3-D's macOS work), `./build.sh linux-release`, the game on llvmpipe in an Xvfb of its own,
640x480 windowed: a first start, the film skipped (`skip_all_videos`), Helm's Deep, a fight, the pause menu, Exit To
Menu, yes, the main menu, then SIGTERM (`Exit (0)`):

| Run | Log | Result |
| --- | --- | --- |
| normal | `guest space at 0x100000000, RAM through memfd_create, 4 KB host pages` | Helm's Deep, the main menu, exit 0 |
| `XBE_RAM_SHM=1` | `guest space at 0x100000000, RAM through shm_open, 4 KB host pages` | the same; nothing left in `/dev/shm` |
| `XBE_HOST_PAGE=16384` | `guest space at 0x100000000, RAM through memfd_create, 16 KB host pages` | the same |

The headless harness (`sdk/harness/`) took the same three through the film, Helm's Deep and Exit To Menu to the main
menu. The Windows syntax check (`wincheck.sh`) passes on every changed runtime file; `crash_posix.cpp`,
`memory.cpp`, `threads.cpp` and `boot.cpp` also compile for aarch64 Linux.

## Still to do on the Mac

With the game built there (`./build.sh` picks `macos-arm64`):

1. `LD= sdk/smoke/weak_link/weak_link.sh`: Apple's `ld`, all four links `ok`. Then `otool -hv` on the game: if the
   flags show `WEAK_DEFINES BINDS_TO_WEAK`, time the start to the first log line.
2. The log's first lines: `guest space at 0x2000000000, RAM through shm_open, 16 KB host pages`, and the game to
   Helm's Deep and the main menu as above, with `XBE_MEM_TRACE=1` once (the counts should match the table).
3. `sample <pid> 1` while in Helm's Deep: the threads are named `guest <id>` and by the host threads' names;
   `taskpolicy -G` or `powermetrics` (needs sudo: ask the user) for the QoS, or Activity Monitor's CPU history to
   see the game on the performance cores.
4. A crash log (`kill -SEGV <pid>`): the first line has `host pc` and `lr`. The relaunch only runs for a title that
   reboots into another recompiled image (`HalReturnToFirmware` after `XLaunchNewImage`); ROTK never does, so it
   waits for a port that does.
