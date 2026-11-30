#include "kernel/memory.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "core/log.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#endif

namespace mem {

static uint8_t* g_base = nullptr;
static std::recursive_mutex g_lock;
// the host's page: protection changes go in steps of it, a multiple of kPage (16 KB on Apple Silicon and some ARM64
// Linux machines). Windows commits in 4 KB pages whatever its own page.
static uint64_t g_host_page = kPage;

uint8_t* Base() { return g_base; }

// physical memory shows at 0x80000000 and again at 0xF0000000 (write combined view)
static bool InPhysical(uint32_t va) {
    return (va >= kContiguousBase && va < kContiguousBase + kMappedPhysical) ||
           (va >= kWriteCombineBase && va < kWriteCombineBase + kMappedPhysical);
}

bool Init() {
    const uint64_t size = 1ull << 32;
#ifdef _WIN32
    HANDLE ram = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, kMappedPhysical, nullptr);
    // a fixed base keeps crash dumps comparable between runs
    for (uint64_t hint : {0x100000000ull, 0x200000000ull, 0x300000000ull, 0ull}) {
        uint8_t* b = static_cast<uint8_t*>(VirtualAlloc(reinterpret_cast<void*>(hint), size, MEM_RESERVE, PAGE_NOACCESS));
        if (!b) continue;
        VirtualFree(b, 0, MEM_RELEASE);
        // reserve around the two physical windows, then map the same memory into both
        const uint64_t cuts[][2] = {{0, kContiguousBase},
                                    {kContiguousBase + kMappedPhysical, kWriteCombineBase},
                                    {kWriteCombineBase + kMappedPhysical, size}};
        bool ok = ram != nullptr;
        for (auto& c : cuts)
            ok = ok && VirtualAlloc(b + c[0], size_t(c[1] - c[0]), MEM_RESERVE, PAGE_NOACCESS) == b + c[0];
        ok = ok && MapViewOfFileEx(ram, FILE_MAP_ALL_ACCESS, 0, 0, kMappedPhysical, b + kContiguousBase) == b + kContiguousBase;
        ok = ok && MapViewOfFileEx(ram, FILE_MAP_ALL_ACCESS, 0, 0, kMappedPhysical, b + kWriteCombineBase) == b + kWriteCombineBase;
        if (ok) {
            g_base = b;
            break;
        }
        for (auto& c : cuts) VirtualFree(b + c[0], 0, MEM_RELEASE);
        UnmapViewOfFile(b + kContiguousBase);
        UnmapViewOfFile(b + kWriteCombineBase);
    }
#else
    long sys = sysconf(_SC_PAGESIZE);
    g_host_page = sys > 0 ? uint64_t(sys) : kPage;
    // tests: a bigger page than the host's own (16384 on a 4 KB PC stands in for Apple Silicon)
    if (const char* s = std::getenv("XBE_HOST_PAGE")) {
        uint64_t want = std::strtoull(s, nullptr, 0);
        if (want >= g_host_page && want <= 0x10000 && !(want & (want - 1))) g_host_page = want;
        else LOGW("memory: XBE_HOST_PAGE=%s ignored (a power of two from %llu to 65536)", s, (unsigned long long)g_host_page);
    }
    if (g_host_page % kPage) {
        LOGE("memory: a %llu byte host page isn't a multiple of 4 KB", (unsigned long long)g_host_page);
        return false;
    }
    // the RAM: a memfd on Linux; macOS has none, so a POSIX shared memory object there (unlinked at once). XBE_RAM_SHM=1
    // takes the macOS path on Linux (tests). shm_open over mach_vm_remap, as it is the same code on both.
#ifdef __APPLE__
    const bool shm = true;
#else
    const bool shm = std::getenv("XBE_RAM_SHM") && std::atoi(std::getenv("XBE_RAM_SHM"));
#endif
    int fd = -1;
    if (shm) {
        for (int i = 0; i < 8 && fd < 0; i++) {
            char name[32];  // macOS: 31 characters at most
            std::snprintf(name, sizeof(name), "/athelas-ram-%d-%d", int(getpid()), i);
            fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
            if (fd >= 0) shm_unlink(name);
        }
    }
#ifdef __linux__
    else {
        fd = memfd_create("ram", 0);
    }
#endif
    if (fd < 0 || ftruncate(fd, kMappedPhysical)) {
        LOGE("memory: no guest RAM (%s)", shm ? "shm_open" : "memfd_create");
        if (fd >= 0) close(fd);
        return false;
    }
#ifdef MAP_NORESERVE
    constexpr int kNoReserve = MAP_NORESERVE;
#else
    constexpr int kNoReserve = 0;
#endif
    // a fixed base keeps crash logs comparable between runs. arm64 macOS keeps the low 4 GB unmapped (__PAGEZERO), and
    // the program, its stacks and the shared cache follow it, so the hints there start higher.
#if defined(__APPLE__)
    const uint64_t hints[] = {0x2000000000ull, 0x4000000000ull, 0x8000000000ull, 0};
#else
    const uint64_t hints[] = {0x100000000ull, 0x200000000ull, 0x300000000ull, 0};
#endif
    for (uint64_t hint : hints) {
        // the space, aligned to the host page (only a simulated bigger page can find it otherwise)
        uint64_t extra = hint ? 0 : g_host_page;
        void* p = mmap(reinterpret_cast<void*>(hint), size + extra, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | kNoReserve, -1, 0);
        if (p == MAP_FAILED) continue;
        uint8_t* b = static_cast<uint8_t*>(p);
        if (hint && (uint64_t(uintptr_t(b)) != hint)) {
            munmap(p, size);
            continue;
        }
        if (extra) {
            uint8_t* a = reinterpret_cast<uint8_t*>((uintptr_t(b) + extra - 1) & ~uintptr_t(extra - 1));
            if (a > b) munmap(b, size_t(a - b));
            if (a + size < b + size + extra) munmap(a + size, size_t(b + size + extra - (a + size)));
            b = a;
        }
        if (mmap(b + kContiguousBase, kMappedPhysical, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) != MAP_FAILED &&
            mmap(b + kWriteCombineBase, kMappedPhysical, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, fd, 0) != MAP_FAILED) {
            g_base = b;
            break;
        }
        munmap(b, size);
    }
    close(fd);  // the two views keep the RAM
#endif
    if (!g_base) {
        LOGE("memory: could not reserve the 4 GB guest space");
        return false;
    }
#ifdef _WIN32
    LOGI("memory: guest space at %p", static_cast<void*>(g_base));
#else
    LOGR("memory: guest space at %p, RAM through %s, %llu KB host pages", static_cast<void*>(g_base),
         shm ? "shm_open" : "memfd_create", (unsigned long long)(g_host_page >> 10));
#endif
    return true;
}

// page commit map, one byte per 4 KB page
static std::vector<uint8_t> g_committed(0x100000, 0);

#ifndef _WIN32
// a guest change that doesn't fill its host pages (only with pages above 4 KB): a commit that leaves guest pages of
// a host page uncommitted but open, a decommit that leaves a host page open for a neighbour's sake, and a protection
// change (the kernel keeps every page read write). The first of each kind logged; XBE_MEM_TRACE=1 logs them all.
enum Partial { kOpenedMore, kKeptOpen, kProtectIgnored, kPartialKinds };
static uint64_t g_partial[kPartialKinds];

static const char* Area(uint32_t va) {
    if (InPhysical(va)) return "physical";  // always mapped read write
    if (va < kUserHigh) return "virtual";
    if (va >= kSystemBase && va < kSystemBase + kSystemSize) return "system";
    if (va >= kStackBase && va < kStackBase + kStackSize) return "stack";
    return "other";
}

static void NotePartial(Partial k, uint32_t va, uint32_t size) {
    static const char* const what[] = {"commit leaves part of a host page open", "decommit keeps a shared host page",
                                       "protection change ignored"};
    static const bool trace = std::getenv("XBE_MEM_TRACE") && std::atoi(std::getenv("XBE_MEM_TRACE"));
    uint64_t n = ++g_partial[k];
    if (n == 1 || trace)
        LOGR("memory: %s (%llu KB host pages): %08X+%X, %s, #%llu", what[k], (unsigned long long)(g_host_page >> 10), va,
             size, Area(va), (unsigned long long)n);
}

static bool HostPageUsed(uint64_t h) {
    for (uint64_t g = h; g < h + g_host_page && g < (1ull << 32); g += kPage)
        if (g_committed[size_t(g >> 12)]) return true;
    return false;
}

// whole host pages back to the system, zero when next committed
static void Release(uint64_t at, uint64_t len) {
#ifdef __APPLE__
    // Darwin's MADV_DONTNEED keeps the contents: a fresh mapping in their place
    mmap(g_base + at, size_t(len), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
#else
    madvise(g_base + at, size_t(len), MADV_DONTNEED);
    mprotect(g_base + at, size_t(len), PROT_NONE);
#endif
}
#endif

bool Commit(uint32_t va, uint32_t size) {
    if (!size || InPhysical(va)) return true;
    uint32_t first = va & ~(kPage - 1);
    uint64_t end = (uint64_t(va) + size + kPage - 1) & ~uint64_t(kPage - 1);
    std::lock_guard<std::recursive_mutex> lock(g_lock);
#ifdef _WIN32
    if (!VirtualAlloc(g_base + first, size_t(end - first), MEM_COMMIT, PAGE_READWRITE)) {
        LOGE("memory: commit %08X+%X failed", first, uint32_t(end - first));
        return false;
    }
#else
    // out to whole host pages; a guest page newly committed in a host page already open comes back zeroed, as a
    // fresh page does
    const uint64_t hp = g_host_page;
    uint64_t hfirst = first & ~(hp - 1), hend = (end + hp - 1) & ~(hp - 1);
    if (hp > kPage)
        for (uint64_t h = hfirst; h < hend; h += hp) {
            if (!HostPageUsed(h)) continue;
            for (uint64_t g = std::max<uint64_t>(h, first); g < std::min(h + hp, end); g += kPage)
                if (!g_committed[size_t(g >> 12)]) std::memset(g_base + g, 0, kPage);
        }
    if (mprotect(g_base + hfirst, size_t(hend - hfirst), PROT_READ | PROT_WRITE)) {
        LOGE("memory: commit %08X+%X failed", first, uint32_t(end - first));
        return false;
    }
#endif
    for (uint64_t p = first; p < end; p += kPage) g_committed[size_t(p >> 12)] = 1;
#ifndef _WIN32
    if (hp > kPage)
        for (uint64_t g = hfirst; g < hend; g += kPage)
            if (!g_committed[size_t(g >> 12)]) {
                NotePartial(kOpenedMore, first, uint32_t(end - first));
                break;
            }
#endif
    return true;
}

void Decommit(uint32_t va, uint32_t size) {
    if (InPhysical(va)) return;
    uint32_t first = va & ~(kPage - 1);
    uint64_t end = (uint64_t(va) + size + kPage - 1) & ~uint64_t(kPage - 1);
    std::lock_guard<std::recursive_mutex> lock(g_lock);
#ifdef _WIN32
    VirtualFree(g_base + first, size_t(end - first), MEM_DECOMMIT);
#endif
    for (uint64_t p = first; p < end; p += kPage) g_committed[size_t(p >> 12)] = 0;
#ifndef _WIN32
    // the host pages left with no committed guest page go back; one still holding a guest page stays open
    const uint64_t hp = g_host_page;
    uint64_t hfirst = first & ~(hp - 1), hend = (end + hp - 1) & ~(hp - 1);
    if (hp == kPage) {
        Release(hfirst, hend - hfirst);
        return;
    }
    uint64_t run = hfirst;
    bool kept = false;
    for (uint64_t h = hfirst; h < hend; h += hp) {
        if (!HostPageUsed(h)) continue;
        if (h > run) Release(run, h - run);
        run = h + hp;
        kept = true;
    }
    if (hend > run) Release(run, hend - run);
    if (kept) NotePartial(kKeptOpen, first, uint32_t(end - first));
#endif
}

void NoteProtect(uint32_t va, uint32_t size, uint32_t protect) {
#ifndef _WIN32
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (g_host_page > kPage && ((va | size) & (g_host_page - 1))) NotePartial(kProtectIgnored, va, size);
#endif
    (void)va, (void)size, (void)protect;
}

bool IsCommitted(uint32_t va) { return InPhysical(va) || g_committed[va >> 12] != 0; }
void Lock() { g_lock.lock(); }
void Unlock() { g_lock.unlock(); }

// first fit allocator over a guest range
class Ranges {
public:
    void Init(uint32_t start, uint32_t size) { free_[start] = size; }

    void Remove(uint32_t start, uint32_t size) {
        // carve a fixed range out of the free list
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            uint32_t fs = it->first, fz = it->second;
            if (start >= fs && uint64_t(start) + size <= uint64_t(fs) + fz) {
                free_.erase(it);
                if (start > fs) free_[fs] = start - fs;
                if (uint64_t(start) + size < uint64_t(fs) + fz) free_[start + size] = uint32_t(uint64_t(fs) + fz - start - size);
                return;
            }
        }
    }

    uint32_t Alloc(uint32_t size, uint32_t align, uint32_t lo, uint32_t hi, bool top_down) {
        if (!align) align = 1;
        if (top_down) {
            for (auto it = free_.rbegin(); it != free_.rend(); ++it) {
                uint64_t fs = it->first, fe = fs + it->second;
                uint64_t e = std::min<uint64_t>(fe, uint64_t(hi) + 1);
                if (e < size) continue;
                uint64_t a = (e - size) & ~uint64_t(align - 1);
                if (a < fs || a < lo) continue;
                Take(uint32_t(a), size);
                return uint32_t(a);
            }
            return 0;
        }
        for (auto& [fs, fz] : free_) {
            uint64_t a = std::max<uint64_t>(fs, lo);
            a = (a + align - 1) & ~uint64_t(align - 1);
            if (a + size <= uint64_t(fs) + fz && a + size - 1 <= hi) {
                Take(uint32_t(a), size);
                return uint32_t(a);
            }
        }
        return 0;
    }

    bool IsFree(uint32_t start, uint32_t size) const {
        auto it = free_.upper_bound(start);
        if (it == free_.begin()) return false;
        --it;
        return uint64_t(start) + size <= uint64_t(it->first) + it->second;
    }

    bool Free(uint32_t a, uint32_t* size_out = nullptr) {
        auto it = used_.find(a);
        if (it == used_.end()) return false;
        uint32_t size = it->second;
        used_.erase(it);
        if (size_out) *size_out = size;
        Release(a, size);
        return true;
    }

    void Release(uint32_t a, uint32_t size) {
        auto n = free_.emplace(a, size).first;
        auto next = std::next(n);
        if (next != free_.end() && n->first + n->second == next->first) {
            n->second += next->second;
            free_.erase(next);
        }
        if (n != free_.begin()) {
            auto prev = std::prev(n);
            if (prev->first + prev->second == n->first) {
                prev->second += n->second;
                free_.erase(n);
            }
        }
    }

    void Forget(uint32_t a) { used_.erase(a); }

    uint32_t SizeOf(uint32_t a) const {
        auto it = used_.find(a);
        return it == used_.end() ? 0 : it->second;
    }

    uint64_t Used() const {
        uint64_t n = 0;
        for (auto& u : used_) n += u.second;
        return n;
    }

private:
    void Take(uint32_t a, uint32_t size) {
        Remove(a, size);
        used_[a] = size;
    }
    std::map<uint32_t, uint32_t> free_;
    std::map<uint32_t, uint32_t> used_;
};

static Ranges g_contig, g_system, g_stacks;
static std::map<uint32_t, uint32_t> g_stack_tops;
static bool g_ranges_ready = false;

struct Reservation {
    uint32_t size;
    uint32_t protect;
    std::vector<uint8_t> commit;  // per page
};
static std::map<uint32_t, Reservation> g_reserved;
static Ranges g_user;

static void EnsureRanges() {
    if (g_ranges_ready) return;
    g_ranges_ready = true;
    g_contig.Init(kContiguousBase + kKernelDataSize, kPhysicalSize - kKernelDataSize);
    g_system.Init(kSystemBase, kSystemSize);
    g_stacks.Init(kStackBase, kStackSize);
    g_user.Init(kUserLow, kUserHigh - kUserLow);
    Commit(kKernelDataBase, kKernelDataSize);
}

void ReserveImage(uint32_t base, uint32_t size) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    EnsureRanges();
    uint32_t b = base & ~0xFFFFu;
    uint32_t e = (base + size + 0xFFFF) & ~0xFFFFu;
    g_user.Remove(b, e - b);
    Reservation r{e - b, 4, std::vector<uint8_t>((e - b) / kPage, 1)};  // 4 is PAGE_READWRITE
    g_reserved[b] = std::move(r);
    Commit(b, e - b);
}

static Reservation* FindReservation(uint32_t addr, uint32_t* start) {
    auto it = g_reserved.upper_bound(addr);
    if (it == g_reserved.begin()) return nullptr;
    --it;
    if (addr >= it->first + it->second.size) return nullptr;
    *start = it->first;
    return &it->second;
}

uint32_t AllocateVirtual(uint32_t& base, uint32_t& size, uint32_t type, uint32_t protect) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    EnsureRanges();
    if (!size) return 0xC000000D;  // STATUS_INVALID_PARAMETER
    bool reserve = type & kMemReserve;
    bool commit = type & kMemCommit;
    if (!base && commit) reserve = true;
    if (reserve) {
        uint32_t sz = (size + 0xFFFF) & ~0xFFFFu;
        uint32_t a;
        if (base) {
            a = base & ~0xFFFFu;
            sz = ((base + size + 0xFFFF) & ~0xFFFFu) - a;
            if (!g_user.IsFree(a, sz)) return 0xC0000018;  // STATUS_CONFLICTING_ADDRESSES
            g_user.Remove(a, sz);
        } else {
            a = g_user.Alloc(sz, 0x10000, kUserLow, kUserHigh - 1, type & kMemTopDown);
            if (!a) return 0xC0000017;  // STATUS_NO_MEMORY
            g_user.Forget(a);
        }
        g_reserved[a] = Reservation{sz, protect, std::vector<uint8_t>(sz / kPage, 0)};
        base = a;
        size = sz;
    }
    if (commit) {
        uint32_t start;
        Reservation* r = FindReservation(base, &start);
        if (!r) return 0xC0000045;  // STATUS_INVALID_PAGE_PROTECTION stands in for not reserved
        uint32_t first = base & ~(kPage - 1);
        uint32_t end = (base + size + kPage - 1) & ~(kPage - 1);
        if (end > start + r->size) return 0xC0000018;  // STATUS_CONFLICTING_ADDRESSES
        Commit(first, end - first);
        for (uint32_t p = first; p < end; p += kPage) r->commit[(p - start) / kPage] = 1;
        base = first;
        size = end - first;
    }
    return 0;
}

uint32_t FreeVirtual(uint32_t& base, uint32_t& size, uint32_t type) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t start;
    Reservation* r = FindReservation(base, &start);
    if (!r) return 0xC000009F;  // STATUS_MEMORY_NOT_ALLOCATED
    if (type & kMemRelease) {
        uint32_t sz = r->size;
        Decommit(start, sz);
        g_reserved.erase(start);
        g_user.Release(start, sz);
        base = start;
        size = sz;
        return 0;
    }
    uint32_t first = base & ~(kPage - 1);
    uint64_t end64 = size ? (uint64_t(base) + size + kPage - 1) & ~uint64_t(kPage - 1) : uint64_t(start) + r->size;
    if (end64 > uint64_t(start) + r->size) return 0xC000001A;  // STATUS_UNABLE_TO_FREE_VM: past its reservation
    uint32_t end = uint32_t(end64);
    Decommit(first, end - first);
    for (uint32_t p = first; p < end; p += kPage) r->commit[(p - start) / kPage] = 0;
    base = first;
    size = end - first;
    return 0;
}

bool QueryVirtual(uint32_t addr, RegionInfo& out) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t start;
    Reservation* r = FindReservation(addr, &start);
    std::memset(&out, 0, sizeof(out));
    if (!r) {
        out.base = addr & ~(kPage - 1);
        auto it = g_reserved.upper_bound(addr);
        uint32_t next = it == g_reserved.end() ? kUserHigh : it->first;
        out.size = next > out.base ? next - out.base : kPage;
        out.state = 0x10000;  // MEM_FREE
        out.protect = 1;      // PAGE_NOACCESS
        return addr < kUserHigh;
    }
    uint32_t page = (addr - start) / kPage;
    uint8_t c = r->commit[page];
    uint32_t n = page;
    while (n < r->commit.size() && r->commit[n] == c) n++;
    out.base = start + page * kPage;
    out.alloc_base = start;
    out.alloc_protect = r->protect;
    out.size = (n - page) * kPage;
    out.state = c ? kMemCommit : kMemReserve;
    out.protect = c ? r->protect : 0;
    out.type = 0x20000;  // MEM_PRIVATE
    return true;
}

uint32_t AllocContiguous(uint32_t size, uint32_t lowest, uint32_t highest, uint32_t align) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    EnsureRanges();
    size = (size + kPage - 1) & ~(kPage - 1);
    if (!size) size = kPage;
    align = std::max<uint32_t>(align, kPage);
    uint32_t lo = kContiguousBase | (lowest & (kPhysicalSize - 1));
    uint32_t hi = highest >= kPhysicalSize - 1 ? kContiguousBase + kPhysicalSize - 1 : kContiguousBase | highest;
    // top down, as the Xbox kernel does: low memory stays free for the callers that ask for it (The Third Age asks
    // for pages below 16 MB at the first level, after 23 MB of bottom-up allocations had filled them)
    uint32_t a = g_contig.Alloc(size, align, lo, hi, true);
    if (!a) {
        LOGE("memory: contiguous allocation of %X bytes failed (%X..%X align %X), %llu KB in use", size, lowest, highest, align,
             (unsigned long long)(g_contig.Used() >> 10));
        return 0;
    }
    Commit(a, size);
    std::memset(g_base + a, 0, size);
    return a;
}

void FreeContiguous(uint32_t va) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    uint32_t size;
    if (g_contig.Free(va, &size)) Decommit(va, size);
}

uint32_t AllocSystem(uint32_t size, uint32_t align) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    EnsureRanges();
    size = (size + 15) & ~15u;
    if (!size) size = 16;
    uint32_t a = g_system.Alloc(size, std::max<uint32_t>(align, 16), kSystemBase, kSystemBase + kSystemSize - 1, false);
    if (!a) return 0;
    Commit(a, size);
    std::memset(g_base + a, 0, size);
    return a;
}

void FreeSystem(uint32_t va) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    g_system.Free(va);
}

uint32_t AllocStack(uint32_t size) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    EnsureRanges();
    size = (size + 0xFFFF) & ~0xFFFFu;
    // one uncommitted guard page below the stack
    uint32_t a = g_stacks.Alloc(size + 0x10000, 0x10000, kStackBase, kStackBase + kStackSize - 1, false);
    if (!a) return 0;
    Commit(a + 0x10000, size);
    g_stack_tops[a + 0x10000 + size] = a;
    return a + 0x10000 + size;
}

void FreeStack(uint32_t top) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    auto it = g_stack_tops.find(top);
    if (it == g_stack_tops.end()) return;
    uint32_t size;
    if (g_stacks.Free(it->second, &size)) Decommit(it->second, size);
    g_stack_tops.erase(it);
}

uint32_t AllocationSize(uint32_t va) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    if (uint32_t s = g_contig.SizeOf(va)) return s;
    if (uint32_t s = g_system.SizeOf(va)) return s;
    uint32_t start;
    if (Reservation* r = FindReservation(va, &start)) return r->size - (va - start);
    return 0;
}

uint32_t AllocHostPhysical(uint32_t size, uint32_t align) {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    static uint32_t next = kPhysicalSize;
    uint32_t at = (next + align - 1) & ~(align - 1);
    if (at + size > kMappedPhysical || at + size < at) return 0;
    next = at + size;
    return kContiguousBase | at;
}

uint32_t PhysicalFromVirtual(uint32_t va) {
    if (InPhysical(va)) return va & 0x0FFFFFFFu;
    return va;
}

uint32_t VirtualFromPhysical(uint32_t pa) {
    if (pa < kMappedPhysical) return kContiguousBase | pa;
    return pa;
}

Stats Query() {
    std::lock_guard<std::recursive_mutex> lock(g_lock);
    Stats s{};
    s.total_pages = kPhysicalSize / kPage;
    uint64_t vc = 0;
    for (auto& [a, r] : g_reserved)
        for (uint8_t c : r.commit) vc += c;
    s.virtual_committed = uint32_t(vc);
    s.contiguous_used = uint32_t(g_contig.Used() / kPage);
    s.system_used = uint32_t(g_system.Used() / kPage);
    uint64_t used = vc + s.contiguous_used + s.system_used;
    s.available_pages = used >= s.total_pages ? 0 : uint32_t(s.total_pages - used);
    return s;
}

}  // namespace mem
