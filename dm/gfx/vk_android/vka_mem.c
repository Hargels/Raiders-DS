// NVN memory pools as placed Vulkan memory (android/PORTING.md "NVN → Vulkan replay", Guest memory).
// Guest RAM stays anonymous memory, committed when touched. Only what the GPU can reach becomes Vulkan memory: when the GPU is first given an address in a memory pool (mtl_pool_need; see Pools
// below), its pages are swapped for one VkDeviceMemory of the guest type (DEVICE_LOCAL | HOST_VISIBLE | HOST_COHERENT | HOST_CACHED on the Adreno 840) mapped with VK_EXT_map_memory_placed at the pool's
// own address, with the bytes the pages held; finalizing the pool (mtl_pool_del) swaps anonymous memory back in, with the bytes and the protection. Driver memory is committed
// when it is allocated, so placing the whole 9 GiB heap of Donkey Kong Bananza (the earlier design: 1 GiB chunks of every opened region) made the low-memory killer end the game.
// Each placed range is a segment: one VkDeviceMemory, one VkBuffer over it, its device address. A pool is normally one segment; parts of a pool another pool's segment already covers
// are shared (counted), and a pool the driver cannot allocate in one piece is split at maxMemoryAllocationSize. Lookups (vka_addr, vka_addr_run) answer for one segment.
// The swap. A pool's pages may hold data (the game fills storage before it makes the pool) and other threads may touch them meanwhile, so neither copy may lose a write or show
// a reader zeros: placing, the range is made read-only, the new memory is mapped where the driver likes and filled from the range, unmapped, then mapped placed over the range in one
// mmap (readers see the old pages or the new ones, both with the bytes); giving back, the bytes go to fresh anonymous pages elsewhere (zero pages skipped, so they stay uncommitted)
// and those are moved over the range with mremap. A thread that writes during a swap faults, waits in the fault hook (or, for the host's own writes, in the pre-write hook) and retries
// Locks. g_pl (a mutex) is held by whoever changes the segment table: placing (mtl_pool_need, or mtl_pool_add under DM_VK_PLACE_LAZY=0), dropping references (mtl_pool_del, vka_mem_release); one placement at a time.
// g_rw (a reader-writer lock) guards the table against the lookups (vka_addr, vka_addr_run, vka_mem_chunks: the replay thread and the game's NVN calls); its write side is
// taken only for the table's own edits (an insert, a reference count, a removal), never across the work of a placement. A placement's Vulkan allocation, copy, placed map
// and prefault take about 0.7 ms a MiB on the Adreno 840, and they ran under the write lock: every lookup that missed its cache meanwhile waited (DKB's level load places
// pools of 100-500 MiB; the replay thread stood 300-500 ms in one submission, the game waited that long on its GPU fences with 3-4 ms of GPU work, and its render thread
// that long in its own NVN calls). A lookup misses no segment by this: a pool's range is not in the table until its placement ends, and no command can use the pool before
// mtl_pool_need returns. DM_VK_MEM_LOCK_WHOLE=1 holds the write lock across a placement as before (diagnostic A/B)
#if defined(__ANDROID__)
#include "vka_memclass.h"
#include "vka.h"
#include "../nvn/nvn_mtl.h"
#include "../nvn/nvn_dirty.h"
#include "vka_protlay.h"
#include "vka_place.h"
#include "vka_aside.h"
#include "vka_putback.h"
#include "vka_gmem.h"
#include "vka_lowram.h"
#include "../../host/dm.h"
#include <errno.h>
#include <stddef.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <stdarg.h>
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
#include "vka_mapbudget.h"
#include "vka_rsslog.h"
#include "vka_fd_alias.h"
#include "vka_placefail.h"
#include "vka_fileback.h"
#include "vka_giveq.h"
#include "../../host/plat/plat_guestmap.h"
#ifndef DM_GAME_RAM_SAVER_FILEBACK_TEXTURE
#define DM_GAME_RAM_SAVER_FILEBACK_TEXTURE 1   // (the replay tools: no game profile)
#endif
#ifndef DM_GAME_PLACE_COALESCE_PCT
#define DM_GAME_PLACE_COALESCE_PCT -1   // (the replay tools: no game profile)
#endif

static _Atomic int g_fb_n;                                      // pieces still mapped from the file (read without g_fbmu)
static void fb_placed(uintptr_t lo, uintptr_t hi);           // File-backed pools (below): a placement took [lo, hi) from the file
static void fb_gone(uintptr_t lo, uintptr_t hi, int back);   // a pool's range finalized (back 1: its pieces go back to anonymous memory) or released (0: dropped)
typedef struct { uintptr_t lo, hi; VkDeviceMemory mem; VkBuffer buf; VkDeviceAddress bda; int refs, fd_alias, own; } seg_t;   // own: made at the game's own address (bda == lo; own_alloc)
static seg_t *g_sg; static int g_nsg, g_sgcap;   // sorted by lo, disjoint
// Bumped (under g_rw for writing) whenever a segment comes or goes: the replay's per-thread lookup cache (vka_addr, vka_addr_run) holds while it stands
static _Atomic uint64_t g_sg_gen = 1;
uint64_t vka_mem_gen(void) { return atomic_load_explicit(&g_sg_gen, memory_order_acquire); }   // (vka_draw.c gmem_map: the table is kept while it stands)
static pthread_rwlock_t g_rw = PTHREAD_RWLOCK_INITIALIZER;
static pthread_mutex_t g_pl = PTHREAD_MUTEX_INITIALIZER;   // table changes and placements, one at a time (see Locks above)
static int lock_whole(void) { static int v = -1; if (v < 0) { v = VKA_ENV("DM_VK_MEM_LOCK_WHOLE", 0) != 0; if (v) VLOG("DM_VK_MEM_LOCK_WHOLE=1: placements hold the segment table's write lock (lookups wait for them)"); } return v; }
// Attribution ([longframe], vka_perf.c): time in placements and give-backs (any thread), and lookups that waited for the table's lock (the replay thread's and the others')
static _Atomic uint64_t g_place_ns, g_place_bytes, g_place_n, g_give_ns, g_lkw_rec_ns, g_lkw_oth_ns;
void vka_mem_waits(uint64_t *place_ns, uint64_t *place_bytes, uint64_t *place_n, uint64_t *give_ns, uint64_t *wait_rec_ns, uint64_t *wait_other_ns) {
    *place_ns = atomic_load(&g_place_ns); *place_bytes = atomic_load(&g_place_bytes); *place_n = atomic_load(&g_place_n); *give_ns = atomic_load(&g_give_ns);
    *wait_rec_ns = atomic_load(&g_lkw_rec_ns); *wait_other_ns = atomic_load(&g_lkw_oth_ns);
}
static uint64_t g_placed_bytes, g_placed_peak, g_placed_logged;
static vkplace g_pfail;   // placements made and failed (vka_placefail.h; under g_pl: place() runs with it held)
static _Atomic int g_maps_n = -1, g_maps_max;   // the process's memory maps at the last count (maps_tick, below) and vm.max_map_count

static int placed_on(void) { static int v = -1; if (v < 0) { const char *e = getenv("DM_VK_PLACED"); v = !(e && !strcmp(e, "0")); if (!v) VLOG("DM_VK_PLACED=0: memory pools stay anonymous memory (the GPU sees none)"); } return v; }
static uintptr_t pg_align(void) { return V.placed_align > 4096 ? (uintptr_t)V.placed_align : 4096; }

static int sg_find(uintptr_t a) {   // the last segment with lo <= a, or -1; caller holds g_rw
    int lo = 0, hi = g_nsg - 1, hit = -1;
    while (lo <= hi) { int m = (lo + hi) / 2; if (g_sg[m].lo <= a) { hit = m; lo = m + 1; } else hi = m - 1; }
    return hit;
}
static void sg_insert(const seg_t *s) {   // caller holds g_rw for writing
    atomic_fetch_add(&g_sg_gen, 1);
    if (g_nsg == g_sgcap) { g_sgcap = g_sgcap ? g_sgcap * 2 : 64; g_sg = realloc(g_sg, (size_t)g_sgcap * sizeof *g_sg); }
    int i = sg_find(s->lo) + 1; memmove(&g_sg[i + 1], &g_sg[i], (size_t)(g_nsg - i) * sizeof *g_sg); g_sg[i] = *s; g_nsg++;
}

// ---------- Swaps and the threads that meet them ----------
// The range being swapped (lo < hi while one runs) and the last few finished ones with their end times. Read in the fault handler: atomics, clock_gettime and sched_yield only.
// A fault taken during a swap can reach the hook just after the swap ended; a fault in a range that finished less than RECENT_NS ago is retried. The cost of a wrong claim
// (a page another hook owns, a real bad access) is at most RECENT_NS of retrying before that hook or the crash report sees it
enum { NRECENT = 8 };
static const uint64_t RECENT_NS = 50000000ull;
static _Atomic uintptr_t g_sw_lo, g_sw_hi;
static struct { _Atomic uintptr_t lo, hi; _Atomic uint64_t end; } g_recent[NRECENT];
static _Atomic unsigned g_nrecent;
static pthread_mutex_t g_swmu = PTHREAD_MUTEX_INITIALIZER;   // one swap at a time
static uint64_t mono_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static int in_swap(uintptr_t a, uintptr_t b) { uintptr_t lo = atomic_load(&g_sw_lo), hi = atomic_load(&g_sw_hi); return lo < hi && a < hi && b > lo; }
static _Atomic long g_sw_owner;   // the thread that runs the swap (gettid), 0 when none
// A fault the swap's own thread takes in its range is not a writer to hold back: nothing would end the swap, and the thread (with g_pl, the dirty tracker's hold and the swap's
// lock) would spin here for ever while every other thread that needs them stops too. It goes to the next hook and, unhandled, is a crash with a backtrace
static int swap_fault(void *addr, int is_write, void *uc) {
    (void)is_write; (void)uc; uintptr_t a = (uintptr_t)addr;
    if (in_swap(a, a + 1)) { if (atomic_load(&g_sw_owner) == (long)gettid()) return 0; while (in_swap(a, a + 1)) sched_yield(); return 1; }
    uint64_t t = mono_ns();
    for (int i = 0; i < NRECENT; i++) { uint64_t e = atomic_load(&g_recent[i].end); if (e && t - e < RECENT_NS && a >= atomic_load(&g_recent[i].lo) && a < atomic_load(&g_recent[i].hi)) return 1; }
    return 0;
}
static void swap_prep(void *addr, size_t len) { uintptr_t a = (uintptr_t)addr; if (atomic_load(&g_sw_owner) == (long)gettid()) return; while (len && in_swap(a, a + len)) sched_yield(); }
static uint64_t g_sw_reads;   // g_snap_reads at the swap's start (under g_swmu)
static void swap_nomark_begin(void);
// The swap's hooks go in before nvn_dirty's (hooks run in the order they were registered): mtl_pool_add registers them, and hle_nvn.c tracks a pool only after mtl_pool_add.
// A pool is no longer placed at mtl_pool_add (DM_VK_PLACE_LAZY), so the first swap can come long after the tracker's hooks
// The last swaps for the crash report (fault_explain): range, end time and the function that ran it (under g_swmu; read without a lock by the crash report only)
enum { NHIST = 1024 };   // (about a minute of play)
static struct { uintptr_t lo, hi; uint64_t end; void *by; } g_swhist[NHIST]; static unsigned g_nswhist; static void *g_sw_by;
static void fault_explain(void *addr); static void reg_explain(int reg, uint64_t a);
static void swap_hooks_once(void) { dm_fault_hook_register(swap_fault); dm_guest_write_prep_register(swap_prep); dm_fault_explain_register(fault_explain); dm_crash_reg_hook = reg_explain; }
static void swap_hooks(void) { static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, swap_hooks_once); }   // (every caller returns after they are in)
static __attribute__((noinline)) void swap_begin(uintptr_t lo, uintptr_t hi) {
    swap_hooks();
    pthread_mutex_lock(&g_swmu); atomic_store(&g_sw_hi, 0); atomic_store(&g_sw_lo, lo); atomic_store(&g_sw_owner, (long)gettid()); atomic_store(&g_sw_hi, hi);
    g_sw_by = __builtin_return_address(0);
    swap_nomark_begin();
}
static void swap_nomark_end(uintptr_t lo, uintptr_t hi, int exact);
static void swap_end_ok(int exact) { swap_nomark_end(atomic_load(&g_sw_lo), atomic_load(&g_sw_hi), exact); }
static void swap_end(void) {
    unsigned k = atomic_fetch_add(&g_nrecent, 1) % NRECENT;
    atomic_store(&g_recent[k].end, 0); atomic_store(&g_recent[k].lo, atomic_load(&g_sw_lo)); atomic_store(&g_recent[k].hi, atomic_load(&g_sw_hi)); atomic_store(&g_recent[k].end, mono_ns());
    { unsigned h = g_nswhist++ % NHIST; g_swhist[h].lo = atomic_load(&g_sw_lo); g_swhist[h].hi = atomic_load(&g_sw_hi); g_swhist[h].end = mono_ns(); g_swhist[h].by = g_sw_by; }
    atomic_store(&g_sw_hi, 0); atomic_store(&g_sw_lo, 0); atomic_store(&g_sw_owner, 0);
    pthread_mutex_unlock(&g_swmu);
}
// For the crash report: the placed segment holding the address, and the recorded swaps over it (newest first), each with the function that ran it as an offset in this
// library (llvm-addr2line on libnxhost_<title ID>.so names it). Read without locks: the process is ending
#include <dlfcn.h>
static void fault_explain(void *addr) {
    uintptr_t a = (uintptr_t)addr; int k = sg_find(a);
    if (k >= 0 && a < g_sg[k].hi) fprintf(stderr, "[dm] fault placed: segment %#lx-%#lx (%.1f MiB), %d references%s; %d segments\n", (unsigned long)g_sg[k].lo, (unsigned long)g_sg[k].hi,
                                          (g_sg[k].hi - g_sg[k].lo) / 1048576.0, g_sg[k].refs, g_sg[k].fd_alias ? ", exported alias" : "", g_nsg);
    else fprintf(stderr, "[dm] fault placed: in no placed segment (%d segments)\n", g_nsg);
    uint64_t now = mono_ns(); unsigned n = g_nswhist, shown = 0;
    for (unsigned i = 0; i < NHIST && i < n; i++) {
        unsigned h = (n - 1 - i) % NHIST;
        if (a < g_swhist[h].lo || a >= g_swhist[h].hi) continue;
        Dl_info di; uintptr_t off = 0; if (g_swhist[h].by && dladdr(g_swhist[h].by, &di) && di.dli_fbase) off = (uintptr_t)g_swhist[h].by - (uintptr_t)di.dli_fbase;
        fprintf(stderr, "[dm] fault placed: swap %u of the last %u over it: %#lx-%#lx, %.1f s ago, run from libnxhost+%#lx\n", i + 1, n < NHIST ? n : NHIST,
                (unsigned long)g_swhist[h].lo, (unsigned long)g_swhist[h].hi, (now - g_swhist[h].end) / 1e9, (unsigned long)off);
        if (++shown >= 6) break;
    }
    if (!shown) fprintf(stderr, "[dm] fault placed: none of the last %u swaps (of %u) covered it\n", n < NHIST ? n : NHIST, n);
}

static void reg_explain(int reg, uint64_t a) {   // the last swap within 64 KiB of a register's address, if any: did a move of guest memory touch the object that broke?
    uint64_t now = mono_ns(); unsigned n = g_nswhist;
    for (unsigned i = 0; i < NHIST && i < n; i++) { unsigned h = (n - 1 - i) % NHIST; if (a + 65536 < g_swhist[h].lo || a >= g_swhist[h].hi + 65536) continue;
        fprintf(stderr, "[dm] x%d=%#llx: %s %#lx-%#lx, moved %.2f s ago\n", reg, (unsigned long long)a, a >= g_swhist[h].lo && a < g_swhist[h].hi ? "inside" : "near", (unsigned long)g_swhist[h].lo, (unsigned long)g_swhist[h].hi, (now - g_swhist[h].end) / 1e9);
        return; }
}
// The protection of [lo, hi) page by page as /proc/self/maps has it: runs of one protection, -1 for unmapped. 0 = could not read it.
// The text is generated from the first mapping on, and the process has thousands (the dirty tracker's write protections split the pools' mappings): one read took
// 1-5 ms, which was 75 % of all placement time on the phone (2026-11-03, `placed memory: 2048 placements: … protections read 7525 ms (5691 lines … a read)`), and the
// game's loading threads place hundreds of small pools in one go (231 pools of 7.9 MB took 1,281 ms on DKB's StageScene threads while its main thread waited: a 1.7 s
// frame). The kernel's PROCMAP_QUERY ioctl would answer per address, but SELinux refuses it to apps (EACCES).
// So the text is read once into a snapshot of the guest address space's runs, and a read answers from it while no protection in its range changed since. Changes are
// seen where they are made: this library's mmap, munmap, mprotect and mremap (defined below over the system calls, so every caller in the host binds to them) mark the
// 256 KiB blocks (PBLK_SHIFT) they touch with a new generation after the call. A range any of whose blocks changed after the snapshot began is read again (the whole text,
// once). Nothing else maps into the guest block (it is one reservation the kernel never places other mappings in). A swap (place / unplace) is the one exception: its calls
// and the Vulkan driver's placed map (made and taken down by the driver's own mmap, which this library does not see) leave the range with the protections it had, so the swap
// makes them through sw_* (the system calls, unmarked) and marks its range at its end only when the end state may differ from what a snapshot holds (swap_end_ok).
// Hits (answers from a snapshot that was not read again for them) are checked against the text: the first 16, then every 1024th; a difference turns the snapshot off for
// the run ([RED], with the range and the first run that differs). DM_VK_MAPS_CACHE=0: the text each time. DM_VK_MAPS_KEEP=1: one snapshot for the run (prot_runs_keep)
typedef vkpl_run prun;
static vkpl g_ov;   // DM_VK_MAPS_KEEP=1: what this library changed since the one read of the text (vka_protlay.h)
enum { MAXRUN = 64, MAXRUN_ = MAXRUN, PBLK_SHIFT = 18 };
static _Atomic uint64_t g_pgen = 1;
static _Atomic(_Atomic uint64_t *) g_pblk; static uintptr_t g_pg_lo, g_pg_hi;   // the guest block's generation per 256 KiB block (allocated at the first read)
// Snapshot reads begun and ended (+1 each: odd while one runs)
static _Atomic uint64_t g_snap_reads;
static void prot_mark(uintptr_t a, size_t n) {   // async-signal-safe (the dirty tracker unprotects in its fault handler): atomics only
    uint64_t g = atomic_fetch_add_explicit(&g_pgen, 1, memory_order_acq_rel) + 1;
    _Atomic uint64_t *b = atomic_load_explicit(&g_pblk, memory_order_acquire);
    if (!b || !n) return;
    uintptr_t lo = a > g_pg_lo ? a : g_pg_lo, hi = a + n < g_pg_hi ? a + n : g_pg_hi;
    for (uintptr_t x = lo; x < hi; x = ((x >> PBLK_SHIFT) + 1) << PBLK_SHIFT) {   // the block's generation only rises: a thread that took an older one and stores late must not hide a newer change
        _Atomic uint64_t *e = &b[(x - g_pg_lo) >> PBLK_SHIFT]; uint64_t o = atomic_load_explicit(e, memory_order_relaxed);
        while (o < g && !atomic_compare_exchange_weak_explicit(e, &o, g, memory_order_release, memory_order_relaxed)) {}
    }
}
// The swap's own memory calls (under g_swmu): the system calls without the mark. A failed one (a protection not put back, a range not mapped) sets g_sw_fail, and the swap
// marks its range at its end
static int g_sw_fail;
static long sw_mprotect(uintptr_t a, size_t n, int prot) { long r = syscall(__NR_mprotect, a, n, prot); if (r) g_sw_fail = 1; return r; }
// Anonymous pages over [a, a + n) of the guest block with the block's flags and name (plat_guestmap.h): they merge with their neighbours. Without MAP_NORESERVE the map had
// VM_ACCOUNT and no VM_NORESERVE, so every give-back left a mapping of its own for the process's life
static void *sw_mmap_fixed(uintptr_t a, size_t n) { long r = syscall(__NR_mmap, a, n, PROT_READ | PROT_WRITE, PLAT_GUEST_MAP | MAP_FIXED, -1, 0); if (r == -1 || r != (long)a) { g_sw_fail = 1; return MAP_FAILED; } plat_mem_name_guest((void *)r, n); return (void *)r; }
static void *sw_mmap_none(uintptr_t a, size_t n) { long r = syscall(__NR_mmap, a, n, PROT_NONE, PLAT_GUEST_MAP | MAP_FIXED, -1, 0); if (r == -1 || r != (long)a) { g_sw_fail = 1; return MAP_FAILED; } plat_mem_name_guest((void *)r, n); return (void *)r; }
static int prot_runs_text(uintptr_t lo, uintptr_t hi, prun *out, int max);
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
// Before a swap maps its range again where the driver may have taken it down (unplace; place after a failed placed map): the range is reserved with MAP_FIXED_NOREPLACE,
// which the caller's fixed map then replaces. A free range takes the reservation. An occupied one (EEXIST):
// - freed = the Vulkan memory was freed (unplace): only the driver's reservation may be there, all of the range and PROT_NONE (a driver that keeps the range after an unmap
//   with VK_MEMORY_UNMAP_RESERVE_BIT_EXT). Anything else (a mapping with access, a part unmapped: another thread's mmap(NULL), the driver's or libc's, which this library
//   does not see, given all or part of the hole) is [RED]. The text read costs 1-5 ms, under g_swmu, and a driver that keeps its reservations (Turnip) answers EEXIST
//   on every give-back (some 200 pools at a level's end: up to a second). So the driver is learned (g_resv): when the first RESV_LEARN freed give-backs all find the
//   whole range PROT_NONE, the driver keeps its reservations, no hole can open, and the rest of the run takes the msync shortcut below; a probe that finds the range
//   free (the driver took it down: the Adreno driver), or a [RED] after a free while learning, keeps the text check for the run. Decided once, logged with the reservation's line of the text. The check does not
//   look at the line's name (whether Turnip's reservation is unnamed is not known here; the logged line shows it), so another PROT_NONE mapping filling the whole hole
//   (a scudo or ART reservation) would pass
// - not freed (place's failure path, the remap experiment): the range may still hold the old pages or the driver's map; all of it mapped (msync answers ENOMEM for any
//   unmapped page) is taken as that, a part unmapped is [RED].
// The fixed map then replaces what is there (the guest's range), but not silently. (The window itself stays open, see unplace)
static int maps_line(FILE *f, char *ln, int n, int *err);
static void maps_line_of(uintptr_t a, char *out, int n) {   // the line of the text that holds a, or ""
    out[0] = 0; FILE *f = fopen("/proc/self/maps", "re"); if (!f) return;
    char ln[512]; int err = 0;
    while (maps_line(f, ln, sizeof ln, &err)) { unsigned long x, y; if (sscanf(ln, "%lx-%lx", &x, &y) == 2 && a >= x && a < y) { snprintf(out, (size_t)n, "%s", ln); break; } }
    fclose(f); char *nl = strchr(out, '\n'); if (nl) *nl = 0;
}
enum { RESV_LEARN = 4 };
static int g_resv = -1, g_resv_n;   // the driver after a free: -1 not known yet, 0 takes the range down, 1 keeps its reservation (under g_swmu)
static void sw_hole_check(uintptr_t lo, size_t n, int freed, const char *what) {
    const int freed_in = freed;   // the caller's: the Vulkan memory was freed (freed is cleared below once the driver is known to keep its reservations)
    long r = syscall(__NR_mmap, lo, n, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
    if (r == (long)lo) {
        if (freed && g_resv < 0) { g_resv = 0; VLOG("placed memory: the driver's vkFreeMemory takes a pool's range down: each give-back checks the range against the text when it finds it occupied"); }
        return;
    }
    if (r != -1) { syscall(__NR_munmap, r, n); return; }   // a kernel before 4.17 took the flag as a hint
    if (freed && g_resv == 1) freed = 0;   // the driver keeps its reservations: no hole after a free
    if (errno != EEXIST || (!freed && !msync((void *)lo, n, MS_ASYNC))) return;
    prun pr[MAXRUN]; int k = prot_runs_text(lo, lo + n, pr, MAXRUN), i = 0;
    while (i < k && pr[i].prot == (freed ? PROT_NONE : pr[i].prot) && pr[i].prot >= 0) i++;   // the first piece that is not the expected mapping
    if (k && i == k) {
        if (freed && g_resv < 0 && k == 1 && ++g_resv_n >= RESV_LEARN) {
            char ln[512]; maps_line_of(lo, ln, sizeof ln); g_resv = 1;
            VLOG("placed memory: the driver keeps a pool's range reserved after vkFreeMemory (%d give-backs; its line: %s): no hole can open, the range is no longer checked against the text", RESV_LEARN, ln);
        }
        return;
    }
    g_sw_fail = 1;
    // An intruder after a free, seen while still learning the driver: the run keeps the text check (a later run of whole-range reservations must not turn it off).
    // Only a give-back after vkFreeMemory whose text read gave the range's pieces (k > 0) counts: the not-freed paths (place's failure path, a give-back whose wait
    // failed, DM_VK_UNPLACE_REMAP) and a failed text read say nothing about what the driver leaves after a free
    if (freed_in && k > 0 && g_resv < 0) {
        g_resv = 0; VLOG("placed memory: another mapping was found in a pool's range after vkFreeMemory while learning the driver: each give-back keeps checking the range against the text");
    }
    static _Atomic int nr; if (atomic_fetch_add(&nr, 1) < 8)
        VRED("%s %#lx+%#zx: the range is not as the driver left it (another mapping took all or part of it while it was not mapped; first odd piece %#lx-%#lx prot %d, %d pieces): the guest's pages replace it",
             what, (unsigned long)lo, n, i < k ? (unsigned long)pr[i].lo : 0ul, i < k ? (unsigned long)pr[i].hi : 0ul, i < k ? pr[i].prot : -2, k);
}
static void swap_nomark_begin(void) { g_sw_reads = atomic_load(&g_snap_reads); g_sw_fail = 0; }
// exact = the swap knows the range's protections and put them all back. Marked otherwise, when a call failed, or when a snapshot read ran during any part of the swap
// (it may hold the swap's passing read-only state): one began or ended meanwhile (the count moved), or one runs now (odd: it began before the swap and is still reading)
static void swap_nomark_end(uintptr_t lo, uintptr_t hi, int exact) {
    uint64_t r = atomic_load(&g_snap_reads);
    if (!exact || g_sw_fail || r != g_sw_reads || (r & 1)) { prot_mark(lo, hi - lo); vkpl_set(&g_ov, lo, hi - lo, VKPL_ASK); }
}
// The memory calls of this library: the system call, then the mark (after it, so a snapshot read meanwhile is older than the mark)
// (A failed MAP_FIXED mmap or MREMAP_FIXED mremap may have unmapped its target already: marked too)
void *mmap(void *a, size_t n, int prot, int fl, int fd, off_t off) {
    long r = syscall(__NR_mmap, a, n, prot, fl, fd, off);
    if (r == -1) { if (fl & MAP_FIXED) { prot_mark((uintptr_t)a, n); vkpl_set(&g_ov, (uintptr_t)a, n, VKPL_ASK); } return MAP_FAILED; }
    prot_mark((uintptr_t)r, n); vkpl_set(&g_ov, (uintptr_t)r, n, 1 + (prot & 7)); return (void *)r;
}
void *mmap64(void *a, size_t n, int prot, int fl, int fd, off64_t off) { return mmap(a, n, prot, fl, fd, (off_t)off); }
int munmap(void *a, size_t n) { long r = syscall(__NR_munmap, a, n); prot_mark((uintptr_t)a, n); vkpl_set(&g_ov, (uintptr_t)a, n, r ? VKPL_ASK : VKPL_NONE); return (int)r; }
int mprotect(void *a, size_t n, int prot) { long r = syscall(__NR_mprotect, a, n, prot); prot_mark((uintptr_t)a, n); vkpl_set(&g_ov, (uintptr_t)a, n, r ? VKPL_ASK : 1 + (prot & 7)); return (int)r; }
void *mremap(void *a, size_t n, size_t nn, int fl, ...) {
    void *to = NULL; if (fl & MREMAP_FIXED) { va_list ap; va_start(ap, fl); to = va_arg(ap, void *); va_end(ap); }
    long r = syscall(__NR_mremap, a, n, nn, fl, to); prot_mark((uintptr_t)a, n); vkpl_set(&g_ov, (uintptr_t)a, n, VKPL_ASK);
    if (r == -1) { if (to) { prot_mark((uintptr_t)to, nn); vkpl_set(&g_ov, (uintptr_t)to, nn, VKPL_ASK); } return MAP_FAILED; }
    prot_mark((uintptr_t)r, nn); vkpl_set(&g_ov, (uintptr_t)r, nn, VKPL_ASK); return (void *)r;
}
static int prot_runs_text(uintptr_t lo, uintptr_t hi, prun *out, int max);
static uint64_t g_maps_lines, g_snap_ns, g_hold_ns;   // lines of /proc/self/maps read; time in snapshot reads and in taking the tracker (placement phases, below)
static struct { prun *r; int n, cap; uint64_t gen; int ok, off; } g_snap;   // under g_snapmu
static pthread_mutex_t g_snapmu = PTHREAD_MUTEX_INITIALIZER;
// One line of /proc/self/maps into ln (a line longer than ln: its start, the rest skipped); 0 at the end or on an error (*err)
static int maps_line(FILE *f, char *ln, int n, int *err) {
    if (!fgets(ln, n, f)) { *err = ferror(f) != 0; return 0; }
    if (!strchr(ln, '\n')) { int c; while ((c = getc(f)) != EOF && c != '\n') {} if (ferror(f)) { *err = 1; return 0; } }
    return 1;
}
static int maps_parse_hex(const char **pp, unsigned long *out) {
    const char *s = *pp;
    unsigned long v = 0;
    int any = 0;
    for (;; s++) {
        unsigned c = (unsigned char)*s, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10u;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10u;
        else break;
        v = (v << 4) | d;
        any = 1;
    }
    if (!any) return 0;
    *pp = s;
    *out = v;
    return 1;
}
static int maps_parse_line(const char *s, unsigned long *lo_out, unsigned long *hi_out, int *prot_out) {
    unsigned long a, b;
    if (!maps_parse_hex(&s, &a) || *s++ != '-' || !maps_parse_hex(&s, &b)) return 0;
    while (*s == ' ' || *s == '\t') s++;
    if (!s[0] || !s[1] || !s[2]) return 0;
    *lo_out = a;
    *hi_out = b;
    *prot_out = (s[0] == 'r' ? PROT_READ : 0) | (s[1] == 'w' ? PROT_WRITE : 0) | (s[2] == 'x' ? PROT_EXEC : 0);
    return 1;
}
static int snap_read(void) {   // the guest block's runs from the text; caller holds g_snapmu. 0 = no snapshot (none is used until a read succeeds)
    g_snap.ok = 0;
    if (!atomic_load(&g_pblk)) {
        uint8_t *gb; size_t gs; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
        if (!gb || !gs) return 0;
        g_pg_lo = (uintptr_t)gb & ~(((uintptr_t)1 << PBLK_SHIFT) - 1); g_pg_hi = (uintptr_t)gb + gs;
        _Atomic uint64_t *b = calloc(((g_pg_hi - g_pg_lo) >> PBLK_SHIFT) + 1, sizeof *b); if (!b) return 0;
        atomic_store_explicit(&g_pblk, b, memory_order_release);
    }
    atomic_fetch_add(&g_snap_reads, 1);
    uint64_t g0 = atomic_load_explicit(&g_pgen, memory_order_acquire);
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) { atomic_fetch_add(&g_snap_reads, 1); return 0; }
    char iobuf[32768]; setvbuf(f, iobuf, _IOFBF, sizeof iobuf);
    char ln[512]; int err = 0, ok = 1; g_snap.n = 0;
    while (maps_line(f, ln, sizeof ln, &err)) {
        unsigned long a, b; int p;
        if (!maps_parse_line(ln, &a, &b, &p) || b <= g_pg_lo) continue;
        if (a >= g_pg_hi) break;
        if (g_snap.n && g_snap.r[g_snap.n - 1].prot == p && g_snap.r[g_snap.n - 1].hi == a) { g_snap.r[g_snap.n - 1].hi = b; continue; }
        if (g_snap.n == g_snap.cap) { int nc = g_snap.cap ? 2 * g_snap.cap : 4096; prun *nr = realloc(g_snap.r, (size_t)nc * sizeof *nr); if (!nr) { ok = 0; break; } g_snap.r = nr; g_snap.cap = nc; }
        g_snap.r[g_snap.n++] = (prun){a, b, p};
    }
    fclose(f);
    atomic_fetch_add(&g_snap_reads, 1);
    if (!ok || err) { g_snap.n = 0; return 0; }   // a truncated snapshot would answer "unmapped" for the rest (and the copy would zero those bytes)
    // A mark of generation g <= g0 took its number before g0 was loaded, after its call (prot_mark runs after the system call; the fetch_add and this acquire load are
    // ordered on g_pgen), so the text read after the load already shows that change: only marks above g0 make the snapshot stale. (With g0 itself the bound, the mark
    // that took g0 made every snapshot read right after it stale: a second read for nothing.)
    g_snap.gen = g0 + 1; g_snap.ok = 1;
    return 1;
}
static int snap_valid(uintptr_t lo, uintptr_t hi) {   // no block of [lo, hi) changed since the snapshot began (marked g_snap.gen or later)
    _Atomic uint64_t *b = atomic_load_explicit(&g_pblk, memory_order_acquire);
    if (!g_snap.ok || !b || lo < g_pg_lo || hi > g_pg_hi) return 0;
    for (uintptr_t x = lo; x < hi; x = ((x >> PBLK_SHIFT) + 1) << PBLK_SHIFT) if (atomic_load_explicit(&b[(x - g_pg_lo) >> PBLK_SHIFT], memory_order_acquire) >= g_snap.gen) return 0;
    return 1;
}
static int snap_runs(uintptr_t lo, uintptr_t hi, prun *out, int max) {   // [lo, hi) from the snapshot; 0 = more than max runs
    int a = 0, z = g_snap.n;   // the first run ending after lo
    while (a < z) { int m = (a + z) / 2; if (g_snap.r[m].hi <= lo) a = m + 1; else z = m; }
    int n = 0; uintptr_t at = lo;
    for (int i = a; i < g_snap.n && at < hi; i++) {
        const prun *r = &g_snap.r[i]; if (r->lo >= hi) break;
        if (r->lo > at) { if (n == max) return 0; out[n++] = (prun){at, r->lo, -1}; at = r->lo; }
        uintptr_t e = r->hi < hi ? r->hi : hi;
        if (n && out[n - 1].prot == r->prot && out[n - 1].hi == at) out[n - 1].hi = e; else { if (n == max) return 0; out[n++] = (prun){at, e, r->prot}; }
        at = e;
    }
    if (at < hi) { if (n == max) return 0; out[n++] = (prun){at, hi, -1}; }
    return n;
}
// DM_VK_MAPS_KEEP=1 (read once; default 0): one read of the text for the run, and every change since in g_ov. Checked against the text: the first 16 answers, then every 4096th;
// one that differs turns this off for the run ([RED]) and the snapshots above answer again. -1 = not on
static _Atomic int g_keep = -1;   // -1 not looked at, 0 off, 1 on
static pthread_mutex_t g_keepmu = PTHREAD_MUTEX_INITIALIZER;
static int keep_start(void) {
    pthread_mutex_lock(&g_keepmu);
    if (atomic_load(&g_keep) < 0) {
        int on = VKA_ENV("DM_VK_MAPS_KEEP", 0) != 0 && VKA_ENV("DM_VK_MAPS_CACHE", 1); uint8_t *gb = NULL; size_t gs = 0; void svc_guest_range(uint8_t **base, size_t *size);
        if (on) { svc_guest_range(&gb, &gs); on = gb && gs; }
        if (on) {   // the bytes first, then the read: a change made meanwhile is in both, or in the bytes, which win
            g_ov.lo = (uintptr_t)gb & ~(uintptr_t)4095; g_ov.hi = (uintptr_t)gb + gs; g_ov.pg = (uintptr_t)sysconf(_SC_PAGESIZE); size_t n = ((g_ov.hi - g_ov.lo) >> 12) + 1;
            long m = syscall(__NR_mmap, NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
            if (m == -1) on = 0; else atomic_store_explicit(&g_ov.b, (_Atomic uint8_t *)m, memory_order_release);
        }
        if (on) { pthread_mutex_lock(&g_snapmu); uint64_t t = mono_ns(); on = snap_read(); t = mono_ns() - t; pthread_mutex_unlock(&g_snapmu);
            if (on) VLOG("placed memory: protections from one read of the text (%d runs in %.1f ms) and what the host changes after it (DM_VK_MAPS_KEEP)", g_snap.n, t / 1e6);
            else VLOG("placed memory: the text of the memory maps could not be read: DM_VK_MAPS_KEEP is off"); }
        atomic_store(&g_keep, on);
    }
    pthread_mutex_unlock(&g_keepmu);
    return atomic_load(&g_keep);
}
static int keep_runs(uintptr_t lo, uintptr_t hi, prun *out, int max, int *ask) {   // (the lock: a [RED] on another thread hands g_snap back to the reads above)
    pthread_mutex_lock(&g_snapmu); int n = vkpl_runs(&g_ov, lo, hi, out, max, snap_runs, ask); pthread_mutex_unlock(&g_snapmu); return n; }
static int prot_runs_keep(uintptr_t lo, uintptr_t hi, prun *out, int max) {
    static _Atomic uint64_t nuse, nask; int ask, n = keep_runs(lo, hi, out, max, &ask); uint64_t k = atomic_fetch_add(&nuse, 1) + 1;
    if (ask) { n = prot_runs_text(lo, hi, out, max); if (n) vkpl_told(&g_ov, out, n); atomic_fetch_add(&nask, 1); }
    else if (k <= 16 || !(k & 4095)) {
        prun o2[MAXRUN_]; int n2 = 0, d = 0, differs = 0;
        for (int pass = 0; pass < 4; pass++) {   // (another thread's call can be in the text before its byte: looked at again)
            if (pass) { struct timespec ts = {0, 50000}; nanosleep(&ts, NULL); n = keep_runs(lo, hi, out, max, &ask); if (ask) break; }
            n2 = prot_runs_text(lo, hi, o2, MAXRUN_); d = 0; while (d < n && d < n2 && out[d].lo == o2[d].lo && out[d].hi == o2[d].hi && out[d].prot == o2[d].prot) d++;
            differs = n2 && (d < n || d < n2); if (!differs) break;
        }
        if (ask || differs) {
            if (differs && !ask) { atomic_store(&g_keep, 0);
                VRED("placed memory: the kept protections of %#lx-%#lx (%d runs) differ from /proc/self/maps (%d runs) from run %d on: kept %#lx-%#lx prot %d, text %#lx-%#lx prot %d; DM_VK_MAPS_KEEP is off from now on",
                     (unsigned long)lo, (unsigned long)hi, n, n2, d, d < n ? (unsigned long)out[d].lo : 0ul, d < n ? (unsigned long)out[d].hi : 0ul, d < n ? out[d].prot : -2,
                     d < n2 ? (unsigned long)o2[d].lo : 0ul, d < n2 ? (unsigned long)o2[d].hi : 0ul, d < n2 ? o2[d].prot : -2); }
            n = prot_runs_text(lo, hi, out, max);
        }
    }
    if (k == 64 || !(k & 1023)) VLOG("placed memory: protections kept since one read of the text: %llu answers, %llu of them asked again", (unsigned long long)k, (unsigned long long)atomic_load(&nask));
    return n;
}
static int prot_runs(uintptr_t lo, uintptr_t hi, prun *out, int max) {
    int keep = atomic_load(&g_keep); if (keep < 0) keep = keep_start();
    if (keep) return prot_runs_keep(lo, hi, out, max);
    if (!VKA_ENV("DM_VK_MAPS_CACHE", 1)) return prot_runs_text(lo, hi, out, max);
    pthread_mutex_lock(&g_snapmu);
    static uint64_t nuse, nread, nhit; static int nfail;
    if (g_snap.off) { pthread_mutex_unlock(&g_snapmu); return prot_runs_text(lo, hi, out, max); }
    int hit = 1;
    if (!snap_valid(lo, hi)) {
        uint64_t rt0 = mono_ns(); int rd = snap_read(); g_snap_ns += mono_ns() - rt0;
        if (rd) nfail = 0;
        else if (++nfail >= 8) { g_snap.off = 1; VRED("placed memory: the protections snapshot could not be read 8 times in a row: read from the text from now on"); }   // (else every answer reads the text twice)
        if (!rd || !snap_valid(lo, hi)) { pthread_mutex_unlock(&g_snapmu); return prot_runs_text(lo, hi, out, max); }
        nread++; hit = 0;
    }
    int n = snap_runs(lo, hi, out, max); nuse++;
    // The check against the text, on hits only (a fresh read cannot be stale): the first 16, then every 1024th. A difference is looked at up to 3 more times, 50 us apart:
    // another thread's call can be in the text before its mark (nvn_dirty's mprotect, then prot_mark); a later look finds it marked (snap_valid fails), which is no fault
    if (hit && (++nhit <= 16 || !(nhit & 1023))) {
        prun o2[MAXRUN_]; int n2 = 0, d = 0, differs = 0;
        for (int pass = 0; pass < 4; pass++) {
            if (pass) { struct timespec ts = {0, 50000}; nanosleep(&ts, NULL); }
            n2 = prot_runs_text(lo, hi, o2, MAXRUN_);
            d = 0; while (d < n && d < n2 && out[d].lo == o2[d].lo && out[d].hi == o2[d].hi && out[d].prot == o2[d].prot) d++;   // the first run that differs (by field: prun has padding)
            differs = n2 && (d < n || d < n2);
            if (!differs || !snap_valid(lo, hi)) break;
        }
        if (differs && !snap_valid(lo, hi)) { memcpy(out, o2, (size_t)n2 * sizeof *out); n = n2; }   // changed meanwhile: the text's answer
        else if (differs) {
            g_snap.off = 1;
            VRED("placed memory: the protections snapshot of %#lx-%#lx (%d runs) differs from /proc/self/maps (%d runs) from run %d on: snapshot %#lx-%#lx prot %d, text %#lx-%#lx prot %d; read from the text from now on",
                 (unsigned long)lo, (unsigned long)hi, n, n2, d, d < n ? (unsigned long)out[d].lo : 0ul, d < n ? (unsigned long)out[d].hi : 0ul, d < n ? out[d].prot : -2,
                 d < n2 ? (unsigned long)o2[d].lo : 0ul, d < n2 ? (unsigned long)o2[d].hi : 0ul, d < n2 ? o2[d].prot : -2);
            memcpy(out, o2, (size_t)n2 * sizeof *out); n = n2;
        }
    }
    if (nuse == 64 || !(nuse & 4095)) VLOG("placed memory: protections from the snapshot, %llu reads of the text for %llu answers (%llu hits)", (unsigned long long)nread, (unsigned long long)nuse, (unsigned long long)nhit);
    pthread_mutex_unlock(&g_snapmu);
    return n;
}
static int prot_runs_text(uintptr_t lo, uintptr_t hi, prun *out, int max) {
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) return 0;
    char iobuf[32768]; setvbuf(f, iobuf, _IOFBF, sizeof iobuf);
    char ln[512]; int n = 0, err = 0; uintptr_t at = lo;
    while (at < hi && maps_line(f, ln, sizeof ln, &err)) {
        g_maps_lines++;
        unsigned long a, b; int p;
        if (!maps_parse_line(ln, &a, &b, &p) || b <= at) continue;
        if (a >= hi) break;
        if (a > at) { if (n == max) break; out[n++] = (prun){at, a, -1}; at = a; }
        uintptr_t e = b < hi ? b : hi;
        if (n && out[n - 1].prot == p && out[n - 1].hi == at) out[n - 1].hi = e; else { if (n == max) break; out[n++] = (prun){at, e, p}; }
        at = e;
    }
    fclose(f);
    if (err) return 0;
    if (at < hi && n < max) out[n++] = (prun){at, hi, -1};
    return at >= hi || (n && out[n - 1].hi == hi) ? n : 0;
}

// The swap's protection changes (sw_mprotect: unmarked, failures noted). A swap maps its whole range read-write, so it leaves the range as a snapshot has it only when every
// run was mapped (no -1 run, which the new map fills) and the runs were read at all (prot_known)
static void prot_apply(const prun *r, int n) { for (int i = 0; i < n; i++) if (r[i].prot >= 0 && r[i].prot != (PROT_READ | PROT_WRITE)) sw_mprotect(r[i].lo, r[i].hi - r[i].lo, r[i].prot); }
static void prot_readonly(const prun *r, int n) { for (int i = 0; i < n; i++) if (r[i].prot >= 0 && (r[i].prot & PROT_WRITE)) sw_mprotect(r[i].lo, r[i].hi - r[i].lo, r[i].prot & ~PROT_WRITE); }
// Place and unplace read the runs before swap_begin and put them back at the end, so a protection the dirty tracker (nvn_dirty.c) changed in the range in between would be
// undone (a page it unprotected made read-only again: state NONE, read-only, a writer spins; one it protected made writable: its writes missed). Placing, the tracker is
// held over the range (nvn_dirty_hold: its protected pages released, none protected until the swap ends), since a pool is placed when the GPU first gets an address in it
// (mtl_pool_need), and its textures may be tracked by then. Unplace swaps only segments no pool references, and hle_nvn.c removes a pool's tracked range before
// mtl_pool_del (unplace waits for fences, so it may not hold the tracker: the replay thread protects pages). Open (narrow): vka_mem_release over a live pool (a game
// error, [RED] there) and the guest's permission SVCs on pool memory
static int prot_known(prun *r, int *n, uintptr_t lo, uintptr_t hi) {   // 1 = the runs were read and all are mapped; with none read, [lo, hi) read-write is assumed (0)
    if (!*n) { r[0] = (prun){lo, hi, PROT_READ | PROT_WRITE}; *n = 1; return 0; }
    for (int i = 0; i < *n; i++) if (r[i].prot < 0) return 0;
    return 1;
}

// ---------- Placing and giving back ----------
static VkBuffer seg_buffer_f(VkDeviceSize n, VkBufferCreateFlags fl) {
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = fl, .size = n,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT | (V.bda ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0)};
    VkBuffer b = VK_NULL_HANDLE; VkResult r = vk.vkCreateBuffer(V.dev, &bi, NULL, &b);
    return r ? VK_NULL_HANDLE : b;
}
static VkBuffer seg_buffer(VkDeviceSize n) { return seg_buffer_f(n, 0); }

// ---------- The flat window (DM_VK_GMEM_FLAT=1) ----------
// Sparse buffers over the guest block's span (one a window of maxBufferSize, at most 4 GiB), at whatever GPU address the driver gives them, with every placed segment's
// memory bound into them at (its address - the window's start). Raw global memory's table (vka_draw.c gmem_map) then holds one entry a window instead of one a segment:
// every lookup the library's shaders make (the 2 MiB hint, the fine hint, the page map, the kept slots) finds its window at once, where 1,800-5,900 small segments sent
// most of them into the 13-step search (the grass and plant task shaders: about 16 ms of the fishing pond's frame, docs/reference/memory.md). An address in no placed
// segment reads 0 (residencyNonResidentStrict), as the sink gave before. Binds go through the sparse queue (vka_sparse.c: before the next submission, which waits for
// them); a segment given back, or the parts of a join, are unbound and the unbind waited for before their memory is freed (bound, the kernel driver keeps memory, and an
// own-address range taken, after vkFreeMemory, and binds over memory freed so lost the device: build 464). Measured parts
// (build 463, `address probe F`): 4 GiB buffers, 4 KiB granularity, every segment on it, bound bytes read by the GPU, unbound ones zeros
enum { FLATW_MAX = 8 };
static int g_flatw, g_flatw_mode; static int g_flatw_n; static uint64_t g_flatw_base, g_flatw_end, g_flatw_win, g_flatw_bda[FLATW_MAX]; static VkBuffer g_flatw_buf[FLATW_MAX];
static _Atomic uint64_t g_flatw_binds, g_flatw_unbinds, g_flatw_bytes, g_flatw_fail;
static pthread_once_t g_flatw_once = PTHREAD_ONCE_INIT;
// The table's form for the replayed vertex shaders (builds 475-476, DM_VK_GMEM_FLAT_ONE, read once: 0 off, 1 the best form, default; 2 by window). Their kept slots'
// checks cost about 30 instructions a raw load, most of Ocarina of Time's character vertex shaders' cost (docs/reference/shaders.md "Raw global memory loads read
// through kept entries and replayed"); with the flat window an address only needs its window's delta. Every window is a whole one (the last too: sparse address
// space only). 1, one delta: the windows at consecutive GPU addresses (in the order made, or sorted, guest window i then on the i-th lowest), so the table is one
// entry over the whole block. 2, by window: else, with a 4 GiB-aligned block of 4 GiB windows (at most 8), the table's entries the windows in order, each a whole
// 4 GiB. The replayed modules' dm_gmem_flat is set to it (vka_spv_replay_flat). By window was slower than the slots it replaces (build 476, AYN Thor Max, Turnip, 720p
// Fast, the same busy spot profiled: the main pass 38.8 us a draw against 31.4, most character vertex shaders 10-35 % slower a vertex: three table words a raw
// load cost more than the slots' checks in registers), so since build 477 it is only taken with DM_VK_GMEM_FLAT_ONE=2. Build 475 asked the driver for consecutive addresses instead (bufferDeviceAddress
// CaptureReplay): Turnip on KGSL refused a sparse buffer there (VK_ERROR_OUT_OF_DEVICE_MEMORY, AYN Thor Max, 2026-12-02), so the driver's own are taken as they are
static int flatw_consecutive(int n, uint64_t win) { for (int i = 1; i < n; i++) if (g_flatw_bda[i] != g_flatw_bda[0] + (uint64_t)i * win) return 0; return 1; }
static void flatw_choose_mode(int n, uint64_t win) {
    int want = VKA_ENV("DM_VK_GMEM_FLAT_ONE", 1); if (want <= 0) return;
    char was[240]; int o = 0; for (int i = 0; i < n && o < (int)sizeof was - 24; i++) o += snprintf(was + o, sizeof was - o, "%s%#llx", i ? ", " : "", (unsigned long long)g_flatw_bda[i]);
    if (want == 1 && !flatw_consecutive(n, win)) {   // sorted by address: guest window i on the i-th lowest
        for (int i = 1; i < n; i++) for (int j = i; j > 0 && g_flatw_bda[j - 1] > g_flatw_bda[j]; j--) {
            uint64_t t = g_flatw_bda[j]; g_flatw_bda[j] = g_flatw_bda[j - 1]; g_flatw_bda[j - 1] = t; VkBuffer b = g_flatw_buf[j]; g_flatw_buf[j] = g_flatw_buf[j - 1]; g_flatw_buf[j - 1] = b;
        }
    }
    if (want == 1 && flatw_consecutive(n, win)) g_flatw_mode = 1;
    else if (want == 2 && !(g_flatw_base & 0xffffffffull) && win == (1ull << 32) && n <= 8) g_flatw_mode = 2;   // (by window only when asked: slower than the slots, below)
    VLOG("DM_VK_GMEM_FLAT: the windows at GPU addresses %s: %s", was, g_flatw_mode == 1 ? "consecutive, one delta (the table one entry over the block)"
         : g_flatw_mode == 2 ? "not consecutive: the table one entry a whole 4 GiB window, read by window (DM_VK_GMEM_FLAT_ONE=2)" : "not consecutive: the kept slots (DM_VK_GMEM_FLAT_ONE=2: by window)");
}
static void flatw_init(void) {
    if (!VKA_ENV("DM_VK_GMEM_FLAT", 0)) return;
    uint8_t *gb = NULL; size_t gs = 0; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    if (!V.sparse_buf || !V.bda || !gb || !gs) { VRED("DM_VK_GMEM_FLAT=1: no flat window (%s): raw global memory's table as before", !V.sparse_buf ? "no sparse residency buffers with aliasing and strict reads" : !V.bda ? "no buffer device address" : "no guest block"); return; }
    VkPhysicalDeviceMaintenance4Properties m4 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &m4};
    vk.vkGetPhysicalDeviceProperties2(V.pd, &p2);
    uint64_t win = 1ull << 32; if (m4.maxBufferSize && m4.maxBufferSize < win) win = m4.maxBufferSize & ~(uint64_t)0xfffff;
    int n = (int)((gs + win - 1) / win);
    // (build 518) DM_VK_GMEM_FLAT_BIG=1 (read once, off): one sparse buffer over the whole block instead of windows of maxBufferSize, so the table is one entry and the
    // replayed vertex shaders read every raw load at one delta (dm_gmem_flat 1), with no lookup in their preamble. Turnip sets maxBufferSize to 4 GiB but makes a sparse
    // buffer of any size (KGSL_MEMFLAGS_VBO, a 64-bit size): the kernel gave the five 4 GiB windows of 2026-12-06's run (AYN Thor Max) addresses 4 GiB + 32 MiB apart,
    // never consecutive. A refusal (or an address space smaller than the block) falls back to the windows
    if (n > 1 && VKA_ENV("DM_VK_GMEM_FLAT_BIG", 0)) {
        uint64_t big = ((uint64_t)gs + (2ull << 20) - 1) & ~((2ull << 20) - 1), space = V.props.limits.sparseAddressSpaceSize;
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT | VK_BUFFER_CREATE_SPARSE_ALIASED_BIT,
                                 .size = big, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
        VkBuffer b = VK_NULL_HANDLE; VkResult r = space && space < big ? VK_ERROR_OUT_OF_DEVICE_MEMORY : vk.vkCreateBuffer(V.dev, &bi, NULL, &b);
        VkMemoryRequirements mr = {0}; if (!r) vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
        if (!r && mr.alignment <= 4096 && V.guest_type != UINT32_MAX && (mr.memoryTypeBits >> V.guest_type & 1)) {
            VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b};
            g_flatw_buf[0] = b; g_flatw_bda[0] = vk.vkGetBufferDeviceAddress(V.dev, &bai);
            g_flatw_n = 1; g_flatw_win = big; g_flatw_base = (uintptr_t)gb; g_flatw_end = (uintptr_t)gb + gs; g_flatw = 1;
            flatw_choose_mode(1, big);
            VLOG("DM_VK_GMEM_FLAT_BIG=1: one sparse buffer of %llu MiB over the guest block %#llx-%#llx at GPU address %#llx (maxBufferSize %llu MiB, sparse address space %llu MiB); raw global memory's table holds %s",
                 (unsigned long long)(big >> 20), (unsigned long long)g_flatw_base, (unsigned long long)g_flatw_end, (unsigned long long)g_flatw_bda[0], (unsigned long long)(m4.maxBufferSize >> 20),
                 (unsigned long long)(space >> 20), g_flatw_mode == 1 ? "one entry over the whole block, read at one delta by the replayed vertex shaders" : "it (DM_VK_GMEM_FLAT_ONE=0: the kept slots)");
            return;
        }
        VRED("DM_VK_GMEM_FLAT_BIG=1: one sparse buffer of %llu MiB over the guest block not made (%d, alignment %llu, memory types %#x, sparse address space %llu MiB): %d windows of %llu MiB",
             (unsigned long long)(big >> 20), r, (unsigned long long)mr.alignment, mr.memoryTypeBits, (unsigned long long)(space >> 20), n, (unsigned long long)(win >> 20));
        if (b) vk.vkDestroyBuffer(V.dev, b, NULL);
    }
    if (n > FLATW_MAX || win < (64ull << 20)) { VRED("DM_VK_GMEM_FLAT=1: the guest block (%zu MiB) takes %d windows of %llu MiB: more than %d (raw global memory's table as before)", gs >> 20, n, (unsigned long long)(win >> 20), FLATW_MAX); return; }
    for (int i = 0; i < n; i++) {
        uint64_t sz = win;   // every window whole, the last too (since build 476: sparse address space only; the replay's by-window form reads a whole 4 GiB a window)
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT | VK_BUFFER_CREATE_SPARSE_ALIASED_BIT,
                                 .size = sz, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
        VkResult r = vk.vkCreateBuffer(V.dev, &bi, NULL, &g_flatw_buf[i]);
        VkMemoryRequirements mr = {0}; if (!r) vk.vkGetBufferMemoryRequirements(V.dev, g_flatw_buf[i], &mr);
        if (r || mr.alignment > 4096 || V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1)) {
            VRED("DM_VK_GMEM_FLAT=1: window %d of %d not made (%d, alignment %llu, memory types %#x): raw global memory's table as before", i, n, r, (unsigned long long)mr.alignment, mr.memoryTypeBits);
            for (int j = 0; j <= i; j++) if (g_flatw_buf[j]) { vk.vkDestroyBuffer(V.dev, g_flatw_buf[j], NULL); g_flatw_buf[j] = VK_NULL_HANDLE; }
            return;
        }
        VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = g_flatw_buf[i]}; g_flatw_bda[i] = vk.vkGetBufferDeviceAddress(V.dev, &bai);
    }
    g_flatw_n = n; g_flatw_win = win; g_flatw_base = (uintptr_t)gb; g_flatw_end = (uintptr_t)gb + gs; g_flatw = 1;
    flatw_choose_mode(n, win);
    if (g_flatw) VLOG("DM_VK_GMEM_FLAT=1: the flat window: %d sparse buffers of %llu MiB over the guest block %#llx-%#llx (the first at GPU address %#llx); raw global memory's table holds %s",
         n, (unsigned long long)(win >> 20), (unsigned long long)g_flatw_base, (unsigned long long)g_flatw_end, (unsigned long long)g_flatw_bda[0],
         g_flatw_mode == 1 ? "one entry over the whole block, read at one delta by the replayed vertex shaders with no slot checks (dm_gmem_flat 1; DM_VK_GMEM_FLAT_ONE=0: the slots)"
         : g_flatw_mode == 2 ? "them, one entry each, read by window by the replayed vertex shaders with no slot checks (dm_gmem_flat 2; DM_VK_GMEM_FLAT_ONE=0: the slots)" : "them, one entry each");
}
int vka_flat_on(void) { pthread_once(&g_flatw_once, flatw_init); return g_flatw; }
// [lo, hi) of the window bound to m from its start (m NULL: unbound), queued (vks_buf_bind). Ranges outside the guest block are not in the window. An exported alias's
// memory (vka_fd_alias.h) is a dedicated allocation of its own buffer, which Vulkan does not let another resource bind: such a segment is not bound, so the shaders read
// zeros there; on a driver without placed maps the flat window wants DM_VK_PLACE_OWN (pools at their own address are plain allocations of the guest type)
static _Atomic uint64_t g_flatw_alias;
static void flatw_bind(uintptr_t lo, uintptr_t hi, VkDeviceMemory m, int fd_alias) {
    if (!vka_flat_on() || lo < g_flatw_base || hi > g_flatw_end || hi <= lo) return;
    if (m && fd_alias) {
        if (!atomic_fetch_add(&g_flatw_alias, 1)) VRED("DM_VK_GMEM_FLAT: pool memory %#lx+%#lx is an exported alias, which the flat window cannot bind: shaders read zeros there (on this driver run with DM_VK_PLACE_OWN=1 and DM_GUEST_BASE=3000000000)", (unsigned long)lo, (unsigned long)(hi - lo));
        return;
    }
    for (uint64_t a = lo; a < hi;) {
        int i = (int)((a - g_flatw_base) / g_flatw_win); uint64_t ws = g_flatw_base + (uint64_t)i * g_flatw_win, we = ws + g_flatw_win, e = hi < we ? hi : we;
        if (!vks_buf_bind(g_flatw_buf[i], a - ws, e - a, m, a - lo)) atomic_fetch_add(&g_flatw_fail, 1);
        a = e;
    }
    if (m) { atomic_fetch_add(&g_flatw_binds, 1); atomic_fetch_add(&g_flatw_bytes, hi - lo); }
    else { atomic_fetch_add(&g_flatw_unbinds, 1); atomic_fetch_sub(&g_flatw_bytes, hi - lo); }
}
int vka_flat_mode(void) { return vka_flat_on() ? g_flatw_mode : 0; }
int vka_mem_flat(uint64_t *lo, uint64_t *hi, uint64_t *bda, int max) {
    if (!vka_flat_on()) return 0;
    if (g_flatw_mode == 1 && max > 0) { lo[0] = g_flatw_base; hi[0] = g_flatw_end; bda[0] = g_flatw_bda[0]; return 1; }   // one entry: the whole block, one delta
    int n = 0;
    for (int i = 0; i < g_flatw_n && n < max; i++, n++) {   // (by window, 2: the last a whole window too, as its buffer)
        lo[n] = g_flatw_base + (uint64_t)i * g_flatw_win; hi[n] = i + 1 < g_flatw_n || g_flatw_mode == 2 ? lo[n] + g_flatw_win : g_flatw_end; bda[n] = g_flatw_bda[i];
    }
    return n;
}
static const char *flatw_line(void) {   // for the placements' line
    static char b[160]; if (!g_flatw) return "";
    snprintf(b, sizeof b, "; flat window: %llu binds, %llu unbinds, %.0f MiB bound%s; %llu exported aliases not bound", (unsigned long long)atomic_load(&g_flatw_binds), (unsigned long long)atomic_load(&g_flatw_unbinds),
             atomic_load(&g_flatw_bytes) / 1048576.0, atomic_load(&g_flatw_fail) ? ", some binds not queued (no memory)" : "", (unsigned long long)atomic_load(&g_flatw_alias));
    return b;
}
static void copy_readable(uint8_t *to, uintptr_t lo, const prun *r, int n);
// ---------- Pools at the game's own address (DM_VK_PLACE_OWN=1) ----------
// A placed pool's memory is made at the game's address itself (bufferDeviceAddressCaptureReplay with the address as the opaque capture address): Turnip over KGSL maps
// such memory at that address (MAP_FIXED_NOREPLACE, KGSL_MEMFLAGS_USE_CPU_MAP) and its GPU address is its CPU map, so the pool's GPU address is the game's own
// (docs/reference/memory.md "Buffers at a chosen GPU address on KGSL only inside its shared window"). The range must be free when the memory is made, so the
// swap copies the bytes aside, gives the range up, makes the memory there and copies them back; a refusal puts anonymous pages with the bytes back, and the
// placement goes on the placed-map way. Only inside KGSL's window (64-256 GiB on the Thor Max): the guest block must lie there (DM_GUEST_BASE=3000000000).
// Shaders still read through the pool table (the segment's bda is its address): this only makes the addresses the game's; reading them directly is the next step.
// After OWN_GIVE_UP refusals in a row with none made, the run stops asking. Counted in the placements' line
enum { OWN_GIVE_UP = 32 };
static int g_own_on = -1, g_own_row; static uint64_t g_own_n, g_own_bytes, g_own_refused, g_own_join; static VkResult g_own_last;
static int own_on(void) {   // (caller holds g_pl)
    if (g_own_on < 0) {
        // (on a driver without placed maps the pools are exported aliases, vka_fd_alias.h: a refused own address falls back to that, as to the placed map elsewhere)
        g_own_on = VKA_ENV("DM_VK_PLACE_OWN", 0) && V.addr_cr > 0 && V.bda && (V.placed || V.fd_alias);
        if (VKA_ENV("DM_VK_PLACE_OWN", 0)) VLOG("DM_VK_PLACE_OWN=1: pools %s", g_own_on ? (V.fd_alias ? "are made at the game's own address where the driver takes it (capture-replay; refused: an exported alias as before)" :
                                                                                         "are made at the game's own address where the driver takes it (capture-replay; refused: a placed map as before)") :
                                               V.addr_cr < 0 ? "stay as before: the device has no bufferDeviceAddressCaptureReplay" : "stay as before: no buffer device address");
    }
    return g_own_on > 0;
}
static uint64_t g_mv_n, g_mv_bytes, g_mv_ns[4], g_mv_helpers, g_mv_away, g_mv_not;   // (caller holds g_pl) moves; the ns: listed, moved aside, made, copied back
// For the placements' line: how many were made at the game's own address ("" when the mode is off)
static const char *own_line(void) {
    static char b[420]; if (g_own_on < 0 || (!g_own_n && !g_own_refused)) return "";
    snprintf(b, sizeof b, "; at the game's own address %llu (%.0f MiB; %llu joins), refused %llu (the last %d)%s", (unsigned long long)g_own_n, g_own_bytes / 1048576.0,
             (unsigned long long)g_own_join, (unsigned long long)g_own_refused, g_own_last, g_own_on ? "" : ", stopped asking");
    size_t k = strlen(b);
    if (g_mv_n || g_mv_not) snprintf(b + k, sizeof b - k, "; %llu of them moved, not copied, aside (%.0f MiB: listed %.0f ms, moved %.0f, made %.0f, copied back %.0f with %.1f helpers; %llu pieces refused, %llu pools not tried)", (unsigned long long)g_mv_n,
                                      g_mv_bytes / 1048576.0, g_mv_ns[0] / 1e6, g_mv_ns[1] / 1e6, g_mv_ns[2] / 1e6, g_mv_ns[3] / 1e6, g_mv_n ? (double)g_mv_helpers / g_mv_n : 0.0, (unsigned long long)g_mv_away, (unsigned long long)g_mv_not);
    return b;
}
static void own_note(int made, VkResult r, uintptr_t lo, size_t n) {   // (caller holds g_pl; no log line inside a swap: called after it)
    if (made) { g_own_row = 0; if (!g_own_n++) VLOG("pool memory %#lx+%#zx: made at the game's own address (its GPU address is %#lx)", (unsigned long)lo, n, (unsigned long)lo); g_own_bytes += n; return; }
    g_own_refused++; g_own_last = r;
    if (g_own_refused <= 4) VLOG("pool memory %#lx+%#zx: the game's own address refused (%d): placed as before", (unsigned long)lo, n, r);
    if (!g_own_n && ++g_own_row >= OWN_GIVE_UP) { g_own_on = 0; VRED("DM_VK_PLACE_OWN: %d pools refused their own address in a row and none was made (the last %d): the run stops asking (is the guest block inside the driver's window? DM_GUEST_BASE)", g_own_row, r); }
}
// Memory of n bytes at lo itself, with a buffer over it (s->mem, s->buf, s->bda = lo, s->own = 1); the range must be free. Its CPU map is lo (checked). VK_SUCCESS or the refusal
static VkResult own_alloc(uintptr_t lo, VkDeviceSize n, seg_t *s) {
    VkBuffer b = seg_buffer_f(n, VK_BUFFER_CREATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT); if (!b) return VK_ERROR_INITIALIZATION_FAILED;
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1) || mr.size != n) { vk.vkDestroyBuffer(V.dev, b, NULL); return VK_ERROR_FEATURE_NOT_PRESENT; }   // (a larger size would map past the range)
    VkMemoryOpaqueCaptureAddressAllocateInfo mo = {VK_STRUCTURE_TYPE_MEMORY_OPAQUE_CAPTURE_ADDRESS_ALLOCATE_INFO, .opaqueCaptureAddress = lo};
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .pNext = &mo, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT | VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &af, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
    VkDeviceMemory m = VK_NULL_HANDLE; VkResult r = vk.vkAllocateMemory(V.dev, &ai, NULL, &m);
    if (r) { vk.vkDestroyBuffer(V.dev, b, NULL); return r; }
    vk.vkBindBufferMemory(V.dev, b, m, 0);
    VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b}; VkDeviceAddress bda = vk.vkGetBufferDeviceAddress(V.dev, &bai);
    void *p = NULL; r = vk.vkMapMemory(V.dev, m, 0, VK_WHOLE_SIZE, 0, &p);   // (stays mapped: the driver's map of such memory is fixed for its life)
    if (r || p != (void *)lo || bda != lo) { if (!r) vk.vkUnmapMemory(V.dev, m); vk.vkDestroyBuffer(V.dev, b, NULL); vk.vkFreeMemory(V.dev, m, NULL); return r ? r : VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS; }
    s->mem = m; s->buf = b; s->bda = bda; s->own = 1;
    return VK_SUCCESS;
}
// Inside a swap (its range read-only): [lo, lo + n) made at its own address with its bytes (the readable runs of pr; the rest zero, as a placed map has them). 1 = made;
// 0 = refused, the range anonymous pages again with the bytes (read-write: the caller puts the protections back). *r: the refusal
// DM_VK_PLACE_MOVE (live; default 1; 0: copied aside and back by the one thread, as before 2.0.733): 4 MiB and more are moved aside and copied back by up to 4 threads (vka_aside.h).
// No log line inside a swap: the times are in the placements' line. 1 = made, 0 = refused (as place_own), -1 = not tried or given up with the range as it was
enum { OWN_MOVE_MIN = 4 << 20, OWN_PIECES = 512 };
static int maps_pieces(uintptr_t lo, uintptr_t hi, vkas_piece *out, int max) {   // the mappings of [lo, hi) one by one, end to end; 0 = not read, or more than max
    FILE *f = fopen("/proc/self/maps", "re"); if (!f) return 0;
    char iobuf[32768]; setvbuf(f, iobuf, _IOFBF, sizeof iobuf);
    char ln[512]; int n = 0, err = 0; uintptr_t at = lo;
    while (at < hi && maps_line(f, ln, sizeof ln, &err)) {
        unsigned long a, b; int p;
        if (!maps_parse_line(ln, &a, &b, &p) || b <= at) continue;
        if (a >= hi) break;
        if (n + 3 > max) { fclose(f); return 0; }
        if (a > at) { out[n++] = (vkas_piece){at, a - at, NULL, 0}; at = a; }
        uintptr_t e = b < hi ? b : hi; out[n++] = (vkas_piece){at, e - at, p & PROT_READ ? (uint8_t *)at : NULL, 0}; at = e;
    }
    fclose(f); if (err) return 0;
    if (at < hi) out[n++] = (vkas_piece){at, hi - at, NULL, 0};
    return n;
}
static int place_own_move(uintptr_t lo, size_t n, const prun *pr, int npr, seg_t *s, VkResult *r) {
    static vkas_piece pc[OWN_PIECES];
    if (n < OWN_MOVE_MIN || !VKA_ENV("DM_VK_PLACE_MOVE", 1)) return -1;
    uint64_t t0 = mono_ns(), t1, t2, t3; vkas_set v = {.p = pc};
    if (!(v.np = maps_pieces(lo, lo + n, pc, OWN_PIECES)) || !vkas_begin(&v, lo, n)) { g_mv_not++; return -1; }
    t1 = mono_ns(); int64_t mv = vkas_aside(&v);
    if (mv < 0) {   // no pages for a piece whose move was refused: the moved ones back in place, and the old way
        for (int i = 0; i < v.np; i++) if (pc[i].at && sw_mmap_fixed(pc[i].lo, pc[i].n) != MAP_FAILED) memcpy((void *)pc[i].lo, pc[i].at, pc[i].n);
        vkas_end(&v); prot_readonly(pr, npr); g_mv_not++; return -1;
    }
    for (int i = 0; i < v.np; i++) g_mv_away += pc[i].away;
    syscall(__NR_munmap, lo, n);   // (what was not readable or refused; what moved is a hole already)
    t2 = mono_ns(); *r = own_alloc(lo, n, s); t3 = mono_ns();
    int back = *r == VK_SUCCESS; if (!back) { sw_hole_check(lo, n, 0, "pool memory at its own address"); back = sw_mmap_fixed(lo, n) != MAP_FAILED; }
    if (back) g_mv_helpers += (uint64_t)vkas_back(&v, VKAS_HELPERS);
    vkas_end(&v);
    g_mv_n++; g_mv_bytes += n; g_mv_ns[0] += t1 - t0; g_mv_ns[1] += t2 - t1; g_mv_ns[2] += t3 - t2; g_mv_ns[3] += mono_ns() - t3;
    return *r == VK_SUCCESS;
}
static int place_own(uintptr_t lo, size_t n, const prun *pr, int npr, seg_t *s, VkResult *r) {
    int mv = place_own_move(lo, n, pr, npr, s, r); if (mv >= 0) return mv;
    uint8_t *t = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (t == MAP_FAILED) { *r = VK_ERROR_OUT_OF_HOST_MEMORY; return 0; }
    copy_readable(t, lo, pr, npr);
    if (syscall(__NR_munmap, lo, n)) { munmap(t, n); *r = VK_ERROR_MEMORY_MAP_FAILED; return 0; }
    *r = own_alloc(lo, n, s);
    if (*r == VK_SUCCESS) memcpy((void *)lo, t, n);
    else { sw_hole_check(lo, n, 0, "pool memory at its own address"); if (sw_mmap_fixed(lo, n) != MAP_FAILED) memcpy((void *)lo, t, n); }
    munmap(t, n);
    return *r == VK_SUCCESS;
}
static void unmap_placed(VkDeviceMemory m) { VkMemoryUnmapInfoKHR ui = {VK_STRUCTURE_TYPE_MEMORY_UNMAP_INFO_KHR, .flags = V.unmap_reserve ? VK_MEMORY_UNMAP_RESERVE_BIT_EXT : 0, .memory = m}; vk.vkUnmapMemory2KHR(V.dev, &ui); }
// Diagnostic for the maps outside the guest block (issue #265: on Qualcomm's driver its /dev/kgsl maps there grew to 16,700, about what placed memory holds in bytes,
// several times its segments in count): whether the driver keeps the CPU map of a memory (the one a placement or a join copies through, made where the driver likes)
// after vkUnmapMemory. Its first page still mapped (msync answers 0, ENOMEM when nothing is mapped there) counts as kept. Counted, never changed: a map the driver keeps
// is the driver's to reuse. Reported in the maps thread's line ("CPU maps kept after vkUnmapMemory K of N")
static _Atomic uint64_t g_um_n, g_um_kept;
static void unmap_note(const void *p) { if (!p) return; atomic_fetch_add(&g_um_n, 1); if (!msync((void *)((uintptr_t)p & ~(uintptr_t)4095), 4096, MS_ASYNC)) atomic_fetch_add(&g_um_kept, 1); }
static void copy_readable(uint8_t *to, uintptr_t lo, const prun *r, int n) {   // the readable runs of [lo, ...) into to; the rest zero
    for (int i = 0; i < n; i++) { uint8_t *d = to + (r[i].lo - lo); size_t k = r[i].hi - r[i].lo; if (r[i].prot >= 0 && (r[i].prot & PROT_READ)) memcpy(d, (const void *)r[i].lo, k); else memset(d, 0, k); }
}

// Every page of a new placed map is faulted in at once, while the map is still one mapping. The Adreno 840's kernel driver (kgsl) fills a page of its mapping on the first
// touch, and in a mapping that mprotect has split it takes the page at the touch's distance from the start of that piece, not from the start of the allocation: after the dirty
// tracker had write-protected a texture's pages (nvn_dirty.c; each protection splits the mapping), the first touch of a page past such a split read and wrote the allocation's
// first pages instead of its own. The game's writes went to the wrong memory, the GPU read zeros where the CPU had written, and the CPU read another texture's bytes: Donkey Kong
// Bananza's textures uploaded with blocks of other textures (ASTC 5x4 storage holding 8x8 blocks, which the Adreno decodes to NaN: black cores with white bloom on lamps, rocks
// and signs; magenta and wrong colours elsewhere). A page already in the page table keeps its page through any split, so none is left to be filled later (measured with
// DM_VK_NANSCAN's placed memory test, vka_tex.c ptest). The driver's memory is committed when allocated, so this commits nothing more
// No log line here: it runs inside the swap, with the dirty tracker held (nvn_dirty_hold), and a log line takes stderr's lock, which another thread may hold while it waits
// for the tracker: the game thread's frame statistics hold it while their arguments are read (the texture counts wait for the replay's texture lock), and the replay thread
// holds that lock while it waits for the tracker (nvn_dirty_protect). Pokemon Pokopia stopped there, every thread and the log with it. prefault_line logs after the swap
static uint64_t g_pf_ns, g_pf_bytes; static int g_pf_nlog, g_pf_refused;
static void prefault_line(void) {
    static int nr; if (g_pf_refused && !nr++) VLOG("placed memory: MADV_POPULATE_READ refused (errno %d): pages touched one by one", g_pf_refused);
    if (g_pf_nlog < 4 || !(g_pf_nlog & 255)) VLOG("placed memory: %.1f MiB faulted in so far, %.1f ms", g_pf_bytes / 1048576.0, g_pf_ns / 1e6); }   // (caller holds g_pl)
static void prefault(uintptr_t lo, uintptr_t hi) {
    uint64_t t0 = mono_ns();
#ifndef MADV_POPULATE_READ
#define MADV_POPULATE_READ 22
#endif
    if (madvise((void *)lo, hi - lo, MADV_POPULATE_READ)) { g_pf_refused = errno ? errno : -1;
        for (uintptr_t a = lo; a < hi; a += 4096) (void)*(volatile const uint8_t *)a; }
    g_pf_ns += mono_ns() - t0; g_pf_bytes += hi - lo; g_pf_nlog++;
}

// The exported alias's GPU coherence, once at the first exported-alias placement (logged): vka_fd_probe checks only that the CPU sees the same bytes through the driver's
// map and the host's alias. Here the GPU fills a 64 KiB exported buffer and the CPU reads it through an alias, then the CPU writes through the alias and the GPU copies
// it into a host-visible buffer of the guest kind. A count under 16384 on either side means the alias does not see the GPU's writes (or the GPU the CPU's) without more:
// Kirby and the Forgotten Land on the Adreno 740's system driver never builds its title background (954 pipelines and 11 compute on Turnip at the title, 140 and 0
// there), as if a value the GPU writes and the game polls for never arrives (2026-11-13; open)
static void fd_alias_gpu_probe(void) {
    static int done; if (done) return; done = 1;
    const size_t n = 65536, nw = n / 4; vka_fd_memory ex; VkResult r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &ex);
    if (r) { VLOG("exported alias GPU probe: no allocation (%d)", r); return; }
    volatile uint32_t *al = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_SHARED, ex.fd, 0);
    VkBuffer sb = VK_NULL_HANDLE; VkDeviceMemory sm = VK_NULL_HANDLE; volatile uint32_t *sp = NULL; VkCommandPool cp = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE; VkFence fe = VK_NULL_HANDLE;
    int gpu_seen = -1, drv_seen = -1, cpu_seen = -1;
    if (al == MAP_FAILED) { VLOG("exported alias GPU probe: alias mmap failed (errno %d)", errno); vka_fd_destroy(&vk, V.dev, &ex); return; }
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    r = vk.vkCreateBuffer(V.dev, &bi, NULL, &sb);
    VkMemoryRequirements mr = {0}; if (!r) vk.vkGetBufferMemoryRequirements(V.dev, sb, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (!r && t == UINT32_MAX) r = VK_ERROR_FEATURE_NOT_PRESENT;
    if (!r) r = vk.vkAllocateMemory(V.dev, &ai, NULL, &sm);
    if (!r) r = vk.vkBindBufferMemory(V.dev, sb, sm, 0);
    void *spv = NULL; if (!r) r = vk.vkMapMemory(V.dev, sm, 0, VK_WHOLE_SIZE, 0, &spv); sp = spv;
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = V.qf};
    if (!r) r = vk.vkCreateCommandPool(V.dev, &pi, NULL, &cp);
    VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = cp, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    if (!r) r = vk.vkAllocateCommandBuffers(V.dev, &ca, &cb);
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (!r) r = vk.vkCreateFence(V.dev, &fi, NULL, &fe);
    for (int pass = 0; pass < 2 && !r; pass++) {   // 0: the GPU fills, the CPU reads through the alias; 1: the CPU writes through the alias, the GPU copies
        if (pass == 0) for (size_t i = 0; i < nw; i++) al[i] = 0;
        else for (size_t i = 0; i < nw; i++) { al[i] = (uint32_t)i ^ 0x3c3c5a5au; sp[i] = 0; }
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        vk.vkResetCommandBuffer(cb, 0); vk.vkBeginCommandBuffer(cb, &cbi);
        if (pass == 0) vk.vkCmdFillBuffer(cb, ex.buf, 0, n, 0xa5a5a5a5u);
        else { VkBufferCopy c = {0, 0, n}; vk.vkCmdCopyBuffer(cb, ex.buf, sb, 1, &c); }
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
        vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        vk.vkEndCommandBuffer(cb);
        VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
        vk.vkResetFences(V.dev, 1, &fe);
        pthread_mutex_lock(&V.qmu); r = vk.vkQueueSubmit(V.q, 1, &si, fe); pthread_mutex_unlock(&V.qmu);
        if (!r) r = vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, 2000000000ull);
        if (r) break;
        if (pass == 0) { gpu_seen = drv_seen = 0; const volatile uint32_t *dm = ex.mapped; for (size_t i = 0; i < nw; i++) { gpu_seen += al[i] == 0xa5a5a5a5u; drv_seen += dm[i] == 0xa5a5a5a5u; } }
        else { cpu_seen = 0; for (size_t i = 0; i < nw; i++) cpu_seen += sp[i] == ((uint32_t)i ^ 0x3c3c5a5au); }
    }
    if (r) VLOG("exported alias GPU probe: failed (%d)", r);
    else if (gpu_seen == (int)nw && cpu_seen == (int)nw) VLOG("exported alias GPU probe: coherent both ways (the GPU's writes seen through the alias, the CPU's through the alias seen by the GPU; %zu words)", nw);
    else VRED("exported alias GPU probe: NOT coherent: the GPU's writes seen through the alias in %d of %zu words (through the driver's own map %d), the CPU's writes through the alias seen by the GPU in %d",
              gpu_seen, nw, drv_seen, cpu_seen);
    if (fe) vk.vkDestroyFence(V.dev, fe, NULL);
    if (sb) vk.vkDestroyBuffer(V.dev, sb, NULL);
    if (sm) vk.vkFreeMemory(V.dev, sm, NULL);
    munmap((void *)al, n); vka_fd_destroy(&vk, V.dev, &ex);   // (the pool and its command buffer stay: one of each for the run)
}
// Place [lo, hi) (no segment overlaps it; caller holds g_pl, and g_rw for writing only under DM_VK_MEM_LOCK_WHOLE). 1 = placed, 0 = failed with the range as it was; *grow = the size the driver wants when it is larger than the range
// Where a placement's time goes (logged every 256 placements): buffer and allocation, the protections read, the copy, the maps, the prefault, the protections put back
static uint64_t g_ph[6], g_ph_n;
static __thread uint64_t t_place_bytes, t_pend_ns;   // this thread's bytes placed and time in pend_wait (mtl_pool_add's attribution: other threads place while it waits)
// The placed-map way's memory for s (its range n bytes): a buffer and an allocation of the guest type. 1 = made; 0 = not (logged; *grow set when the driver wants more)
// The placed-map way's memory for s (its range n bytes): a buffer and an allocation of the guest type. 1 = made; 0 = not (logged unless quiet: inside a swap no line
// may be logged, see prefault; *grow set when the driver wants more)
static int place_alloc(seg_t *sp, VkDeviceSize n, VkDeviceSize *grow, int quiet) {
    seg_t s = *sp; uintptr_t lo = s.lo; VkResult r;
        if (!(s.buf = seg_buffer(n))) { if (!quiet) VRED("pool memory %#lx+%#llx: vkCreateBuffer failed", (unsigned long)lo, (unsigned long long)n); return 0; }
        VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, s.buf, &mr);
        if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1)) {
            if (!quiet) VRED("pool memory %#lx+%#llx: the buffer takes types %#x, not the guest type %u", (unsigned long)lo, (unsigned long long)n, mr.memoryTypeBits, V.guest_type);
            vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0;
        }
        if (mr.size > n && !V.placed_range) { if (grow) *grow = mr.size; vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0; }   // a whole-memory map would cover bytes past the range
        VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = V.bda ? &af : NULL, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
        if ((r = vk.vkAllocateMemory(V.dev, &ai, NULL, &s.mem))) {
            if (!quiet && (n <= V.max_alloc || !V.max_alloc)) VRED("pool memory %#lx+%#llx: vkAllocateMemory %d (%.2f GiB placed so far)", (unsigned long)lo, (unsigned long long)n, r, g_placed_bytes / 1073741824.0);
            vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0;
        }
        vk.vkBindBufferMemory(V.dev, s.buf, s.mem, 0);
    *sp = s;
    return 1;
}
static int place(uintptr_t lo, uintptr_t hi, VkDeviceSize *grow) {
    VkDeviceSize n = hi - lo; seg_t s = {lo, hi, .refs = 1}; VkResult r = VK_SUCCESS; uint64_t p0 = mono_ns(), p1, p2, p3, p4, p5;
    vka_fd_memory exported = {.fd = -1};
    int own = own_on(), own_made = 0; VkResult own_r = VK_SUCCESS;   // (own: the memory is made inside the swap, at the range itself; refused, as below)
    if (own) {
    } else if (V.fd_alias) {
        fd_alias_gpu_probe();
        r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &exported);
        if (r) { VRED("pool memory %#lx+%#llx: exported allocation %d", (unsigned long)lo, (unsigned long long)n, r); return 0; }
        s.buf = exported.buf; s.mem = exported.mem; s.fd_alias = 1;
    } else if (!place_alloc(&s, n, grow, 0)) return 0;
    p1 = mono_ns(); g_ph[0] += p1 - p0;
    nvn_dirty_hold((const void *)lo, n); g_hold_ns += mono_ns() - p1;   // (see the note above prot_known; released after swap_end)
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN), exact = prot_known(pr, &npr, lo, hi);
    p2 = mono_ns(); g_ph[1] += p2 - p1; p1 = p2;
    if (atomic_load_explicit(&g_fb_n, memory_order_relaxed) > 0) madvise((void *)lo, (size_t)n, MADV_WILLNEED);
    void *p = NULL, *q_placed = NULL; int ok = 0, replaced = 0;   // (q_placed: where the driver says it mapped, for the log: p is the plain map taken down before it)
    swap_begin(lo, hi);
    prot_readonly(pr, npr);   // writers wait in the fault hook from here
    if (own) {
        own_made = place_own(lo, n, pr, npr, &s, &own_r);
        if (own_made) { ok = replaced = 1; p3 = mono_ns(); g_ph[2] += p3 - p2; p2 = p3; }
        else if (V.fd_alias) {   // (refused: an exported alias, its memory made here; vka_fd_create logs nothing)
            if ((r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &exported))) { s.mem = VK_NULL_HANDLE; s.buf = VK_NULL_HANDLE; }
            else { s.buf = exported.buf; s.mem = exported.mem; s.fd_alias = 1; }
        }
        else if (!place_alloc(&s, n, grow, 1)) { r = VK_ERROR_OUT_OF_DEVICE_MEMORY; s.mem = VK_NULL_HANDLE; s.buf = VK_NULL_HANDLE; }   // (refused: the placed-map way, its memory made here; a failure logged below, *grow as before)
    }
    if (!ok && s.mem && (s.fd_alias ? (p = exported.mapped, 0) : vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p)) == 0 && p) {
        copy_readable(p, lo, pr, npr);
        p3 = mono_ns(); g_ph[2] += p3 - p2; p2 = p3;
        replaced = 1;   // (from here the range's pages are replaced: the placed map, or anonymous pages with the bytes after a failed one)
        if (s.fd_alias) {
            void *q = (void *)syscall(__NR_mmap, lo, (size_t)n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, exported.fd, 0);
            ok = q == (void *)lo; r = ok ? VK_SUCCESS : VK_ERROR_MEMORY_MAP_FAILED;
            if (!ok) { sw_hole_check(lo, n, 0, "exported pool memory"); if (sw_mmap_fixed(lo, n) != MAP_FAILED) memcpy((void *)lo, p, n); }
        } else {
            vk.vkUnmapMemory(V.dev, s.mem); unmap_note(p);
            VkMemoryMapPlacedInfoEXT pi = {VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = (void *)lo};
            VkMemoryMapInfoKHR mi = {VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT, .memory = s.mem, .offset = 0, .size = V.placed_range ? n : VK_WHOLE_SIZE};
            void *q = NULL;
            r = vk.vkMapMemory2KHR(V.dev, &mi, &q); q_placed = q;
            if (!r && q == (void *)lo) ok = 1;   // (the driver's own mmap: not marked, see swap_end_ok below)
            else {   // the range may be gone now: put anonymous pages back with the bytes, which the memory still holds
                if (!r) unmap_placed(s.mem);
                sw_hole_check(lo, n, 0, "pool memory");
                void *a = sw_mmap_fixed(lo, n);
                if (a != MAP_FAILED && !vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p)) { memcpy((void *)lo, p, n); vk.vkUnmapMemory(V.dev, s.mem); }
            }
        }
    }
    if (exported.fd >= 0) close(exported.fd);
    static int pf = -1; if (pf < 0) { const char *e = getenv("DM_VK_PREFAULT"); pf = !(e && !strcmp(e, "0")); if (!pf) VLOG("DM_VK_PREFAULT=0: placed maps are not faulted in (a diagnostic: DM_VK_NANSCAN's placed memory test shows whether the driver needs it)"); }
    p3 = mono_ns();
    if (ok && pf) prefault(lo, hi);   // before any mprotect splits the mapping (see prefault)
    p4 = mono_ns();
    if (!ok) { for (int i = 0; i < npr; i++) if (pr[i].prot >= 0) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, pr[i].prot); }
    else prot_apply(pr, npr);   // the placed map is read-write: the protections the range had
    swap_end_ok(ok && exact);   // (marked if it failed, a call failed, the runs were not all known or a snapshot was read meanwhile)
    swap_end();
    nvn_dirty_unhold();
    if (ok && pf) prefault_line();
    if (own) own_note(own_made, own_r, lo, n);
    if (replaced) fb_placed(lo, hi);   // (a file-backed piece under it: its pages were replaced with its bytes; its file range is punched)
    p5 = mono_ns();
    g_ph[3] += p3 - p2; g_ph[4] += p4 - p3; g_ph[5] += p5 - p4;
    if (!(++g_ph_n & 255)) VLOG("placed memory: %llu placements: allocation %.0f ms, protections read %.0f ms (%.0f lines of /proc/self/maps a read; with the give-backs' whole reads %.0f ms, the tracker taken %.0f ms), copy %.0f ms, maps %.0f ms, prefault %.0f ms, protections back %.0f ms; %d memory maps of %d at the last count%s",
                               (unsigned long long)g_ph_n, g_ph[0] / 1e6, g_ph[1] / 1e6, (double)g_maps_lines / g_ph_n, g_snap_ns / 1e6, g_hold_ns / 1e6, g_ph[2] / 1e6, g_ph[3] / 1e6, g_ph[4] / 1e6, g_ph[5] / 1e6, atomic_load(&g_maps_n), atomic_load(&g_maps_max), own_line());
    if (!(g_ph_n & 255) && g_flatw) VLOG("placed memory%s", flatw_line());
    if (vkplace_note(&g_pfail, ok, ok ? 0 : r))
        VRED("placed maps do not work on this driver: %u placements failed in a row (the last: %d%s), none has worked, so the GPU sees none of the game's memory and nothing is drawn; the extension is advertised, a map is refused. Another GPU driver (Settings > GPU driver) may map it (docs/reference/memory.md \"A driver that advertises placed maps and refuses them\")",
             g_pfail.row, g_pfail.result, g_pfail.result == VK_ERROR_MEMORY_MAP_FAILED ? ", VK_ERROR_MEMORY_MAP_FAILED" : "");
    if (!ok) { VRED("pool memory %#lx+%#llx: placed map %d, the driver mapped it at %p", (unsigned long)lo, (unsigned long long)n, r, s.fd_alias ? p : q_placed); if (s.fd_alias) vk.vkUnmapMemory(V.dev, s.mem); if (s.buf) vk.vkDestroyBuffer(V.dev, s.buf, NULL); if (s.mem) vk.vkFreeMemory(V.dev, s.mem, NULL); return 0; }
    if (V.bda && !s.own) { VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.buf}; s.bda = vk.vkGetBufferDeviceAddress(V.dev, &bai); }
    if (!lock_whole()) pthread_rwlock_wrlock(&g_rw);
    sg_insert(&s);
    g_placed_bytes += n; if (g_placed_bytes > g_placed_peak) g_placed_peak = g_placed_bytes; t_place_bytes += n;
    if (!lock_whole()) pthread_rwlock_unlock(&g_rw);
    flatw_bind(lo, hi, s.mem, s.fd_alias);   // (the flat window: queued, bound before the next submission)
    vka_mem_grew(n);   // (its log line outside the table's lock: no log line under a lock another logging thread may wait for)
    return 1;
}

// Segments taken out of the table, to be given back once the lock is dropped
typedef struct { seg_t *s; int n, cap; } segvec;
// Ranges detached and not yet given back (unplace_all runs without g_pl). A placement over one of them (a pool sharing an alignment granule with a finalized one, the
// grow path) would put new memory there that the pending give-back then copies from, unmaps and frees (the free takes the new placed range down). cover waits until the
// give-backs over its range end (pend_wait). It drops g_pl while it waits (a give-back waits for fences: other placements must not stall behind it) and cover looks at
// the table again afterwards. Lock order g_pl, g_rw, g_pendmu
static struct { uintptr_t lo, hi; } *g_pend; static int g_npend, g_pendcap;
static _Atomic int g_npend_atomic;
static pthread_mutex_t g_pendmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_pendcv = PTHREAD_COND_INITIALIZER;
static vkgq_ring g_giveq;
static vkgq_region g_give_reg[2];   // guest heap and alias regions (dm_gfx_guest_region)
static int g_give_started;
static int pend_overlaps(uintptr_t lo, uintptr_t hi) { for (int i = 0; i < g_npend; i++) if (g_pend[i].lo < hi && lo < g_pend[i].hi) return 1; return 0; }   // under g_pendmu
// Wait until no pending give-back overlaps [lo, hi), waking parked GPU waits if a queued async batch sits behind a fence.
// Caller holds g_pendmu on entry; unlocked on return.
static void give_pend_wait_locked(uintptr_t lo, uintptr_t hi) {
    uint64_t want = 0;
    int cw = 0;
    while (pend_overlaps(lo, hi)) {
        uint64_t f = vkgq_wait_fence(&g_giveq, lo, hi);
        if (f > want && f > vka_done()) {
            pthread_mutex_unlock(&g_pendmu);
            vka_worker_cpu_wait_end(cw);
            cw = vka_worker_cpu_wait(f, 0);
            want = f;
            pthread_mutex_lock(&g_pendmu);
        } else {
            pthread_cond_wait(&g_pendcv, &g_pendmu);
        }
    }
    pthread_mutex_unlock(&g_pendmu);
    vka_worker_cpu_wait_end(cw);
}
static void give_wait_range(uintptr_t lo, uintptr_t hi) {
    if (hi <= lo || !atomic_load_explicit(&g_npend_atomic, memory_order_acquire)) return;
    pthread_mutex_lock(&g_pendmu);
    give_pend_wait_locked(lo, hi);
}
// Caller holds g_pl (and g_rw for writing under DM_VK_MEM_LOCK_WHOLE); 1 = it waited, with both dropped meanwhile and taken again: the table may have changed
static int pend_wait(uintptr_t lo, uintptr_t hi) {
    if (!atomic_load_explicit(&g_npend_atomic, memory_order_acquire)) return 0;
    pthread_mutex_lock(&g_pendmu); int busy = pend_overlaps(lo, hi); pthread_mutex_unlock(&g_pendmu);
    if (!busy) return 0;
    uint64_t t0 = mono_ns();
    if (lock_whole()) pthread_rwlock_unlock(&g_rw);
    pthread_mutex_unlock(&g_pl);
    pthread_mutex_lock(&g_pendmu);
    give_pend_wait_locked(lo, hi);
    pthread_mutex_lock(&g_pl);
    if (lock_whole()) pthread_rwlock_wrlock(&g_rw);
    uint64_t dt = mono_ns() - t0; t_pend_ns += dt;
    static int nl; if (nl++ < 8) VLOG("pool memory %#lx+%#lx: waited %.1f ms for the give-back of an overlapping segment before placing", (unsigned long)lo, (unsigned long)(hi - lo), dt / 1e6);
    return 1;
}
// Why an address is in no placed segment, for the lines that report it (vka_draw.c): a give-back over it still running, the pool over it not placed yet, being placed,
// placed by parts without it, or no pool over it (made after, or deleted). Takes g_pendmu and g_pmu, each alone
static int pool_why(uintptr_t a, char *o, size_t n);
const char *vka_mem_why(uint64_t a) {
    static __thread char b[200];
    pthread_mutex_lock(&g_pendmu); int pend = pend_overlaps((uintptr_t)a, (uintptr_t)a + 1); pthread_mutex_unlock(&g_pendmu);
    int k = snprintf(b, sizeof b, "%s", pend ? "; a give-back over it is running" : "");
    if (k < 0 || (size_t)k >= sizeof b) return b;
    pool_why((uintptr_t)a, b + k, sizeof b - (size_t)k);
    return b;
}
static void pend_done(uintptr_t lo, uintptr_t hi) {
    pthread_mutex_lock(&g_pendmu);
    for (int i = 0; i < g_npend; i++) if (g_pend[i].lo == lo && g_pend[i].hi == hi) {
        g_pend[i] = g_pend[--g_npend];
        atomic_fetch_sub_explicit(&g_npend_atomic, 1, memory_order_release);
        break;
    }
    pthread_cond_broadcast(&g_pendcv); pthread_mutex_unlock(&g_pendmu);
}
static void detach(int i, segvec *v) {   // caller holds g_pl, and g_rw for writing
    pthread_mutex_lock(&g_pendmu);
    if (g_npend == g_pendcap) { g_pendcap = g_pendcap ? 2 * g_pendcap : 16; g_pend = realloc(g_pend, (size_t)g_pendcap * sizeof *g_pend); }
    g_pend[g_npend].lo = g_sg[i].lo; g_pend[g_npend++].hi = g_sg[i].hi;
    atomic_fetch_add_explicit(&g_npend_atomic, 1, memory_order_release);
    pthread_mutex_unlock(&g_pendmu);
    if (v->n == v->cap) { v->cap = v->cap ? v->cap * 2 : 8; v->s = realloc(v->s, (size_t)v->cap * sizeof *v->s); }
    v->s[v->n++] = g_sg[i]; g_placed_bytes -= g_sg[i].hi - g_sg[i].lo;
    atomic_fetch_add(&g_sg_gen, 1);
    memmove(&g_sg[i], &g_sg[i + 1], (size_t)(g_nsg - i - 1) * sizeof *g_sg); g_nsg--;
}
// Give a detached segment back: anonymous memory with its bytes and protection over its range. Called without g_rw (a submission being recorded may hold it while its fence
// is reserved). The Vulkan memory is freed before the anonymous pages move in: the Adreno driver's vkFreeMemory takes the placed range down even after an unmap with
// VK_MEMORY_UNMAP_RESERVE_BIT_EXT, so freeing it later (once the GPU was past it) unmapped the game's heap pages there and the next access faulted (DKB, after its
// accessibility screen). So the GPU is waited for first; the game finalizes a pool only once its GPU work is done, so the wait is short. It comes before the range turns
// read-only: the completion thread writes events and counter reports into pools, and one that faults on this range would wait for the swap while the swap waits for it.
// Memory the GPU is not known to be done with (the wait ran into the hang time, or a GPU hang was declared) is never freed: it stays allocated (leaked) behind the anonymous pages,
// since a free under work the GPU still runs faults the GPU (freed anyway after 2 s before, on the way to a system restart on the phone)
_Atomic uint32_t vka_seg_gen;   // bumped whenever a segment's buffer is destroyed: views made over segment buffers (vka_tbuf.c) are made again
static void seg_free(const seg_t *s, int waited, uint64_t fence) {
    atomic_fetch_add(&vka_seg_gen, 1);
    if (waited) { if (s->fd_alias) vk.vkUnmapMemory(V.dev, s->mem); vk.vkDestroyBuffer(V.dev, s->buf, NULL); vk.vkFreeMemory(V.dev, s->mem, NULL); return; }
    static _Atomic int nk; if (atomic_fetch_add(&nk, 1) < 8) VRED("giving back pool memory %#lx+%#zx: the GPU is not known to be done with it (fence %llu%s): its Vulkan memory is kept, not freed",
                                                               (unsigned long)s->lo, (size_t)(s->hi - s->lo), (unsigned long long)fence, vka_hung() ? ", GPU hang" : " not reached in the hang time");
}
static uint64_t g_pb_n, g_pb_moved; static int g_pb_lost;   // (written inside a swap) give-backs filled behind closed pages, by moved pages; the errno of one that got no pages
static void unplace_after(const seg_t *sp, uint64_t fence, int waited, int hold_dirty) {
    seg_t s = *sp; size_t n = s.hi - s.lo;
    if (hold_dirty) nvn_dirty_hold((const void *)s.lo, n);
    prun pr[MAXRUN]; int npr = prot_runs(s.lo, s.hi, pr, MAXRUN), exact = prot_known(pr, &npr, s.lo, s.hi);
    swap_begin(s.lo, s.hi);
    prot_readonly(pr, npr);
    int closed = 0, lost = 0;   // the fresh pages have no access yet; the bytes got no pages
    uint8_t *t = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (t != MAP_FAILED)
        for (int k = 0; k < npr; k++) {
            if (pr[k].prot < 0 || !(pr[k].prot & PROT_READ)) continue;
            for (uintptr_t a = pr[k].lo; a < pr[k].hi; a += 4096) {   // zero pages stay untouched (uncommitted)
                const uint64_t *w = (const uint64_t *)a; uint64_t o = 0; for (int j = 0; j < 512 && !o; j++) o |= w[j];
                if (o) memcpy(t + (a - s.lo), (const void *)a, 4096);
            }
        }
    if (!s.fd_alias && !s.own) unmap_placed(s.mem);   // the exported alias is replaced below before its independent driver map is freed; memory at its own address has no placed map (its free takes the range down)
    // DM_VK_UNPLACE_REMAP=1 (experiment, off): map the memory again where the driver likes, so that the address the driver keeps is outside the guest range, then move the
    // pages in before the free (no hole, if the driver's free takes down only its last map). Checked after the free: a range the free took down anyway is [RED]
    void *elsewhere = NULL;
    if (!s.fd_alias && !s.own && waited && t != MAP_FAILED && VKA_ENV("DM_VK_UNPLACE_REMAP", 0) && (vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &elsewhere) || !elsewhere)) elsewhere = NULL;
    if (!s.fd_alias && !elsewhere) seg_free(&s, waited, fence);
    // Open: from the driver's vkFreeMemory, which takes the range down (above), to this mremap the guest range has a hole, and another thread's mmap(NULL) (the driver's,
    // libc's malloc: calls this library does not see) could be given part of it. The window is the few microseconds between the two calls, and it cannot be closed here:
    // anything mapped into the range before the free (a reservation, these pages) is taken down by the free, and the free cannot wait until after (the bug above). What
    // is done: sw_hole_check reserves the range and says so ([RED]) when another mapping took part of it, which the mremap then replaces. A driver that keeps the range
    // reserved after an unmap with VK_MEMORY_UNMAP_RESERVE_BIT_EXT, as the extension specifies (the application owns the range from the unmap on), has no hole: the
    // mremap replaces that reservation. DM_VK_UNPLACE_REMAP is the experiment for a driver that does not (not yet tried on the phone)
    if (!s.fd_alias && t != MAP_FAILED) sw_hole_check(s.lo, n, waited && !elsewhere && !s.own, "giving back pool memory");   // (memory at its own address always leaves a hole: it says nothing about the driver's placed maps)
    if (t == MAP_FAILED) {
        lost = 1; VRED_ONCE("giving back pool memory %#lx+%#zx: no anonymous pages with its bytes: they are lost", (unsigned long)s.lo, n);
        sw_mmap_fixed(s.lo, n);
    } else {
        // No access until the bytes are in: the game may have the memory again already (the give-back runs on a worker), and a write between a writable map and the copy was lost
        void *dst = sw_mmap_none(s.lo, n);
        if (dst != MAP_FAILED && vkpb_fill(vkpb_fd(), s.lo, t, n)) { g_pb_n++; closed = 1; }
        else if (syscall(__NR_mremap, t, n, n, MREMAP_MAYMOVE | MREMAP_FIXED, s.lo) == (long)s.lo) { g_pb_moved++; plat_mem_name_guest((void *)s.lo, n); t = NULL; }
        else if ((dst = sw_mmap_fixed(s.lo, n)) != MAP_FAILED) memcpy(dst, t, n);   // (last resort: the pages open while they are filled, as before)
        else { g_pb_lost = errno ? errno : -1; lost = 1; }
        if (t) munmap(t, n);
    }
    if (s.fd_alias) seg_free(&s, waited, fence);
    if (elsewhere) {
        vk.vkUnmapMemory(V.dev, s.mem); seg_free(&s, waited, fence);
        if (msync((void *)s.lo, n, MS_ASYNC)) {   // the free took the range down after all: the bytes are lost
            static int nr; if (nr++ < 4) VRED("DM_VK_UNPLACE_REMAP: the driver's vkFreeMemory took down pool memory %#lx+%#zx after the anonymous pages moved in: the experiment fails on this driver (the bytes are lost)", (unsigned long)s.lo, n);
            sw_mmap_fixed(s.lo, n); closed = 0;
        } else { static int nl; if (!nl++) VLOG("DM_VK_UNPLACE_REMAP: pool memory %#lx+%#zx freed after the anonymous pages moved in, and the range stayed mapped", (unsigned long)s.lo, n); }
    }
    if (closed) sw_mprotect(s.lo, n, PROT_READ | PROT_WRITE);   // (whole, as a fresh map; the runs that differ below)
    for (int k = 0; k < npr; k++) if (pr[k].prot >= 0 && pr[k].prot != (PROT_READ | PROT_WRITE)) sw_mprotect(pr[k].lo, pr[k].hi - pr[k].lo, pr[k].prot);
    swap_end_ok(!lost && exact);   // (marked as well when a call failed, e.g. the mremap and its fallback map)
    swap_end();
    if (hold_dirty) nvn_dirty_unhold();
    uint64_t left = vka_mem_placed_bytes(NULL);
    static int nlog; if (nlog++ < 4) VLOG("pool memory %#lx+%#zx given back as anonymous memory (%.2f GiB placed)", (unsigned long)s.lo, n, left / 1073741824.0);
    static int npb; if (!npb++) VLOG("pool memory given back: filled behind closed pages (%s), so a write of the game's meanwhile waits and is kept", g_pb_n ? "/proc/self/mem" : g_pb_moved ? "refused: its pages moved in" : "refused: open pages, as before");
    static int nlost; if (g_pb_lost && !nlost++) VRED("giving back pool memory: a fixed map over its range failed (errno %d): its bytes are lost", g_pb_lost);
}
static int flatw_unbind_batch(const seg_t *segs, int nseg) {
    if (!g_flatw) return 1;
    if (vka_hung()) return 0;
    int bound = 0;
    for (int i = 0; i < nseg; i++)
        if (!segs[i].fd_alias) { flatw_bind(segs[i].lo, segs[i].hi, VK_NULL_HANDLE, 0); bound = 1; }
    if (!bound) return 1;
    if (vks_flush_wait(vka_hang_ns())) return 1;
    static int nr;
    if (nr++ < 4) VRED("giving back %d pool segment%s: the flat window's unbind timed out", nseg, nseg == 1 ? "" : "s");
    return 0;
}
static void unplace_all_(segvec *v, int hold_dirty) {   // hold_dirty: the range stays in use by the game (its pages may be write-tracked)
    if (!v->n) { free(v->s); *v = (segvec){0}; return; }
    uint64_t fence = vka_fence_last();
    // Batch all flat-window unbinds for this release into one sparse flush and never free memory if the unbind failed.
    int unbind_ok = flatw_unbind_batch(v->s, v->n);
    int waited = unbind_ok && vka_wait_done(fence, vka_hang_ns()) && !vka_hung();
    for (int i = 0; i < v->n; i++) {
        unplace_after(&v->s[i], fence, waited && !vka_hung(), hold_dirty);
        pend_done(v->s[i].lo, v->s[i].hi);
    }
    free(v->s); *v = (segvec){0};
}
static void unplace_all(segvec *v) { unplace_all_(v, 0); }

// ---------- Async give-back worker (DM_VK_UNPLACE_ASYNC) ----------
// Offloads the GPU fence wait, flat-window unbind, anonymous restore and Vulkan free of finalized guest pools onto a single
// background worker (vk-give). Waiting on fences happens passively without nudging parked GPU waits;
// any overlapping placement, pool registration, or guest memory SVC waits on g_pend and promotes the fence.
static void *give_main(void *arg) {
    (void)arg; pthread_setname_np(pthread_self(), "vk-give");
    setpriority(PRIO_PROCESS, 0, 10);   // keep background pool unbinds below the game's main thread and vk-replay
    for (;;) {
        pthread_mutex_lock(&g_pendmu);
        while (vkgq_empty(&g_giveq)) pthread_cond_wait(&g_pendcv, &g_pendmu);
        vkgq_batch b0 = vkgq_peek(&g_giveq);
        pthread_mutex_unlock(&g_pendmu);

        uint64_t t0 = mono_ns();
        int waited = vka_wait_done_passive(b0.fence, vka_hang_ns()) && !vka_hung();

        // Coalesce consecutive queued batches whose fence is already <= b0.fence (so already GPU-complete)
        // into one sparse unbind flush instead of issuing dozens of 1-segment vkQueueBindSparse round-trips.
        vkgq_batch bs[64];
        int nb = 0, total_segs = 0;
        size_t total_bytes = 0;
        pthread_mutex_lock(&g_pendmu);
        uint64_t depth = vkgq_depth(&g_giveq);
        for (uint64_t k = 0; k < depth && nb < 64; k++) {
            vkgq_batch bk = vkgq_peek_at(&g_giveq, k);
            if (k > 0 && bk.fence > b0.fence) break;
            bs[nb++] = bk;
            total_segs += bk.nseg;
            total_bytes += bk.bytes;
        }
        pthread_mutex_unlock(&g_pendmu);

        if (waited && g_flatw && !vka_hung()) {
            int bound = 0;
            for (int k = 0; k < nb; k++) {
                seg_t *segs = (seg_t *)bs[k].payload;
                for (int i = 0; i < bs[k].nseg; i++)
                    if (!segs[i].fd_alias) { flatw_bind(segs[i].lo, segs[i].hi, VK_NULL_HANDLE, 0); bound = 1; }
            }
            if (bound && !vks_flush_wait(vka_hang_ns())) {
                static int nr;
                if (nr++ < 4) VRED("giving back %d pool segment%s (%d batches): the flat window's unbind timed out", total_segs, total_segs == 1 ? "" : "s", nb);
                waited = 0;
            }
        }
        for (int k = 0; k < nb; k++) {
            seg_t *segs = (seg_t *)bs[k].payload;
            for (int i = 0; i < bs[k].nseg; i++) {
                unplace_after(&segs[i], bs[k].fence, waited && !vka_hung(), 1);
                pend_done(segs[i].lo, segs[i].hi);
            }
        }
        static _Atomic int nlog;
        if (atomic_fetch_add(&nlog, 1) < 8)
            VLOG("async pool give-back: %d segment%s in %d batch%s (%.1f MiB) waited fence %llu in %.1f ms (queued %.1f ms)",
                 total_segs, total_segs == 1 ? "" : "s", nb, nb == 1 ? "" : "es", total_bytes / 1048576.0,
                 (unsigned long long)b0.fence, (mono_ns() - t0) / 1e6, (t0 - b0.queued_ns) / 1e6);

        pthread_mutex_lock(&g_pendmu);
        for (int k = 0; k < nb; k++) vkgq_pop(&g_giveq);
        pthread_cond_broadcast(&g_pendcv);
        pthread_mutex_unlock(&g_pendmu);
        for (int k = 0; k < nb; k++) free(bs[k].payload);
    }
    return NULL;
}
static void give_start_once(void) {
    pthread_t th;
    if (!pthread_create(&th, NULL, give_main, NULL)) { pthread_detach(th); g_give_started = 1; }
}
// 1 = handed to vk-give (takes ownership of v->s); 0 = caller restores synchronously via unplace_all
static void give_fallback_log(const char *why, int nseg, size_t bytes, size_t qbytes, uint64_t depth) {
    static _Atomic int nfb;
    if (atomic_fetch_add(&nfb, 1) < 8)
        VLOG("async pool give-back fallback (%s): %d segment%s (%.1f MiB), queued %.1f MiB (%llu batches)",
             why, nseg, nseg == 1 ? "" : "s", bytes / 1048576.0, qbytes / 1048576.0, (unsigned long long)depth);
}
static int give_enqueue(segvec *v) {
    if (!v->n || !vka_ok() || vka_hung() || !VKA_ENV("DM_VK_UNPLACE_ASYNC", 0)) return 0;
    size_t bytes = 0;
    uintptr_t min_lo = UINTPTR_MAX, max_hi = 0;
    for (int i = 0; i < v->n; i++) {
        uintptr_t lo = v->s[i].lo, hi = v->s[i].hi;
        if (!vkgq_in_regions(g_give_reg, lo, hi)) { give_fallback_log("outside-region", v->n, hi > lo ? hi - lo : 0, 0, 0); return 0; }
        size_t n = hi - lo;
        if (n > VKGQ_MAX_BYTES - bytes) { give_fallback_log("over-max-bytes", v->n, bytes + n, 0, 0); return 0; }
        bytes += n;
        if (lo < min_lo) min_lo = lo;
        if (hi > max_hi) max_hi = hi;
    }
    static pthread_once_t once = PTHREAD_ONCE_INIT;
    pthread_once(&once, give_start_once);
    if (!g_give_started) { give_fallback_log("worker-not-started", v->n, bytes, 0, 0); return 0; }
    uint64_t fence = vka_fence_last(), now = mono_ns();
    pthread_mutex_lock(&g_pendmu);
    size_t qbytes = g_giveq.queued_bytes;
    uint64_t depth = g_giveq.in - g_giveq.out;
    int ok = vkgq_push(&g_giveq, fence, now, bytes, v->n, min_lo, max_hi, v->s);
    if (ok) pthread_cond_broadcast(&g_pendcv);
    pthread_mutex_unlock(&g_pendmu);
    if (!ok) {
        give_fallback_log(v->n > VKGQ_CAP ? "over-seg-cap" : depth >= VKGQ_CAP ? "ring-full" : "queue-bytes-full", v->n, bytes, qbytes, depth);
        return 0;
    }
    static _Atomic int noted;
    if (!atomic_exchange(&noted, 1)) VLOG("async pool give-back (DM_VK_UNPLACE_ASYNC=1): vk-give worker active");
    *v = (segvec){0};
    return 1;
}

// The segments one pool holds references on (by start)
typedef struct { uintptr_t *lo; int n, cap; } seglist;
static void sl_add(seglist *l, uintptr_t lo) { if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 2; l->lo = realloc(l->lo, (size_t)l->cap * sizeof *l->lo); } l->lo[l->n++] = lo; }
static int sl_has(const seglist *l, uintptr_t lo) { for (int i = 0; i < l->n; i++) if (l->lo[i] == lo) return 1; return 0; }
// A placement can drop g_pl in pend_wait after growing its list. Keep the current list visible
// to joins until publication, including the window between table removal and uncover on deletion.
// Register and unregister under g_pmu. Only touch the entries under g_pl while registered.
typedef struct sl_work { seglist *list; struct sl_work *next; } sl_work;
static sl_work *g_sl_work;
static void sl_begin(sl_work *w, seglist *l) {
    *w = (sl_work){l, g_sl_work};
    g_sl_work = w;
}
static void sl_end(sl_work *w) {
    sl_work **p = &g_sl_work;
    while (*p != w) p = &(*p)->next;
    *p = w->next;
}
static int place_ref(uintptr_t lo, uintptr_t hi, VkDeviceSize *grow, seglist *l) { if (!place(lo, hi, grow)) return 0; sl_add(l, lo); return 1; }
// Make [lo, hi) GPU-visible: segments over what no segment covers yet, references on the ones that do, all listed in l. 0 = some part is not placed. Caller holds g_pl
// (so the table changes under no one else here: it is read without g_rw, and written under it), except while pend_wait waits: then the step starts again at a.
// A segment l lists already (a pool placed by parts holds its earlier parts there) takes no second reference
static int cover(uintptr_t lo, uintptr_t hi, seglist *l) {
    int ok = 1;
    for (uintptr_t a = lo; a < hi;) {
        int k = sg_find(a);
        if (k >= 0 && a < g_sg[k].hi) {
            if (!sl_has(l, g_sg[k].lo)) { if (!lock_whole()) pthread_rwlock_wrlock(&g_rw); g_sg[k].refs++; if (!lock_whole()) pthread_rwlock_unlock(&g_rw); sl_add(l, g_sg[k].lo); }
            a = g_sg[k].hi; continue;
        }
        uintptr_t e = k + 1 < g_nsg && g_sg[k + 1].lo < hi ? g_sg[k + 1].lo : hi;   // the gap up to the next segment
        VkDeviceSize grow = 0;
        if (pend_wait(a, e)) continue;
        if (place_ref(a, e, &grow, l)) { a = e; continue; }
        if (grow) {   // the driver wants more than the gap: take the bytes after it too, when nothing placed is there
            uintptr_t g = a + ((grow + pg_align() - 1) & ~(VkDeviceSize)(pg_align() - 1));
            if (k + 1 >= g_nsg || g_sg[k + 1].lo >= g) { if (pend_wait(a, g)) continue; if (place_ref(a, g, NULL, l)) { a = g; continue; } }
            VRED("pool memory %#lx+%#lx: the driver wants %llu bytes, which would overlap placed memory: not placed", (unsigned long)a, (unsigned long)(e - a), (unsigned long long)grow);
            ok = 0; a = e; continue;
        }
        uintptr_t piece = V.max_alloc ? (uintptr_t)V.max_alloc & ~(pg_align() - 1) : 0;
        if (piece && e - a > piece) {   // larger than one allocation can be: pieces of maxMemoryAllocationSize (a lookup answers within one piece)
            VLOG("pool memory %#lx+%#lx is larger than one allocation: placed in pieces of %lu MiB", (unsigned long)a, (unsigned long)(e - a), (unsigned long)(piece >> 20));
            for (uintptr_t b = a; b < e; b += piece) ok &= place_ref(b, b + piece < e ? b + piece : e, NULL, l);
            a = e; continue;
        }
        ok = 0; a = e;
    }
    return ok;
}
// Drop a pool's references; segments no pool needs any more are given back. Caller holds g_pl and g_rw for writing
static void uncover(seglist *l, segvec *v) {
    for (int j = 0; j < l->n; j++) { int k = sg_find(l->lo[j]); if (k >= 0 && g_sg[k].lo == l->lo[j] && --g_sg[k].refs <= 0) detach(k, v); }
    free(l->lo); *l = (seglist){0};
}

// Without placed maps (an emulator's driver), host memory the GPU sees: one allocation of the guest type mapped wherever the driver maps it, entered as a segment at that address.
// For the selftest only (a game's pools must sit at their own addresses); it stays for the process's life
void *vka_mem_mapped(size_t n) {
    if (!vka_init()) return NULL;
    seg_t s = {.refs = 1 << 30}; void *p = NULL; VkMemoryRequirements mr;
    if (!(s.buf = seg_buffer(n))) return NULL;
    vk.vkGetBufferMemoryRequirements(V.dev, s.buf, &mr);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = V.bda ? &af : NULL, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
    if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1) || vk.vkAllocateMemory(V.dev, &ai, NULL, &s.mem) || vk.vkBindBufferMemory(V.dev, s.buf, s.mem, 0)
        || vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p)) { vk.vkDestroyBuffer(V.dev, s.buf, NULL); if (s.mem) vk.vkFreeMemory(V.dev, s.mem, NULL); return NULL; }
    memset(p, 0, n);
    s.lo = (uintptr_t)p; s.hi = s.lo + n;
    if (V.bda) { VkBufferDeviceAddressInfo bdi = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.buf}; s.bda = vk.vkGetBufferDeviceAddress(V.dev, &bdi); }
    pthread_mutex_lock(&g_pl); pthread_rwlock_wrlock(&g_rw); sg_insert(&s); pthread_rwlock_unlock(&g_rw); pthread_mutex_unlock(&g_pl);
    return p;
}

// The host gives [lo, hi) back (heap shrink, UnmapPhysicalMemory). Pools live there are a game error: their segments are given back first (logged), then the host's own release runs
static void lazy_release_note(uintptr_t lo, uintptr_t hi);
int vka_mem_release(uintptr_t lo, uintptr_t hi) {
    if (!vka_ok() || hi <= lo) return 0;
    segvec v = {0};
    pthread_mutex_lock(&g_pl); pthread_rwlock_wrlock(&g_rw);
    int k = sg_find(lo); if (k < 0 || g_sg[k].hi <= lo) k++;
    while (k < g_nsg && g_sg[k].lo < hi) {
        static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("guest memory %#lx+%#lx is given back under live pool memory %#lx+%#lx: that memory leaves the GPU", (unsigned long)lo, (unsigned long)(hi - lo), (unsigned long)g_sg[k].lo, (unsigned long)(g_sg[k].hi - g_sg[k].lo));
        detach(k, &v);
    }
    pthread_rwlock_unlock(&g_rw); pthread_mutex_unlock(&g_pl);
    unplace_all(&v);
    give_wait_range(lo, hi);     // drain any queued async give-back over [lo, hi) before the host maps PROT_NONE
    lazy_release_note(lo, hi);   // pools not placed yet (DM_VK_PLACE_LAZY) over the range: their storage leaves the guest too
    fb_gone(lo, hi, 0);          // file-backed pieces there: dropped (the host maps fresh pages over the range next)
    return 0;
}

// The segments this thread found, by address block (the draws look up their vertex and uniform buffers, ~10 lookups a draw): valid while g_sg_gen stands.
// A segment is unplaced only after the last fence reserved has completed (unplace), so one still in a cache that the generation has not caught yet is not freed under
// a submission that uses it
enum { NLC = 1024 };   // direct-mapped by 64 KiB block of the address: the level's ~8,000 draws read buffers in ~1,000 segments
// Each slot remembers a mapped segment and the last unmapped interval, both valid only for this generation.
typedef struct { uint64_t gen; seg_t s[NLC]; uintptr_t ng[NLC][2]; } lcache;
_Static_assert(NLC == 1 << (64 - 54), "lookup hashes into the top 10 bits");
static __thread lcache *t_lc;
// The recording thread's cache outside TLS: a __thread variable of a dlopen'ed library is reached through the dynamic TLS descriptor resolver at every access, and the
// lookups run ~10 times a draw (profile p2: the lookup 8 % of the replay thread, the resolver in it). The first thread that records a submission (vka_mem_rec_thread) owns it
// for the life of the process; any other thread keeps its own TLS cache, so the global one is only ever touched by its owner (DM_VK_LC_GLOBAL=0: TLS for every thread)
static lcache g_rlc; static _Atomic(void *) g_rlc_tp;
void vka_mem_rec_thread(void) {
    void *tp = __builtin_thread_pointer(), *none = NULL;
    if (!atomic_load_explicit(&g_rlc_tp, memory_order_relaxed) && VKA_ENV("DM_VK_LC_GLOBAL", 1)) atomic_compare_exchange_strong(&g_rlc_tp, &none, tp);
}
static const seg_t *lookup(uintptr_t a, seg_t *tmp) {   // the segment holding a, or NULL
    lcache *c;
    if (__builtin_thread_pointer() == atomic_load_explicit(&g_rlc_tp, memory_order_relaxed)) c = &g_rlc;
    else { c = t_lc; if (!c) c = t_lc = calloc(1, sizeof *c); }
    uint64_t gen = atomic_load_explicit(&g_sg_gen, memory_order_acquire);
    unsigned li = (unsigned)((uint64_t)(a >> 16) * 0x9E3779B97F4A7C15ull >> 54);
    seg_t *e = c ? &c->s[li] : NULL;
    if (e && c->gen == gen) {
        if (a >= e->lo && a < e->hi) return e;
        if (a >= c->ng[li][0] && a < c->ng[li][1]) return NULL;
    }
    if (pthread_rwlock_tryrdlock(&g_rw)) {   // contended: a table edit (or, under DM_VK_MEM_LOCK_WHOLE, a placement) holds it
        uint64_t t0 = mono_ns(); pthread_rwlock_rdlock(&g_rw);
        atomic_fetch_add_explicit(c == &g_rlc ? &g_lkw_rec_ns : &g_lkw_oth_ns, mono_ns() - t0, memory_order_relaxed);
    }
    gen = atomic_load_explicit(&g_sg_gen, memory_order_relaxed);
    if (c && c->gen != gen) { memset(c->s, 0, sizeof c->s); memset(c->ng, 0, sizeof c->ng); c->gen = gen; }
    int i = sg_find(a); const seg_t *r = NULL;
    if (i >= 0 && a < g_sg[i].hi) {
        *tmp = g_sg[i]; r = tmp;
        if (c) *e = *tmp;
    } else if (c) {
        c->ng[li][0] = i >= 0 ? g_sg[i].hi : 0;
        c->ng[li][1] = i + 1 < g_nsg ? g_sg[i + 1].lo : UINTPTR_MAX;
    }
    pthread_rwlock_unlock(&g_rw);
    return r;
}
int vka_addr(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off, VkDeviceAddress *bda) {
    seg_t tmp; const seg_t *g = lookup((uintptr_t)addr, &tmp);
    int ok = g && addr + len <= g->hi;
    if (ok) { if (buf) *buf = g->buf; if (off) *off = addr - g->lo; if (bda) *bda = g->bda ? g->bda + (addr - g->lo) : 0; }
    return ok;
}

// Diagnostics (DM_VK_NANSCAN): the segment holding addr and its neighbours
void vka_mem_describe(uint64_t addr, char *out, size_t n) {
    pthread_rwlock_rdlock(&g_rw);
    int i = sg_find((uintptr_t)addr); size_t o = 0;
    o += (size_t)snprintf(out + o, n - o, "%d segments; ", g_nsg);
    for (int k = i - 1; k <= i + 1 && o < n; k++) if (k >= 0 && k < g_nsg)
        o += (size_t)snprintf(out + o, n - o, "%s[%#lx-%#lx refs %d mem %#llx] ", k == i ? "*" : "", (unsigned long)g_sg[k].lo, (unsigned long)g_sg[k].hi, g_sg[k].refs, (unsigned long long)(uintptr_t)g_sg[k].mem);
    pthread_rwlock_unlock(&g_rw);
}
uint64_t vka_addr_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    seg_t tmp; const seg_t *g = lookup((uintptr_t)addr, &tmp); uint64_t n = 0;
    if (g) { n = g->hi - addr; if (n > len) n = len; *buf = g->buf; *off = addr - g->lo; }
    return n;
}

uint64_t nvn_sparse_gen(void);
uint64_t nvn_sparse_run(uint64_t addr, uint64_t len, uint64_t *physical);
// (ported from Banana Native 8dcb245e, 653d4004, efe57b08, GPL; peanuts-native 3f2142f2, 75de0315, a66cece1)
// Keep the direct lookup independent of the sparse path's stack and register use.
static __attribute__((noinline)) uint64_t sparse_buffer_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    uint64_t run;
    // Direct hits already have a cheap lookup. Only the recording thread caches
    // sparse translations, which otherwise take the page-table mutex on every bind.
    typedef struct { uint64_t addr, len, sg, vp; VkBuffer buf; VkDeviceSize off; } translation;
    static translation cache[4096];
    translation *slot = NULL;
    uint64_t sg = 0, vp = 0;
    if (__builtin_thread_pointer() == atomic_load_explicit(&g_rlc_tp, memory_order_relaxed)) {
        sg = vka_mem_gen();
        vp = nvn_sparse_gen();
        uint64_t key = addr ^ (len << 32 | len >> 32);
        slot = &cache[key * 0x9E3779B97F4A7C15ull >> 52];
        if (slot->addr == addr && slot->len == len && slot->sg == sg && slot->vp == vp) {
            *buf = slot->buf; *off = slot->off;
            return len;
        }
    }
    uint64_t physical;
    uint64_t mapped = nvn_sparse_run(addr, len, &physical);
    if (!mapped) return 0;
    // A single fully placed run needs no placement. Even when every byte
    // is resident, a split range can still need pool_need to queue a join.
    run = vka_addr_run(physical, mapped, buf, off);
    if (run < mapped) {
        mtl_pool_need((const void *)(uintptr_t)physical, mapped, "a buffer in an NVN virtual pool");
        run = vka_addr_run(physical, mapped, buf, off);
    }
    static _Atomic int logged;
    if (!atomic_exchange(&logged, 1)) VLOG("virtual pool buffer %#llx resolves to %#llx (%llu of %llu bytes placed)",
                                           (unsigned long long)addr, (unsigned long long)physical, (unsigned long long)run, (unsigned long long)mapped);
    // A partial answer still needs placement checks. A placement or remap
    // during the lookup leaves the saved generation pair stale on the next call.
    if (slot && run == len) *slot = (translation){addr, len, sg, vp, *buf, *off};
    return run;
}
uint64_t vka_gpu_addr_run(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    uint64_t run = vka_addr_run(addr, len, buf, off);
    if (run || !len) return run;
    return sparse_buffer_run(addr, len, buf, off);
}
int vka_gpu_addr(uint64_t addr, uint64_t len, VkBuffer *buf, VkDeviceSize *off) {
    return len != 0 && vka_gpu_addr_run(addr, len, buf, off) == len;
}

// Raw global memory's sink (dmsh_abi.h DMSH_GMEM_MAP_*, entry 0's words 6 and 7; vk_android_spv.py gmem_sink): the device address of a buffer of its own that the library's
// branchless helpers load from and store to when an address lies in no pool, so such an access touches no guest memory (the translator's helpers skipped it in a branch).
// The buffer is 16 KiB, the sink the 8 KiB-aligned address in it. Made once; 0 without buffer device addresses or when it could not be made (logged)
uint64_t vka_mem_sink(void) {
    static uint64_t bda; static int tried;
    if (tried || !V.bda) return bda;
    tried = 1;
    VkBuffer b; VkDeviceMemory mem; VkMemoryRequirements mr;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 2 * VKA_GMEM_SINK_ALIGN, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &b)) { VRED("raw global memory sink: vkCreateBuffer failed"); return 0; }
    vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    // Zeroed once (build 520): the library's replay reads in no pool read 16 bytes at the sink + VKA_GMEM_SINK_ZERO (vka_gmem.h) and use them as the helper's 0, with
    // no select; the stores that miss write at the sink itself. So the memory is host-visible, mapped once and cleared
    const VkMemoryPropertyFlags hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | hv, 0);
    if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, hv, 0);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &af, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &mem)) { VRED("raw global memory sink: no host-visible memory"); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    void *p = NULL;
    if (vk.vkMapMemory(V.dev, mem, 0, VK_WHOLE_SIZE, 0, &p) || !p) { VRED("raw global memory sink: vkMapMemory failed"); vk.vkFreeMemory(V.dev, mem, NULL); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    memset(p, 0, (size_t)mr.size);
    vk.vkUnmapMemory(V.dev, mem);
    vk.vkBindBufferMemory(V.dev, b, mem, 0);
    VkBufferDeviceAddressInfo bdi = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b};
    bda = vka_gmem_sink_at(vk.vkGetBufferDeviceAddress(V.dev, &bdi));   // 8 KiB aligned inside the buffer: its low word never reads as a hint (vka_gmem.h)
    return bda;   // (kept for the process's life)
}

// The replay's seed buffer (vk_android_spv.py replay_raw_loads, GMEM_SEED_ROWS_LOG; entry 0's words 4 and 5 of raw global memory's table): rows of 8 words that the
// library's vertex shaders write the pool entries they found to, keyed by their first raw address, and read before their first lookup, so the next vertices and frames
// of a drawn object start with its pools and run their body once instead of once per pool (Ocarina of Time's townspeople: 70 raw loads a vertex over three to four
// pools). Every word a shader reads from it is checked against the table, so any content is safe; zeroed once, written only by the GPU. 0 without buffer device
// addresses, without vertexPipelineStoresAndAtomics (a vertex shader may not store), with DM_VK_GMEM_SEED=0 or when it could not be made (logged)
static volatile uint32_t *g_seed_info;   // the 4 info words past the rows (vk_android_spv.py GMEM_SEED_INFO_WORD), mapped
uint64_t vka_mem_seeds(void) {
    static uint64_t bda; static int tried;
    if (tried) return bda;
    tried = 1;
    if (!V.bda || !V.vstores || !VKA_ENV("DM_VK_GMEM_SEED", 1)) {
        VLOG("raw global memory seeds: off (%s)", !V.bda ? "no buffer device addresses" : !V.vstores ? "no vertexPipelineStoresAndAtomics" : "DM_VK_GMEM_SEED=0");
        return 0;
    }
    VkDeviceSize rows = (VkDeviceSize)VKA_GMEM_SEED_ROWS * 32, sz = rows + 64;   // (16 info words, vk_android_spv.py GMEM_SEED_INFO_WORDS)
    VkBuffer b; VkDeviceMemory mem; VkMemoryRequirements mr;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sz, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &b)) { VRED("raw global memory seeds: vkCreateBuffer failed"); return 0; }
    vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    VkMemoryPropertyFlags hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t t = vka_mem_type(mr.memoryTypeBits, hv | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, hv, 0);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &af, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &mem)) { VRED("raw global memory seeds: no memory"); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    void *p = NULL;
    if (vk.vkMapMemory(V.dev, mem, 0, VK_WHOLE_SIZE, 0, &p) || !p) { VRED("raw global memory seeds: vkMapMemory failed"); vk.vkFreeMemory(V.dev, mem, NULL); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    memset(p, 0, (size_t)sz);
    g_seed_info = (volatile uint32_t *)((char *)p + rows);   // kept mapped (host-coherent) for vka_mem_seed_report
    g_seed_info[0] = VKA_ENV("DM_VK_GMEM_SEED_STATS", 0) ? 1u : 0u;
    vk.vkBindBufferMemory(V.dev, b, mem, 0);
    VkBufferDeviceAddressInfo bdi = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b};
    bda = vk.vkGetBufferDeviceAddress(V.dev, &bdi);
    VLOG("raw global memory seeds: %u rows (%llu KiB) at %#llx for the library's vertex shaders (DM_VK_GMEM_SEED=0: none)", (unsigned)VKA_GMEM_SEED_ROWS,
         (unsigned long long)(sz >> 10), (unsigned long long)bda);
    return bda;   // (kept for the process's life)
}
// What the replayed vertex shaders put in the info words since the last call, for the pace line: a subgroup whose loads still missed after its last run (each word of it
// read 0: open, red once a run of them), and with DM_VK_GMEM_SEED_STATS=1 the subgroups and their runs (the body's runs a subgroup: 1 when its seeds held every pool)
void vka_mem_seed_report(void) {
    if (!g_seed_info) return;
    uint32_t over = g_seed_info[3];
    if (over) { g_seed_info[3] = 0; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("raw-load replay: a subgroup of a vertex shader still missed after its last run (its loads there read 0; vk_android_spv.py GMEM_REPLAY_RUNS)"); }
    if (!g_seed_info[0]) return;
    uint32_t sg = g_seed_info[1], runs = g_seed_info[2], h[8], fsg = g_seed_info[12], fslow = g_seed_info[13];
    for (int i = 0; i < 8; i++) { h[i] = g_seed_info[4 + i]; g_seed_info[4 + i] = 0; }
    g_seed_info[1] = 0; g_seed_info[2] = 0; g_seed_info[12] = 0; g_seed_info[13] = 0;   // (racing the GPU's adds: a count may be lost)
    // [12] / [13] (vk_android_spv.py replay_raw_loads' fast copy, build 484): the subgroups that ran a shader's fast copy, and those of them that ran the replay too
    // (a lane's read at a base plus an offset left the base's pool)
    if (fsg) VLOG("raw-load fast reads: %u subgroups, %u of them (%.2f %%) ran the replay too", fsg, fslow, 100.0 * fslow / fsg);
    if (sg) VLOG("raw-load replay: %u subgroups, %.2f runs of the body each; ending with 0-4 slots holding a pool %u %u %u %u %u, with 0-2 stretches %u %u %u (DM_VK_REPLAY_SLOTS / _GAPS)",
                 sg, (double)runs / sg, h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
}

// The placed segments in address order (raw global memory's table, vka_draw.c gmem_map): at most max, the count returned
int vka_mem_chunks(uint64_t *lo, uint64_t *hi, uint64_t *bda, int max) {
    pthread_rwlock_rdlock(&g_rw);
    int n = 0; for (int i = 0; i < g_nsg && n < max; i++) if (g_sg[i].bda) { lo[n] = g_sg[i].lo; hi[n] = g_sg[i].hi; bda[n] = g_sg[i].bda; n++; }
    if (n == max && n < g_nsg) VRED_ONCE("more than %d placed segments: raw global memory sees the first %d", max, max);
    pthread_rwlock_unlock(&g_rw);
    return n;
}

// ---------- Pools ----------
// A pool becomes placed memory when the GPU is first given an address in it (mtl_pool_need: a buffer made on it, its buffer address, a texture's address, a linear texture,
// whose GPU content is copied back into the storage), not when the game makes it. Until then it stays anonymous guest memory, committed page by page as the CPU writes it:
// the replay reads textures from guest memory on the CPU (uploads into images of their own), and NVN hands the GPU no other address of a pool. Mario Kart World 1.8.0 makes
// 4,641 MiB of pools before its first frame, of which 765 MiB hold anything that is not zero: a 2.37 GiB texture heap that holds 349 MiB of textures and no buffer,
// 1,183 MiB of physical pools (GPU_NO_ACCESS) that only back virtual pools, 371 MiB of CPU_NO_ACCESS texture pools; placed at Initialize, all of it was committed
// (docs/reference/memory.md "Placed pools commit what the game only reserved"). DM_VK_PLACE_LAZY=0 places every pool at Initialize, as before.
// Large pools are placed by parts (vka_place.h): a pool of at least DM_VK_PLACE_PART_MB (1024; 0 = whole pools, as before) becomes placed memory granule by granule
// (DM_VK_PLACE_GRANULE_MB, 16, counted from the pool's start): the granules the GPU is given an address in, not the whole pool. Pokemon Pokopia makes a 3.4 GiB pool
// before its first frame and gives the GPU a buffer 38 MiB into it: placed whole, its 3.4 GiB of driver memory (committed when allocated) and the rest made the low-memory
// killer end the game before its first frame. NVN gives the GPU an address only by a buffer, a texture or the pool's own address (which places the rest of the pool),
// so a granule no buffer or texture lies in is one the GPU is never sent to. A range given to the GPU across a granule placed earlier and one placed now lies in two
// segments, and lookups over the whole range would fail there (vka_addr: index buffers, indirect arguments, storage buffers): the segments are joined into one at the
// replay's next submission (Joining parts, below)
typedef struct { uintptr_t mem; uint64_t size; seglist segs; int lazy, part; uint64_t id, pbytes; uint32_t nparts, nspan; uint64_t *gmap, f0; } pool_ent;   // f0: the last fence reserved when its first part was placed (parts_grow)   // gmap: a pool placed by parts, one bit a granule placed (under g_pmu)   // lazy: 1 not (wholly) placed yet, 2 being placed (mtl_pool_need); part: placed by parts (pbytes placed so far, in nparts placements); id: unique (two pools may share a start)
static pool_ent *g_pool; static int g_npool, g_poolcap;
static pthread_mutex_t g_pmu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_lzcv = PTHREAD_COND_INITIALIZER;   // g_lzcv: a placement by mtl_pool_need ended
// The ranges of the pools not placed yet (lazy), by pool id, for mtl_pool_need's check that a placed range has none in it (under g_pmu). Not the pools placed by parts:
// one stays lazy until wholly placed, so every ask in its placed parts took the scan (build 467: Ocarina of Time's 305 MiB pool, a texture's ask over and over); its
// parts are its own segments
static struct { uintptr_t lo, hi; uint64_t id; } *g_lzr; static int g_nlzr, g_lzrcap;
static void lzr_add(uintptr_t lo, uint64_t size, uint64_t id) {
    if (g_nlzr == g_lzrcap) { g_lzrcap = g_lzrcap ? 2 * g_lzrcap : 64; g_lzr = realloc(g_lzr, (size_t)g_lzrcap * sizeof *g_lzr); }
    g_lzr[g_nlzr].lo = lo; g_lzr[g_nlzr].hi = lo + (size ? size : 1); g_lzr[g_nlzr++].id = id;
}
static void lzr_del(uint64_t id) { for (int i = 0; i < g_nlzr; i++) if (g_lzr[i].id == id) { g_lzr[i] = g_lzr[--g_nlzr]; return; } }
static int lzr_overlaps(uintptr_t a, uintptr_t e) { for (int i = 0; i < g_nlzr; i++) if (g_lzr[i].lo < e && a < g_lzr[i].hi) return 1; return 0; }
static int pool_why(uintptr_t a, char *o, size_t n) {
    pthread_mutex_lock(&g_pmu);
    int f = -1; for (int i = 0; i < g_npool; i++) if (a >= g_pool[i].mem && a < g_pool[i].mem + g_pool[i].size) { f = i; if (g_pool[i].lazy || g_pool[i].part) break; }
    int k;
    if (f < 0) k = snprintf(o, n, "; in no pool the game has now");
    else { const pool_ent *e = &g_pool[f];
           k = snprintf(o, n, "; in pool %#llx+%#llx: %s", (unsigned long long)e->mem, (unsigned long long)e->size,
                        e->lazy == 2 ? "being placed now" : e->lazy ? "not placed yet (no GPU address taken in it)" : e->part ? "placed by parts, not this one" : "placed, the segment not in the table (being joined?)"); }
    pthread_mutex_unlock(&g_pmu);
    return k;
}
static _Atomic int g_nlazy; static uint64_t g_lazy_bytes, g_pool_id;   // pools not (wholly) placed yet and their bytes not placed (g_lazy_bytes, g_pool_id under g_pmu)
static _Atomic uint64_t g_lzgen = 1;   // bumped when a pool not placed yet comes (mtl_pool_add): mtl_pool_need's per-thread record of ranges with nothing left to place holds while it stands
static int lazy_on(void) { static int v = -1; if (v < 0) { v = VKA_ENV("DM_VK_PLACE_LAZY", 1) != 0; if (!v) VLOG("DM_VK_PLACE_LAZY=0: every memory pool is placed when it is made"); } return v; }
// The default is 1024, or the profile's low_ram_place_part_mb on a low-RAM device (vka_lowram.h)
static uint64_t part_min(void) {
    static int64_t v = -1;
    if (v < 0) {
        int lr = vka_low_ram_place_part_mb();
        v = (int64_t)VKA_ENV("DM_VK_PLACE_PART_MB", lr ? lr : 1024) << 20; if (v < 0) v = 0;
        if (!v) VLOG("DM_VK_PLACE_PART_MB=0: every memory pool is placed whole");
        else if (lr && v == (int64_t)lr << 20) VLOG("memory pools of %d MiB or more are placed by parts (the profile's low_ram_place_part_mb on a low-RAM device)", lr);
    }
    return (uint64_t)v;
}
static uint64_t part_gran(void) {
    static int64_t v = -1;
    if (v < 0) { int64_t m = VKA_ENV("DM_VK_PLACE_GRANULE_MB", 16); if (m < 1) m = 1; v = m << 20; uintptr_t al = pg_align(); v = (v + (int64_t)al - 1) & ~(int64_t)(al - 1); }
    return (uint64_t)v;
}
static int can_place(uint64_t size) { return size && vka_ok() && placed_on() && (V.placed || V.fd_alias); }
// Place [mem, mem+size) (page aligned out): its segments into *l (which may list some already: they take no second reference). Caller holds g_pl. *lg: the placed total
// crossed a 256 MiB step since the last line (*tot). *mine: the bytes this call placed
static int place_pool(uintptr_t mem, uint64_t size, seglist *l, int *lg, uint64_t *tot, uint64_t *mine_out) {
    uintptr_t al = pg_align(), lo = mem & ~(al - 1), hi = (mem + size + al - 1) & ~(al - 1);
    if (lock_whole()) pthread_rwlock_wrlock(&g_rw);
    // The placement's own time and bytes: from here (not the wait for another placement), less the time cover waited for give-backs (pend_wait, which lets other
    // placements run: their bytes are theirs)
    uint64_t b0 = t_place_bytes, tw = mono_ns(); t_pend_ns = 0;
    int placed = cover(lo, hi, l); *tot = g_placed_bytes;
    uint64_t mine = t_place_bytes - b0, waitns = t_pend_ns;
    if (*tot >= g_placed_logged + (256ull << 20) || *tot + (256ull << 20) <= g_placed_logged) { g_placed_logged = *tot; *lg = 1; }
    if (lock_whole()) pthread_rwlock_unlock(&g_rw);
    if (mine) { atomic_fetch_add(&g_place_bytes, mine); atomic_fetch_add(&g_place_n, 1); }
    atomic_fetch_add(&g_place_ns, mono_ns() - tw - waitns);
    if (mine_out) *mine_out = mine;
    return placed;
}
static void placed_line(uint64_t tot) {
    pthread_mutex_lock(&g_pmu); int n = g_npool, nl = atomic_load(&g_nlazy), np = 0; uint64_t lb = g_lazy_bytes;
    for (int i = 0; i < g_npool; i++) if (g_pool[i].lazy && g_pool[i].pbytes) np++;
    pthread_mutex_unlock(&g_pmu);
    VLOG("%.2f GiB of memory pools is placed Vulkan memory (%d pools whole, %d by parts; %d pools, %.2f GiB not placed: no GPU address taken in them yet)", tot / 1073741824.0, n - nl, np, nl, lb / 1073741824.0);
}
static void maps_start(void);
static void rss_start(void); static void heapout_start(void);
void mtl_pool_add(const void *mem, uint64_t size) {
    vka_init(); swap_hooks(); maps_start(); rss_start(); heapout_start();
    if (size) {
        uintptr_t al = pg_align(), plo = (uintptr_t)mem & ~(al - 1), phi = ((uintptr_t)mem + (uintptr_t)size + al - 1) & ~(al - 1);
        give_wait_range(plo, phi);   // ensure any pending async give-back over this address finishes before pool/dirty tracking reuses it
    }
    int placed = 0, lg = 0, lazy = 0, part = 0; uint64_t t0 = mono_ns(), tot = 0; seglist l = {0};
    sl_work work = {0};
    if (can_place(size) && lazy_on()) { lazy = 1; part = vkp_by_parts(size, part_min(), part_gran()); }
    else if (can_place(size)) {
        pthread_mutex_lock(&g_pmu); sl_begin(&work, &l); pthread_mutex_unlock(&g_pmu);
        pthread_mutex_lock(&g_pl); placed = place_pool((uintptr_t)mem, size, &l, &lg, &tot, NULL); pthread_mutex_unlock(&g_pl);
    }
    else placed = vka_addr((uintptr_t)mem, size, NULL, NULL, NULL);   // the selftest's mapped allocation
    pthread_mutex_lock(&g_pmu);
    if (work.list) sl_end(&work);
    if (g_npool == g_poolcap) { g_poolcap = g_poolcap ? g_poolcap * 2 : 64; g_pool = realloc(g_pool, (size_t)g_poolcap * sizeof *g_pool); }
    g_pool[g_npool++] = (pool_ent){(uintptr_t)mem, size, l, lazy, part, ++g_pool_id, 0, 0, 0, part ? calloc((size_t)(size / part_gran() / 64 + 1), 8) : NULL};
    if (lazy) { atomic_fetch_add(&g_nlazy, 1); g_lazy_bytes += size; atomic_fetch_add(&g_lzgen, 1); if (!part) lzr_add((uintptr_t)mem, size, g_pool_id); }
    static int nlog; int first = nlog++ < 8;
    pthread_mutex_unlock(&g_pmu);
    if (lazy) {
        static _Atomic int once, oncep;
        if (!atomic_exchange(&once, 1)) VLOG("memory pool %p+%#llx: placed when the GPU is first given an address in it (DM_VK_PLACE_LAZY)", mem, (unsigned long long)size);
        if (part && !atomic_exchange(&oncep, 1)) VLOG("memory pool %p+%#llx: placed by parts of %llu MiB, those the GPU is given an address in (pools of %llu MiB and more; DM_VK_PLACE_PART_MB, DM_VK_PLACE_GRANULE_MB)",
                                                      mem, (unsigned long long)size, (unsigned long long)(part_gran() >> 20), (unsigned long long)(part_min() >> 20));
        return;
    }
    VkDeviceAddress bda = 0; vka_addr((uintptr_t)mem, 1, NULL, NULL, &bda);
    if (!placed) { static _Atomic int nred; if (size && atomic_fetch_add(&nred, 1) < 8) VRED("memory pool %p+%#llx is not in placed memory: the GPU does not see it", mem, (unsigned long long)size); }
    else if (first) VLOG("memory pool %p+%#llx placed at device address %#llx (%.1f ms)", mem, (unsigned long long)size, (unsigned long long)bda, (mono_ns() - t0) / 1e6);
    if (lg) placed_line(tot);
}
// The GPU is given [addr, addr+len) (why: by what): every pool not placed yet that overlaps it is placed now, whole (its other addresses follow from this one), or, for a
// pool placed by parts, the granules [addr, addr+len) touches. Returns once they are placed, also when another thread is placing one of them
// Ranges a thread asked for with nothing left to place (no pool not placed yet overlaps them, or the parts they touch are placed), while g_lzgen stands (direct-mapped by
// 64 KiB block): the asks that keep missing one placed segment (a buffer past its pool's end, one across two segments, a buffer of a sparse virtual pool) skip the scan of every pool
enum { NNEG = 64, NDONE = 8 };
// [a, e) of pool p (placed by parts) lies in granules all placed already: nothing to place, and no wait for a placement of another part (caller holds g_pmu)
static int parts_placed(const pool_ent *p, uintptr_t a, uintptr_t e) {
    if (!p->gmap) return 0;
    uint64_t g = part_gran(), s = a > p->mem ? a - p->mem : 0, t = (e < p->mem + p->size ? e : p->mem + p->size) - p->mem;
    if (t <= s) return 1;
    for (uint64_t k = s / g; k <= (t - 1) / g; k++) if (!(p->gmap[k >> 6] >> (k & 63) & 1)) return 0;
    return 1;
}
static void parts_mark(pool_ent *p, uintptr_t lo, uintptr_t hi) {   // caller holds g_pmu
    if (!p->gmap || hi <= lo) return;
    uint64_t g = part_gran();
    for (uint64_t k = (lo - p->mem) / g; k <= (hi - 1 - p->mem) / g; k++) p->gmap[k >> 6] |= 1ull << (k & 63);
}
// Joining parts. A range the GPU is given across a part placed earlier and one placed now lies in two segments (two VkDeviceMemory, two VkBuffers, device addresses
// that do not follow on), and lookups that need it in one piece fail: an index buffer or indirect arguments skip the draw, a storage buffer is cut at the first
// segment's end. Pokemon Pokopia's 3.4 GiB pool met it about once a run, and four draws a frame skipped for an index buffer in it 168 s in were a Pokemon with missing
// textures (v0.2.6). So the ask that makes such a range (mtl_pool_need) queues its segments to be joined: one new allocation over all of them, mapped placed over their
// range with their bytes, and the old ones freed. The join cannot be made where the ask is: the GPU may still read or write the old memory (a write after the copy
// would be lost, a CPU write after the swap unseen by work recorded before it), and the replay thread may be recording commands that name the old buffers. So it is
// made on the replay thread at the start of a submission (vka_mem_join_due from vka_rp_sub_begin), where nothing recorded is held back (every part, submission and
// upload batch was handed to the queue: commits are synchronous, the upload batch is flushed first) and the queue is waited idle. The game reaches the new range
// only by the buffer it just made, and its commands that name it come in a later submission, which begins with the join. Every cache of segment handles or device
// addresses (the lookup caches, raw global memory's table, the descriptor memo) is keyed by the table's generation, which the join bumps.
// Not taken: VK_EXT_map_memory_placed maps one allocation at one address, so a segment cannot grow in place; a sparse buffer over the whole pool (one VkBuffer, its
// parts bound granule by granule) needs sparseResidencyBuffer and queue binds ordered with the replay, which the drivers in use do not all have; copying the range into
// scratch for each draw would need render passes broken for the copy and still leave storage buffers written across the parts.
// Cost: a wait for the queue once per submission that has joins to make (they are rare: the parts are 16 MiB granules and most buffers are small), and for a moment the
// joined bytes twice (the new allocation before the old ones are freed): at most DM_VK_PLACE_JOIN_MB (256) a join; a larger run stays in parts ([RED], as before;
// 0 = no joins). Only segments the pool alone holds are joined (a segment shared with another pool keeps its own memory). Pools placed whole after parts are not
// joined either (a whole-pool ask: every range across the parts' ends; their bytes would be the whole pool twice)
enum { NJOIN = 32 };
static struct { uint64_t id; uintptr_t a, e; const char *why; } g_join[NJOIN];   // the asks across parts, by pool (under g_pmu)
static int g_njoin; static _Atomic int g_join_n;   // (g_join_n: the count, read without the lock by vka_mem_join_due)
static uint64_t join_cap(void) { static int64_t v = -1; if (v < 0) { v = (int64_t)VKA_ENV("DM_VK_PLACE_JOIN_MB", 256) << 20; if (v < 0) v = 0; if (!v) VLOG("DM_VK_PLACE_JOIN_MB=0: parts of a pool that a range given to the GPU lies across are not joined"); } return (uint64_t)v; }
static int join_queue(uint64_t id, uintptr_t a, uintptr_t e, const char *why) {   // caller holds g_pmu; 0 = not queued
    for (int j = 0; j < g_njoin; j++) if (g_join[j].id == id && g_join[j].a == a && g_join[j].e == e) return 1;   // (queued already)
    if (!join_cap() || g_njoin == NJOIN) return 0;
    g_join[g_njoin++] = (typeof(g_join[0])){id, a, e, why}; atomic_store(&g_join_n, g_njoin);
    return 1;
}
typedef struct { uint64_t gen; uintptr_t a, e; int join; } negent;   // join, 1 = the recorded ask was a joining one (vka_place.h vkp_neg_hit)
static __thread negent t_neg[NNEG];
// [a, e) lies in parts of pool *p that were all placed by earlier asks (a buffer made over two parts that two other buffers placed): no placement, but it may lie across
// two of them as well. Called without the locks
static void join_placed(const pool_ent *p, uintptr_t a, uintptr_t e, const char *why) {
    uintptr_t sa = a > p->mem ? a : p->mem, se = e < p->mem + p->size ? e : p->mem + p->size;
    if (se <= sa || vka_addr(sa, se - sa, NULL, NULL, NULL)) return;
    pthread_mutex_lock(&g_pmu); int q = join_queue(p->id, sa, se, why); pthread_mutex_unlock(&g_pmu);
    static _Atomic int n; int k = atomic_fetch_add(&n, 1);
    if (q && (k < 4 || !(k & 63))) VLOG("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across parts placed earlier: they are joined into one at the replay's next submission",
                                        (unsigned long)p->mem, (unsigned long long)p->size, (unsigned long)a, (unsigned long)(e - a), why);
    else if (!q && k < 8) VRED("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across parts placed earlier, which are not joined (%s): lookups over the whole range fail (draws that need it in one piece are skipped)",
                               (unsigned long)p->mem, (unsigned long long)p->size, (unsigned long)a, (unsigned long)(e - a), why, join_cap() ? "more than 32 joins waiting" : "DM_VK_PLACE_JOIN_MB=0");
}
// Placed for the GPU, joined only for one that needs the range in one piece. A texture's own storage is never looked up in one piece
// (vka_tex.c reads it on the CPU through staging; raw global memory finds each address's segment on its own; a linear texture's write-back and a buffer texture ask for
// themselves, hle_nvn.c), so its ask places the parts and queues no join: Kirby and the Forgotten Land's 1.4 GiB shader-code pool grew one segment to 352 MiB by
// joins for textures, each join longer than the last (17 to 84 ms of a frame), until one more was past DM_VK_PLACE_JOIN_MB and refused ([RED] … which are not joined).
// A command that names an address in the range still asks with join (mtl_pool_need), and joins its own range then
static void pool_need(const void *addr, uint64_t len, const char *why, int join);
void mtl_pool_need(const void *addr, uint64_t len, const char *why) { pool_need(addr, len, why, 1); }
void mtl_pool_place(const void *addr, uint64_t len, const char *why) { pool_need(addr, len, why, 0); }
// DM_VK_PLACE_GROW (live; default 1; 0: joined later, as before 2.0.729): an ask that lies across parts placed since the game's last submission. No command the game has submitted can
// name them, so they are given back and one part is placed over them and the ask, instead of a part beside them and a join of all of them at the next submission, which holds
// their bytes twice. Ocarina of Time makes an area's terrain pool so at every load: a buffer of 64 bytes, one of 32-51 MiB, then one of 64-180 MiB to the pool's end. The join
// took 90-280 ms on a Thor of 16 GB and 2.8 s on one of 8 GB, whose 214 MiB twice came with 150 MiB left (2.0.728, 2026-12-22; the run before was killed with the third part
// just placed). Called under g_pl, given up while the parts go (a give-back waits for fences). *lo, *hi: the ask's granules, grown over the parts; returns the bytes given back
static uint64_t parts_grow(const pool_ent *pe, seglist *l, uint64_t *lo, uint64_t *hi, segvec *was) {
    if (!pe->nparts || !l->n || pe->f0 != vka_fence_last() || !VKA_ENV("DM_VK_PLACE_GROW", 1)) return 0;
    uint64_t a = *lo, e = *hi, n = 0; int cnt = 0;
    for (int j = 0; j < l->n; j++) { int k = sg_find(l->lo[j]); if (k < 0 || g_sg[k].lo != l->lo[j]) return 0;
        if (g_sg[k].hi <= *lo || g_sg[k].lo >= *hi) continue;
        if (g_sg[k].refs != 1 || g_sg[k].lo < (pe->mem & ~(pg_align() - 1)) || g_sg[k].hi > ((pe->mem + pe->size + pg_align() - 1) & ~(uint64_t)(pg_align() - 1))) return 0;   // (another pool's too)
        if (g_sg[k].lo < a) a = g_sg[k].lo;
        if (g_sg[k].hi > e) e = g_sg[k].hi;
        n += g_sg[k].hi - g_sg[k].lo; cnt++; }
    if (!cnt || e - a > join_cap()) return 0;
    segvec v = {0};
    pthread_rwlock_wrlock(&g_rw);
    for (int j = 0; j < l->n;) { int k = sg_find(l->lo[j]);
        if (g_sg[k].hi <= *lo || g_sg[k].lo >= *hi) { j++; continue; }
        detach(k, &v); l->lo[j] = l->lo[--l->n]; }
    pthread_rwlock_unlock(&g_rw);
    was->s = malloc((size_t)v.n * sizeof *was->s); if (was->s) { memcpy(was->s, v.s, (size_t)v.n * sizeof *v.s); was->n = v.n; }
    pthread_mutex_unlock(&g_pl); unplace_all_(&v, 1); pthread_mutex_lock(&g_pl);
    *lo = a; *hi = e; return n;
}
static void pool_need(const void *addr, uint64_t len, const char *why, int join) {
    if (!atomic_load_explicit(&g_nlazy, memory_order_relaxed)) return;
    uintptr_t a = (uintptr_t)addr, e = a + (len ? len : 1);
    if (e < a) e = UINTPTR_MAX;
    negent *ng = &t_neg[(a >> 16) & (NNEG - 1)];
    uint64_t gen = atomic_load_explicit(&g_lzgen, memory_order_acquire);
    if (vkp_neg_hit(ng->gen, ng->a, ng->e, ng->join, gen, a, e, join)) return;   // a record left by mtl_pool_place does not answer a joining ask
    // Placed already (the common case: one lookup, cached per thread), and no pool not placed yet in it. The range may lie in another pool's segment (two pools may
    // share a start: a pool made where a finalized one's segment still stands, or one in a grown segment): the new pool is placed too, which takes its own reference.
    // Returning on the lookup alone (to build 466) left it not placed: once the other pool was finalized and its segment given back, the new pool's draws missed it
    // ([RED] vertex stream / index buffer … not in placed guest RAM; in pool …: not placed yet), Ocarina of Time at the fishing pond, 2026-12-01
    if (vka_addr(a, e - a, NULL, NULL, NULL)) {
        pthread_mutex_lock(&g_pmu); int lz = lzr_overlaps(a, e); pthread_mutex_unlock(&g_pmu);
        if (!lz) { *ng = (negent){gen, a, e, 1}; return; }   // (one segment: nothing to join either)
        static _Atomic int nl; if (atomic_fetch_add(&nl, 1) < 8) VLOG("the GPU is given %#lx+%#lx (%s), placed memory, with a pool not placed yet in it (sharing another pool's segment): it is placed too, with its own reference", (unsigned long)a, (unsigned long)(e - a), why);
    }
    uint64_t done[NDONE]; int ndone = 0;   // pools placed by parts this call has placed its part of (each is still not wholly placed: the scan skips it)
    for (;;) {
        pthread_mutex_lock(&g_pmu);
        int k = -1, busy = 0; pool_ent cp = {0};   // cp: a pool whose parts [a, e) lies in are all placed (one segment, or a join to queue)
        for (int i = 0; i < g_npool; i++) if (g_pool[i].lazy && g_pool[i].mem < e && a < g_pool[i].mem + (g_pool[i].size ? g_pool[i].size : 1)) {
            int skip = 0; for (int j = 0; j < ndone; j++) if (done[j] == g_pool[i].id) skip = 1;
            if (skip) continue;
            if (parts_placed(&g_pool[i], a, e)) { if (!cp.id && g_pool[i].lazy == 1) cp = g_pool[i]; continue; }
            if (g_pool[i].lazy == 2) busy = 1; else { k = i; break; }
        }
        if (k < 0 && busy) { pthread_cond_wait(&g_lzcv, &g_pmu); pthread_mutex_unlock(&g_pmu); continue; }
        if (k < 0) { *ng = (negent){gen, a, e, join}; pthread_mutex_unlock(&g_pmu); if (cp.id && join) join_placed(&cp, a, e, why); return; }   // (gen read before the scan: a pool added since bumped it)
        if (ndone == NDONE) { pthread_mutex_unlock(&g_pmu); static _Atomic int nr; if (!atomic_fetch_add(&nr, 1)) VRED("the GPU is given %#lx+%#lx across more than %d memory pools placed by parts: the rest is not placed", (unsigned long)a, (unsigned long)(e - a), NDONE); return; }
        pool_ent pe = g_pool[k]; g_pool[k].lazy = 2;
        sl_work work;
        seglist l = pe.segs;
        g_pool[k].segs = (seglist){0};
        sl_begin(&work, &l);
        pthread_mutex_unlock(&g_pmu);
        uint64_t plo = pe.mem, phi = pe.mem + pe.size;
        int whole = !(pe.part && vkp_part(pe.mem, pe.size, a, e, part_gran(), &plo, &phi));
        int lg = 0, span = 0, joinq = 0; uint64_t tot = 0, t0 = mono_ns(), mine = 0;   // (l: the parts it holds already)
        uintptr_t sa = a > pe.mem ? a : pe.mem, se = e < pe.mem + pe.size ? e : pe.mem + pe.size;   // the ask in the pool
        if (whole && pe.part) VLOG("memory pool %#lx+%#llx (placed by parts): placing the rest of it whole (%.0f MiB) for %#lx+%#lx (%s)", (unsigned long)pe.mem, (unsigned long long)pe.size,
                                   (pe.size - pe.pbytes) / 1048576.0, (unsigned long)a, (unsigned long)(e - a), why);   // (before: it takes seconds for a pool of GiB)
        pthread_mutex_lock(&g_pl);
        uint64_t f0 = pe.nparts ? pe.f0 : vka_fence_last(), wlo = plo, whi = phi; segvec was = {0};
        uint64_t grown = whole || !join ? 0 : parts_grow(&pe, &l, &plo, &phi, &was);
        int placed = place_pool(plo, phi - plo, &l, &lg, &tot, &mine);
        if (grown && !placed) {   // no memory for one part over all of it: the parts as they were, then the ask's own
            for (int i = 0; i < was.n; i++) place_pool(was.s[i].lo, was.s[i].hi - was.s[i].lo, &l, &lg, &tot, NULL);
            plo = wlo; phi = whi; placed = place_pool(plo, phi - plo, &l, &lg, &tot, &mine); grown = 0;
        }
        free(was.s); mine -= grown < mine ? grown : mine;
        if (placed && !whole && join) span = !vka_addr(sa, se - sa, NULL, NULL, NULL);   // (an ask that only places has nothing to report)
        pthread_mutex_unlock(&g_pl);
        pthread_mutex_lock(&g_pmu);   // (mtl_pool_del waits while the pool is being placed: it is still in the table)
        sl_end(&work);
        uint32_t nparts = 0, nspan = 0;
        for (int i = 0; i < g_npool; i++) if (g_pool[i].id == pe.id) {
            pool_ent *p = &g_pool[i]; p->segs = l;
            if (whole && (placed || !pe.part)) { g_lazy_bytes -= pe.size - (pe.pbytes < pe.size ? pe.pbytes : pe.size); p->lazy = 0; atomic_fetch_sub(&g_nlazy, 1); if (!pe.part) lzr_del(pe.id); }
            else {   // a part, or a whole placement of a pool placed by parts that failed: it stays not wholly placed, what was placed counted
                uint64_t m = mine < pe.size - p->pbytes ? mine : pe.size - p->pbytes; p->pbytes += m; g_lazy_bytes -= m; p->lazy = 1;
                if (placed && !whole) parts_mark(p, plo, phi);
            }
            if (mine) p->nparts++;
            p->f0 = f0;
            if (span) { p->nspan++; joinq = join_queue(pe.id, sa, se, why); }
            nparts = p->nparts; nspan = span ? p->nspan : 0;
            break;
        }
        if ((!whole || pe.part) && ndone < NDONE) done[ndone++] = pe.id;
        pthread_cond_broadcast(&g_lzcv);
        static int nlog; int first = nlog++ < 8 || (whole && (pe.pbytes || pe.part));   // (a pool placed by parts placed whole: always said, with the ask that did it)
        pthread_mutex_unlock(&g_pmu);
        if (!placed) { static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("memory pool %#lx+%#llx is not in placed memory: the GPU does not see it", (unsigned long)pe.mem, (unsigned long long)pe.size); }
        else if (whole && pe.pbytes) VLOG("memory pool %#lx+%#llx placed whole after %u parts (%.0f MiB) when the GPU was given %#lx+%#lx (%s; %.1f ms): ranges across the parts' ends lie in two segments",
                                         (unsigned long)pe.mem, (unsigned long long)pe.size, nparts, pe.pbytes / 1048576.0, (unsigned long)a, (unsigned long)(e - a), why, (mono_ns() - t0) / 1e6);
        else if (whole && first) VLOG("memory pool %#lx+%#llx placed when the GPU was given %#lx+%#lx (%s; %.1f ms)", (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)a, (unsigned long)(e - a), why, (mono_ns() - t0) / 1e6);
        else if (!whole && mine && (nparts <= 8 || !(nparts & 63)))
            VLOG("memory pool %#lx+%#llx: part %u, %#llx+%#llx (%.0f MiB), placed when the GPU was given %#lx+%#lx (%s; %.1f ms; %.0f MiB of the pool placed)", (unsigned long)pe.mem, (unsigned long long)pe.size, nparts,
                 (unsigned long long)plo, (unsigned long long)(phi - plo), mine / 1048576.0, (unsigned long)a, (unsigned long)(e - a), why, (mono_ns() - t0) / 1e6, (pe.pbytes + mine) / 1048576.0);
        if (grown) { static _Atomic int ngr; int k = atomic_fetch_add(&ngr, 1); if (k < 8 || !(k & 63)) VLOG("memory pool %#lx+%#llx: that part made in one piece with %.0f MiB placed since the game's last submission (DM_VK_PLACE_GROW)", (unsigned long)pe.mem, (unsigned long long)pe.size, grown / 1048576.0); }
        if (span && joinq && (nspan <= 4 || !(nspan & 63))) VLOG("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across two of its parts: they are joined into one at the replay's next submission (%u so far)",
                                                               (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)a, (unsigned long)(e - a), why, nspan);
        else if (span && !joinq) { static _Atomic int nr; if (atomic_fetch_add(&nr, 1) < 8) VRED("memory pool %#lx+%#llx (placed by parts): the GPU is given %#lx+%#lx (%s) across two of its parts, which are not joined (%s): lookups over the whole range fail (draws that need it in one piece are skipped)",
                                     (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)a, (unsigned long)(e - a), why, join_cap() ? "more than 32 joins waiting" : "DM_VK_PLACE_JOIN_MB=0"); }
        if (lg) placed_line(tot);
    }
}
static void lazy_release_note(uintptr_t lo, uintptr_t hi) {
    pthread_mutex_lock(&g_pmu);   // pools not placed yet (DM_VK_PLACE_LAZY) over the range: their storage leaves the guest too
    for (int i = 0; i < g_npool; i++) if (g_pool[i].lazy && g_pool[i].mem < hi && lo < g_pool[i].mem + g_pool[i].size) {
        static _Atomic int nred; if (atomic_fetch_add(&nred, 1) < 8) VRED("guest memory %#lx+%#lx is given back under live pool memory %#lx+%#llx (not placed): its textures read zeros there", (unsigned long)lo, (unsigned long)(hi - lo), (unsigned long)g_pool[i].mem, (unsigned long long)g_pool[i].size);
    }
    pthread_mutex_unlock(&g_pmu);
}
void mtl_pool_del(const void *mem) {
    pool_ent e = {0}; sl_work work = {0};
    pthread_mutex_lock(&g_pmu);
    for (int i = 0; i < g_npool; i++) if (g_pool[i].mem == (uintptr_t)mem) {
        if (g_pool[i].lazy == 2) { pthread_cond_wait(&g_lzcv, &g_pmu); i = -1; continue; }   // being placed (mtl_pool_need): its segments are given back below once it is
        e = g_pool[i]; g_pool[i] = g_pool[--g_npool];
        if (e.segs.n) sl_begin(&work, &e.segs);
        if (e.lazy == 1) { atomic_fetch_sub(&g_nlazy, 1); lzr_del(e.id); g_lazy_bytes -= e.size - (e.pbytes < e.size ? e.pbytes : e.size); }   // (a pool placed by parts: its parts are in segs)
        break;
    }
    pthread_mutex_unlock(&g_pmu);
    free(e.gmap);
    if (!work.list) { free(e.segs.lo); fb_gone((uintptr_t)mem, (uintptr_t)mem + e.size, 1); return; }
    segvec v = {0}; uint64_t t0 = mono_ns();
    pthread_mutex_lock(&g_pl);
    pthread_mutex_lock(&g_pmu); sl_end(&work); pthread_mutex_unlock(&g_pmu);
    pthread_rwlock_wrlock(&g_rw); uncover(&e.segs, &v); pthread_rwlock_unlock(&g_rw); pthread_mutex_unlock(&g_pl);
    if (!give_enqueue(&v)) unplace_all(&v);
    atomic_fetch_add(&g_give_ns, mono_ns() - t0);
    fb_gone((uintptr_t)mem, (uintptr_t)mem + e.size, 1);
}
// Joining parts (see above). Segments k0..k1 (end to end) into one: a new allocation of the guest type mapped placed over their range with
// their bytes. Caller holds g_pl, on the replay thread at a submission's start with the queue idle (vka_mem_join_due). 1 = joined, 0 = not (the parts as they were)
static void join_finish(seg_t *sp, seg_t *old, int cnt);
static int join(int k0, int k1) {
    uintptr_t lo = g_sg[k0].lo, hi = g_sg[k1].hi; size_t n = hi - lo; int cnt = k1 - k0 + 1;
    seg_t s = {lo, hi, .refs = 1}; VkMemoryRequirements mr; VkResult r; void *p = NULL;
    if (!(s.buf = seg_buffer(n))) return 0;
    vk.vkGetBufferMemoryRequirements(V.dev, s.buf, &mr);
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = V.bda ? &af : NULL, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
    if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1) || (mr.size > n && !V.placed_range) || (r = vk.vkAllocateMemory(V.dev, &ai, NULL, &s.mem))) {
        VRED("joining pool memory %#lx+%#zx: no allocation for it (%.2f GiB placed): its %d parts stay apart", (unsigned long)lo, n, g_placed_bytes / 1073741824.0, cnt);
        vk.vkDestroyBuffer(V.dev, s.buf, NULL); return 0;
    }
    vk.vkBindBufferMemory(V.dev, s.buf, s.mem, 0);
    if (vk.vkMapMemory(V.dev, s.mem, 0, VK_WHOLE_SIZE, 0, &p) || !p) { VRED("joining pool memory %#lx+%#zx: vkMapMemory failed", (unsigned long)lo, n); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL); return 0; }
    // At the game's own address on a driver without placed maps: an exported allocation made now, so a refused own address can still be mapped over the range (the
    // exported alias's way) once the parts are freed; without one the join is not made
    int own = own_on(); vka_fd_memory ins = {.fd = -1};
    if (own && !V.placed && (!V.fd_alias || vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &ins))) {
        vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL);
        VRED("joining pool memory %#lx+%#zx: no exported allocation to fall back on (%.2f GiB placed): its %d parts stay apart", (unsigned long)lo, n, g_placed_bytes / 1073741824.0, cnt); return 0;
    }
    seg_t *old = malloc((size_t)cnt * sizeof *old); if (!old) { if (ins.fd >= 0) vka_fd_destroy(&vk, V.dev, &ins); vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL); return 0; }
    memcpy(old, &g_sg[k0], (size_t)cnt * sizeof *old);
    nvn_dirty_hold((const void *)lo, n);   // (as place: no protection of the tracker's in the range until the swap ends)
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN);
    if (!prot_known(pr, &npr, lo, hi)) {   // every page is placed memory, so every run is mapped: runs not known are not copied blind (a page with no access would fault here)
        nvn_dirty_unhold(); free(old); if (ins.fd >= 0) vka_fd_destroy(&vk, V.dev, &ins); vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL);
        VRED("joining pool memory %#lx+%#zx: its protections could not be read: its %d parts stay apart", (unsigned long)lo, n, cnt); return 0;
    }
    // Out of the table first: a lookup meanwhile misses (and a CPU access waits in the swap's fault hook) rather than taking a buffer about to be freed
    pthread_rwlock_wrlock(&g_rw);
    atomic_fetch_add(&g_sg_gen, 1);
    memmove(&g_sg[k0], &g_sg[k1 + 1], (size_t)(g_nsg - k1 - 1) * sizeof *g_sg); g_nsg -= cnt;
    pthread_rwlock_unlock(&g_rw);
    // The flat window: the parts unbound, and the unbind waited for, before their memory is freed. Bound, the kernel driver keeps a part's memory (and its address:
    // an own-address part's range stays taken, so the joined memory there was refused) after vkFreeMemory, and a later batch that rebinds or unbinds over memory freed
    // so lost the device (build 464 on the Thor Max, 2026-12-01). The queue is idle and the parts are out of the table: nothing reads them meanwhile
    if (g_flatw) {
        int bound = 0; for (int i = 0; i < cnt; i++) if (!old[i].fd_alias) { flatw_bind(old[i].lo, old[i].hi, VK_NULL_HANDLE, 0); bound = 1; }
        if (bound && !vks_flush_sync()) VRED("joining pool memory %#lx+%#zx: the flat window's unbind of its parts timed out", (unsigned long)lo, n);
    }
    swap_begin(lo, hi);
    prot_readonly(pr, npr);   // writers wait in the fault hook from here
    for (int i = 0; i < npr; i++) if (!(pr[i].prot & PROT_READ)) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, PROT_READ);   // (a page with no access: its bytes are the GPU's too)
    memcpy(p, (const void *)lo, n);   // (the map stays until the joined memory is in place: an own-address one copies from it)
    // The old memory freed before the new is mapped over its range: the Adreno driver's vkFreeMemory takes the placed range down even after an unmap with
    // VK_MEMORY_UNMAP_RESERVE_BIT_EXT (unplace), so freed later it would take the new map down. The queue is idle: nothing on the GPU uses it
    atomic_fetch_add(&vka_seg_gen, 1);   // (views over the old buffers are made again, vka_tbuf.c)
    for (int i = 0; i < cnt; i++) { if (!old[i].own) unmap_placed(old[i].mem); vk.vkDestroyBuffer(V.dev, old[i].buf, NULL); vk.vkFreeMemory(V.dev, old[i].mem, NULL); }
    // At the game's own address (DM_VK_PLACE_OWN): the parts' range given up (a reservation the driver kept, or the hole their free left), the joined memory made there
    // with the bytes the new allocation already holds; refused, the placed-map way below
    int ok = 0; VkResult own_r = VK_SUCCESS;
    if (own) {
        seg_t o = {lo, hi, .refs = 1};
        if (!syscall(__NR_munmap, lo, n) && !(own_r = own_alloc(lo, n, &o))) {
            memcpy((void *)lo, p, n);
            vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL);
            s = o; ok = 1;
        } else if (ins.fd >= 0) {   // refused, no placed maps: the insurance mapped over the range (as join_alias)
            memcpy(ins.mapped, p, n);
            void *q = (void *)syscall(__NR_mmap, lo, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, ins.fd, 0);
            if (q != (void *)lo) die("joining pool memory %#lx+%#zx (exported alias after a refused own address): the map over the range failed (errno %d)", (unsigned long)lo, n, errno);
            vk.vkUnmapMemory(V.dev, s.mem); vk.vkDestroyBuffer(V.dev, s.buf, NULL); vk.vkFreeMemory(V.dev, s.mem, NULL);
            s = (seg_t){lo, hi, .mem = ins.mem, .buf = ins.buf, .refs = 1, .fd_alias = 1}; ok = 1;
        }
    }
    if (ins.fd >= 0) { if (s.fd_alias) close(ins.fd); else vka_fd_destroy(&vk, V.dev, &ins); ins.fd = -1; }   // (the insurance unused: freed)
    if (!ok) { vk.vkUnmapMemory(V.dev, s.mem); unmap_note(p); }
    if (!ok) sw_hole_check(lo, n, !own, "joining pool memory");   // (after an own-address try the range was given up here: no lesson about the driver)
    for (int t = 0; t < 2 && !ok; t++) {
        VkMemoryMapPlacedInfoEXT pi = {VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = (void *)lo};
        VkMemoryMapInfoKHR mi = {VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT, .memory = s.mem, .offset = 0, .size = V.placed_range ? n : VK_WHOLE_SIZE};
        void *q = NULL;
        if (!(r = vk.vkMapMemory2KHR(V.dev, &mi, &q)) && q == (void *)lo) ok = 1;
        else if (!r) unmap_placed(s.mem);
    }
    // The parts are freed and the bytes are only in the new memory: without its map the CPU would lose them (as compact)
    if (!ok) die("joining pool memory %#lx+%#zx: the placed map failed (%d) after its parts were freed", (unsigned long)lo, n, r);
    prefault(lo, hi);   // before any protection splits it (see prefault)
    prot_apply(pr, npr);
    swap_end_ok(0);   // (the read-only pass over pages with no access is not in a snapshot: marked)
    swap_end();
    nvn_dirty_unhold();
    prefault_line();
    if (own) { if (s.own) g_own_join++; else own_note(0, own_r, lo, n); }
    join_finish(&s, old, cnt);
    return 1;
}
// The table and the pools' lists after a join: the new segment in, every pool that referenced a part referencing it instead (caller holds g_pl; frees old)
static void join_finish(seg_t *sp, seg_t *old, int cnt) {
    seg_t s = *sp; uintptr_t lo = s.lo;
    flatw_bind(s.lo, s.hi, s.mem, s.fd_alias);   // (its parts were unbound before they were freed: join)
    if (V.bda) { VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.buf}; s.bda = vk.vkGetBufferDeviceAddress(V.dev, &bai); }
    pthread_mutex_lock(&g_pmu);
    int nrefs = 0;
    sl_work *wip = g_sl_work;
    for (int p = 0; p < g_npool || wip; p++) {
        seglist *sl;
        if (p < g_npool) sl = &g_pool[p].segs;
        else { sl = wip->list; wip = wip->next; }
        int hit = 0, w = 0;
        for (int j = 0; j < sl->n; j++) {
            int gone = 0;
            for (int i = 0; i < cnt; i++) if (sl->lo[j] == old[i].lo) { gone = 1; hit = 1; break; }
            if (!gone) sl->lo[w++] = sl->lo[j];
        }
        sl->n = w;
        if (hit) { sl_add(sl, lo); nrefs++; }
    }
    pthread_mutex_unlock(&g_pmu);
    s.refs = nrefs > 0 ? nrefs : 1;
    pthread_rwlock_wrlock(&g_rw); sg_insert(&s); pthread_rwlock_unlock(&g_rw);   // (the placed bytes are the same)
    free(old);
}
// Joining parts on a driver without placed maps (the exported alias, vka_fd_alias.h: the host maps the memory's fd at the guest address itself): one new exported
// allocation over the range, the bytes copied into its driver map, its fd mapped over the range (MAP_FIXED replaces the parts' own maps), then the parts freed (their
// driver maps live elsewhere, so freeing them takes nothing in the guest range down). The swap as in join. Before this, a range the GPU is given across two parts of a
// pool placed by parts stayed apart on such a driver: Kirby and the Forgotten Land on the Adreno 740's system driver skipped the draws of textures in its 1.4 GiB pool
// that lie across a 16 MiB part's end (missing background textures; `which are not joined (a part is an exported alias)`, 2026-11-13)
static int join_alias(int k0, int k1) {
    uintptr_t lo = g_sg[k0].lo, hi = g_sg[k1].hi; size_t n = hi - lo; int cnt = k1 - k0 + 1;
    vka_fd_memory ex; VkResult r = vka_fd_create(&vk, V.pd, V.dev, &V.memp, n, V.bda, &ex);
    if (r) { VRED("joining pool memory %#lx+%#zx (exported alias): no allocation for it (%d; %.2f GiB placed): its %d parts stay apart", (unsigned long)lo, n, r, g_placed_bytes / 1073741824.0, cnt); return 0; }
    seg_t s = {lo, hi, .mem = ex.mem, .buf = ex.buf, .refs = 1, .fd_alias = 1};
    seg_t *old = malloc((size_t)cnt * sizeof *old); if (!old) { vka_fd_destroy(&vk, V.dev, &ex); return 0; }
    memcpy(old, &g_sg[k0], (size_t)cnt * sizeof *old);
    nvn_dirty_hold((const void *)lo, n);
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN);
    if (!prot_known(pr, &npr, lo, hi)) {
        nvn_dirty_unhold(); free(old); vka_fd_destroy(&vk, V.dev, &ex);
        VRED("joining pool memory %#lx+%#zx (exported alias): its protections could not be read: its %d parts stay apart", (unsigned long)lo, n, cnt); return 0;
    }
    pthread_rwlock_wrlock(&g_rw);
    atomic_fetch_add(&g_sg_gen, 1);
    memmove(&g_sg[k0], &g_sg[k1 + 1], (size_t)(g_nsg - k1 - 1) * sizeof *g_sg); g_nsg -= cnt;
    pthread_rwlock_unlock(&g_rw);
    swap_begin(lo, hi);
    prot_readonly(pr, npr);   // writers wait in the fault hook from here
    for (int i = 0; i < npr; i++) if (!(pr[i].prot & PROT_READ)) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, PROT_READ);
    memcpy(ex.mapped, (const void *)lo, n);
    void *q = (void *)syscall(__NR_mmap, lo, n, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_FIXED, ex.fd, 0);
    // A failed MAP_FIXED may have taken the parts' maps down already, and the bytes are in the new memory only: as join, the host stops rather than lose them
    if (q != (void *)lo) die("joining pool memory %#lx+%#zx (exported alias): the map of the new memory over the range failed (errno %d)", (unsigned long)lo, n, errno);
    close(ex.fd);
    for (int i = 0; i < cnt; i++) seg_free(&old[i], 1, 0);   // (the queue is idle: vka_mem_join_due)
    prefault(lo, hi);
    prot_apply(pr, npr);
    swap_end_ok(0);
    swap_end();
    nvn_dirty_unhold();
    prefault_line();
    join_finish(&s, old, cnt);
    return 1;
}
// Contiguous segments are joined only under memory-map pressure: the process's maps at the last count (maps_tick) at DM_VK_COALESCE_PCT (default 40, the share where
// the dirty tracker starts coarsening) of vm.max_map_count or more; 0 = always, as before. A join saves one map a segment and costs a copy of all its bytes on the
// replay thread with the queue idle: Kirby and the Forgotten Land places its 1.4 GiB pool in 16 MiB parts as the player walks, and joining them (up to 256 MiB, 32 a
// submission) held the frame 100-700 ms at the same two spots of the first path at 7 % of the limit (130,000-770,000 page faults on the replay thread, 2026-11-13).
// Ocarina of Time's thousands of small pools, which the joins are for, pass the share long before the 75 % budget. Not counted yet (the first count, DM_VK_MAPS=0): no joins.
// A game's profile sets its own share (place_coalesce_pct): Orbitals finalizes pools and makes new ones on the same storage all through its gameplay; joined, the
// segment under them lives on for the pools that share it and a new pool finds its addresses placed, where apart each finalize gives its segment back (waiting for the
// GPU) and the new pool is placed again (copying its bytes): about 1.3 placements a frame, 17.1 fps against 18.1 with the joins always (2026-11-15)
// The contiguous joins' pace (vkp_coalesce_due): a run every DM_VK_COALESCE_GAP_MS (default 100) under the pressure, each joining for DM_VK_COALESCE_MS
// (default 4; at least one join), and every submission with no budget once the maps are 20 points past the share
static _Atomic uint64_t g_coal_last;
static uint64_t coal_gap_ns(void) { return (uint64_t)VKA_ENV("DM_VK_COALESCE_GAP_MS", 100) * 1000000ull; }
static uint64_t coal_budget_ns(void) {
    int pct = VKA_ENV("DM_VK_COALESCE_PCT", DM_GAME_PLACE_COALESCE_PCT >= 0 ? DM_GAME_PLACE_COALESCE_PCT : 40);
    int n = atomic_load(&g_maps_n), mx = atomic_load(&g_maps_max);
    if (pct <= 0 || (mx > 0 && (int64_t)n * 100 >= (int64_t)mx * (pct + 20))) return 0;
    return (uint64_t)VKA_ENV("DM_VK_COALESCE_MS", 4) * 1000000ull;
}
static int contiguous_segs_due(void) {
    int pct = VKA_ENV("DM_VK_COALESCE_PCT", DM_GAME_PLACE_COALESCE_PCT >= 0 ? DM_GAME_PLACE_COALESCE_PCT : 40);
    if (!vkp_coalesce_due(atomic_load(&g_maps_n), atomic_load(&g_maps_max), pct, mono_ns(), atomic_load(&g_coal_last), coal_gap_ns())) return 0;
    pthread_rwlock_rdlock(&g_rw);
    int due = 0;
    for (int i = 0; i < g_nsg - 1; i++) {
        if (g_sg[i].hi == g_sg[i + 1].lo && !g_sg[i].fd_alias && !g_sg[i + 1].fd_alias) { due = 1; break; }
    }
    pthread_rwlock_unlock(&g_rw);
    return due;
}
// DM_VK_ADDR_PROBE=1 (restart; a diagnostic, off): can a buffer's GPU address be the address the game's own memory has? If it could, the raw global memory
// loads would read at the game's address with no pool table (docs/reference/shaders.md "Raw global memory loads read through kept entries and replayed": in Ocarina
// of Time's Model vertex shader 5bf3ef25d79ff529 the table checks are about 3,500 of 5,164 instructions). On Turnip over KGSL, bufferDeviceAddressCaptureReplay
// asks the kernel for a buffer whose GPU mapping is its CPU mapping (KGSL_MEMFLAGS_USE_CPU_MAP, Mesa's "tu: Support bufferDeviceAddressCaptureReplay on kgsl"),
// at the opaque address the allocation names. Once, at the 600th submission, on memory of its own only, never the game's pages: (A) an allocation with no address
// named, (B) one at a free address near the game's pools and (C) one at an address the probe holds mapped with a pattern, as the game's memory would be. Each is
// logged: the address asked, the GPU address given, the CPU map, and for (C) whether the pattern's pages are still the probe's; then everything is freed
static int probe_mapped(uintptr_t a, size_t n) { return msync((void *)a, n, MS_ASYNC) == 0; }   // (ENOMEM: some page is not mapped)
static uintptr_t probe_region(uintptr_t hint, size_t n, int prot) {   // a 2 MiB-aligned region of n bytes, mapped anonymous (the kernel's choice near the hint)
    size_t big = n + (2u << 20);
    uint8_t *m = mmap((void *)hint, big, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return 0;
    uintptr_t a = ((uintptr_t)m + (2u << 20) - 1) & ~(uintptr_t)((2u << 20) - 1);
    if (a > (uintptr_t)m) munmap(m, a - (uintptr_t)m);
    if ((uintptr_t)m + big > a + n) munmap((void *)(a + n), (uintptr_t)m + big - (a + n));
    return a;
}
// The GPU reads the buffer: a copy of its first 64 bytes (written by the CPU through its map) into a host-visible buffer, compared. 1 = the same, 0 = not, -1 = not run
static int probe_gpu_read_at(VkBuffer src, VkDeviceSize off, const uint8_t *want);
static int probe_gpu_read(VkBuffer src, const uint8_t *want) { return probe_gpu_read_at(src, 0, want); }
// 1 = the GPU read want's 64 bytes at src + off (want NULL: 64 zero bytes), 0 = other bytes, -1 = not run
static int probe_gpu_read_at(VkBuffer src, VkDeviceSize off, const uint8_t *want) {
    static const uint8_t zero[64];
    if (!want) want = zero;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 64, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    VkBuffer dst = VK_NULL_HANDLE; VkDeviceMemory dm = VK_NULL_HANDLE; VkCommandPool pool = VK_NULL_HANDLE; VkCommandBuffer cb = VK_NULL_HANDLE; VkFence fe = VK_NULL_HANDLE;
    void *p = NULL; int ok = -1;
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &dst)) return -1;
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, dst, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = V.qf};
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    if (t != UINT32_MAX && !vk.vkAllocateMemory(V.dev, &ai, NULL, &dm) && !vk.vkBindBufferMemory(V.dev, dst, dm, 0) && !vk.vkMapMemory(V.dev, dm, 0, VK_WHOLE_SIZE, 0, &p) && p &&
        !vk.vkCreateCommandPool(V.dev, &pi, NULL, &pool) && !vk.vkCreateFence(V.dev, &fi, NULL, &fe)) {
        memset(p, 0x77, 64);   // (neither the pattern nor zeros: a copy that does not happen fails both)
        VkCommandBufferAllocateInfo ca = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        VkCommandBufferBeginInfo cbi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (!vk.vkAllocateCommandBuffers(V.dev, &ca, &cb) && !vk.vkBeginCommandBuffer(cb, &cbi)) {
            VkBufferCopy c = {off, 0, 64}; vk.vkCmdCopyBuffer(cb, src, dst, 1, &c);
            VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
            vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
            if (!vk.vkEndCommandBuffer(cb)) {
                VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
                pthread_mutex_lock(&V.qmu); VkResult r = vk.vkQueueSubmit(V.q, 1, &si, fe); pthread_mutex_unlock(&V.qmu);
                if (!r && !vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, 2000000000ull)) ok = memcmp(p, want, 64) == 0;
            }
        }
    }
    if (fe) vk.vkDestroyFence(V.dev, fe, NULL);
    if (pool) vk.vkDestroyCommandPool(V.dev, pool, NULL);   // (its command buffer with it)
    if (dm) vk.vkFreeMemory(V.dev, dm, NULL);
    vk.vkDestroyBuffer(V.dev, dst, NULL);
    return ok;
}
static int g_probe_gpu = -1;   // the last probe_one's GPU read (probe_gpu_read), with gpu set
static void probe_one(const char *what, uint64_t want, size_t n, uint64_t *got_bda, void **got_map, VkResult *got_r) {
    *got_bda = 0; *got_map = NULL; g_probe_gpu = -1;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = VK_BUFFER_CREATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT, .size = n,
        .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    VkBuffer b = VK_NULL_HANDLE; VkDeviceMemory m = VK_NULL_HANDLE; VkResult r = vk.vkCreateBuffer(V.dev, &bi, NULL, &b);
    uint64_t opaque = 0;
    if (!r) {
        VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
        VkMemoryOpaqueCaptureAddressAllocateInfo mo = {VK_STRUCTURE_TYPE_MEMORY_OPAQUE_CAPTURE_ADDRESS_ALLOCATE_INFO, .opaqueCaptureAddress = want};
        VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .pNext = want ? &mo : NULL,
            .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT | VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_CAPTURE_REPLAY_BIT};
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &af, .allocationSize = mr.size, .memoryTypeIndex = V.guest_type};
        if (V.guest_type == UINT32_MAX || !(mr.memoryTypeBits >> V.guest_type & 1)) r = VK_ERROR_FEATURE_NOT_PRESENT;
        else if (!(r = vk.vkAllocateMemory(V.dev, &ai, NULL, &m))) {
            vk.vkBindBufferMemory(V.dev, b, m, 0);
            VkBufferDeviceAddressInfo da = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = b};
            *got_bda = vk.vkGetBufferDeviceAddress(V.dev, &da);
            VkDeviceMemoryOpaqueCaptureAddressInfo oi = {VK_STRUCTURE_TYPE_DEVICE_MEMORY_OPAQUE_CAPTURE_ADDRESS_INFO, .memory = m};
            if (vk.vkGetDeviceMemoryOpaqueCaptureAddress) opaque = vk.vkGetDeviceMemoryOpaqueCaptureAddress(V.dev, &oi);
            void *p = NULL;
            if (!vk.vkMapMemory(V.dev, m, 0, VK_WHOLE_SIZE, 0, &p) && p) {
                *got_map = p;
                uint8_t pat[64]; for (int i = 0; i < 64; i++) pat[i] = (uint8_t)(0xA5 ^ i * 37);
                memcpy(p, pat, 64); int same = !memcmp((const void *)p, pat, 64);   // the map is the memory's (a write reads back)
                if (!same) VRED("address probe %s: the CPU map did not read back what was written", what);
                else g_probe_gpu = probe_gpu_read(b, pat);   // and the GPU reads what the CPU wrote there
                vk.vkUnmapMemory(V.dev, m);
            }
        }
    }
    *got_r = r;
    VLOG("address probe %s: asked %#llx, %zu KiB: %s %d; GPU address %#llx, opaque %#llx, CPU map %p (GPU = CPU map: %s; GPU = asked: %s; the GPU reads the CPU's bytes: %s)",
         what, (unsigned long long)want, n >> 10, r ? "refused" : "made", r, (unsigned long long)*got_bda, (unsigned long long)opaque, *got_map,
         *got_bda && (uint64_t)(uintptr_t)*got_map == *got_bda ? "yes" : "no", want ? (*got_bda == want ? "yes" : "no") : "-",
         g_probe_gpu < 0 ? "not checked" : g_probe_gpu ? "yes" : "NO");
    if (m) vk.vkFreeMemory(V.dev, m, NULL);
    if (b) vk.vkDestroyBuffer(V.dev, b, NULL);
}
// (F) A flat window over the guest block (the next step's design, not used yet): one sparse buffer per window of the block, each placed pool's memory bound into it at
// (its address - the window's start), so a raw load at a guest address reads window + (address - start): no table, no check, and an address in no pool reads 0
// (residencyNonResidentStrict) instead of faulting. Measured here: the buffer size a window can have (maxBufferSize), a sparse buffer's alignment (the bind
// granularity), one window made, 128 KiB of the probe's memory bound at an offset, the GPU reading it there and reading zeros past it; and how many placed segments
// start and end on that granularity (a segment that shares a granule with another cannot be bound alone)
static void flat_probe(void) {
    VkPhysicalDeviceMaintenance4Properties m4 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &m4};
    vk.vkGetPhysicalDeviceProperties2(V.pd, &p2);
    uint64_t maxbuf = m4.maxBufferSize, space = V.props.limits.sparseAddressSpaceSize;
    uint64_t win = 1ull << 32; if (maxbuf && maxbuf < win) win = maxbuf & ~(uint64_t)0xffff;
    uint8_t *gb = NULL; size_t gs = 0; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    VLOG("address probe F: maxBufferSize %#llx, sparse address space %llu MiB; a window of %llu MiB, %llu windows for the guest block (%zu MiB)", (unsigned long long)maxbuf,
         (unsigned long long)(space >> 20), (unsigned long long)(win >> 20), (unsigned long long)(win ? (gs + win - 1) / win : 0), gs >> 20);
    // The segments on the bind granularity (read below from the window's alignment; 64 KiB assumed for the census until then)
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT | VK_BUFFER_CREATE_SPARSE_ALIASED_BIT,
                             .size = win, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
    VkBuffer w = VK_NULL_HANDLE; VkResult r = vk.vkCreateBuffer(V.dev, &bi, NULL, &w);
    VkMemoryRequirements wr = {0}; if (!r) vk.vkGetBufferMemoryRequirements(V.dev, w, &wr);
    uint64_t g = wr.alignment ? wr.alignment : 65536;
    {
        int ns = 0, na = 0; uint64_t bytes = 0, abytes = 0, whole = 0;
        pthread_rwlock_rdlock(&g_rw);
        for (int i = 0; i < g_nsg; i++) {
            uint64_t lo = g_sg[i].lo, hi = g_sg[i].hi, n = hi - lo; ns++; bytes += n;
            if (!(lo % g) && !(hi % g)) { na++; abytes += n; }
            uint64_t a = (lo + g - 1) / g * g, e = hi / g * g; if (e > a) whole += e - a;   // the granules it holds whole
        }
        pthread_rwlock_unlock(&g_rw);
        VLOG("address probe F: placed segments on the %llu KiB granularity: %d of %d (%.0f of %.0f MiB); %.0f MiB (%.1f %%) lie in granules a segment holds whole", (unsigned long long)(g >> 10),
             na, ns, abytes / 1048576.0, bytes / 1048576.0, whole / 1048576.0, bytes ? 100.0 * (double)whole / (double)bytes : 0.0);
    }
    if (r) { VLOG("address probe F: the window (a sparse buffer of %llu MiB) was refused (%d)", (unsigned long long)(win >> 20), r); return; }
    VkBufferDeviceAddressInfo bai = {VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = w}; uint64_t wa = vk.vkGetBufferDeviceAddress(V.dev, &bai);
    // 128 KiB of the guest type with a pattern, bound at offset 256 MiB + 64 KiB of the window
    const VkDeviceSize n = 2 * g, off = (256ull << 20) + g;
    VkMemoryAllocateFlagsInfo af = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &af, .allocationSize = n, .memoryTypeIndex = V.guest_type};
    VkDeviceMemory m = VK_NULL_HANDLE; void *p = NULL; int got = -1, past = -1, before = -1;
    if (V.guest_type == UINT32_MAX || !(wr.memoryTypeBits >> V.guest_type & 1)) r = VK_ERROR_FEATURE_NOT_PRESENT;
    else if (!(r = vk.vkAllocateMemory(V.dev, &ai, NULL, &m)) && !(r = vk.vkMapMemory(V.dev, m, 0, VK_WHOLE_SIZE, 0, &p))) {
        uint8_t pat[64]; for (int i = 0; i < 64; i++) pat[i] = (uint8_t)(0x3c ^ i * 29);
        memset(p, 0, n); memcpy((uint8_t *)p + g, pat, 64);   // the pattern in the second granule
        VkSparseMemoryBind sb = {.resourceOffset = off, .size = n, .memory = m, .memoryOffset = 0};
        VkSparseBufferMemoryBindInfo bb = {.buffer = w, .bindCount = 1, .pBinds = &sb};
        VkBindSparseInfo bs = {VK_STRUCTURE_TYPE_BIND_SPARSE_INFO, .bufferBindCount = 1, .pBufferBinds = &bb};
        VkFence fe = VK_NULL_HANDLE; VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (!(r = vk.vkCreateFence(V.dev, &fi, NULL, &fe))) {
            pthread_mutex_lock(&V.qmu); r = vk.vkQueueBindSparse(V.q, 1, &bs, fe); pthread_mutex_unlock(&V.qmu);
            if (!r) r = vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, 2000000000ull);
            vk.vkDestroyFence(V.dev, fe, NULL);
        }
        if (!r) { got = probe_gpu_read_at(w, off + g, pat); past = probe_gpu_read_at(w, off + n + g, NULL); before = probe_gpu_read_at(w, off, NULL); }
        // unbound again before the memory goes (an unbind: memory VK_NULL_HANDLE)
        VkSparseMemoryBind ub = {.resourceOffset = off, .size = n, .memory = VK_NULL_HANDLE};
        VkSparseBufferMemoryBindInfo ubb = {.buffer = w, .bindCount = 1, .pBinds = &ub};
        VkBindSparseInfo us = {VK_STRUCTURE_TYPE_BIND_SPARSE_INFO, .bufferBindCount = 1, .pBufferBinds = &ubb};
        fe = VK_NULL_HANDLE;
        if (!vk.vkCreateFence(V.dev, &fi, NULL, &fe)) { pthread_mutex_lock(&V.qmu); VkResult u = vk.vkQueueBindSparse(V.q, 1, &us, fe); pthread_mutex_unlock(&V.qmu); if (!u) vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, 2000000000ull); vk.vkDestroyFence(V.dev, fe, NULL); }
    }
    VLOG("address probe F: a window of %llu MiB at GPU address %#llx (alignment %llu KiB, memory types %#x); 128 KiB bound at +%#llx: %s; the GPU reads the bound bytes there: %s; "
         "an unbound granule after them reads zeros: %s; the bound granule before the pattern reads zeros: %s",
         (unsigned long long)(win >> 20), (unsigned long long)wa, (unsigned long long)(g >> 10), wr.memoryTypeBits, (unsigned long long)off, r ? "refused" : "bound",
         got < 0 ? "not checked" : got ? "yes" : "NO", past < 0 ? "not checked" : past ? "yes" : "NO", before < 0 ? "not checked" : before ? "yes" : "NO");
    if (p) vk.vkUnmapMemory(V.dev, m);
    if (m) vk.vkFreeMemory(V.dev, m, NULL);
    vk.vkDestroyBuffer(V.dev, w, NULL);
}
static void addr_probe(void) {
    if (V.addr_cr < 0) { VRED("address probe: the device has no bufferDeviceAddressCaptureReplay: a buffer's GPU address cannot be asked for (the probe stops)"); return; }
    const size_t n = 2u << 20;
    uintptr_t plo = 0, phi = 0; int ns;
    pthread_rwlock_rdlock(&g_rw); ns = g_nsg; if (ns) { plo = g_sg[0].lo; phi = g_sg[ns - 1].hi; } pthread_rwlock_unlock(&g_rw);
    VLOG("address probe: the game's %d placed segments lie in [%#lx, %#lx); placed through the pool table as before (the probe changes none of them)", ns, (unsigned long)plo, (unsigned long)phi);
    uint64_t bda; void *map; VkResult r;
    probe_one("A (no address named)", 0, n, &bda, &map, &r);
    uintptr_t hint = phi ? ((phi + (1ull << 30)) & ~(uintptr_t)((2u << 20) - 1)) : 0;
    // (C) an address the probe holds, with a pattern: what a placement at the game's address would meet. Asked for first, so (B) knows whether the driver takes a
    // held address (a fixed map: the pattern gone) or not (the pattern stays, the address refused or another given)
    uintptr_t c = probe_region(hint, n, PROT_READ | PROT_WRITE);
    if (c) {
        memset((void *)c, 0x5A, n);
        probe_one("C (an address held with a pattern)", c, n, &bda, &map, &r);
        int mapped = probe_mapped(c, n), kept = mapped && ((volatile uint8_t *)c)[0] == 0x5A && ((volatile uint8_t *)c)[n - 1] == 0x5A;
        VLOG("address probe C: the held pages afterwards: %s", !mapped ? "no longer mapped (the driver's map took them and its free took that down)" : kept ? "still the probe's, pattern intact" : "mapped, the pattern gone (the driver mapped over them)");
        if (kept) munmap((void *)c, n);
    } else VLOG("address probe C: no region near %#lx (mmap %d)", (unsigned long)hint, errno);
    // (B) a free address near the game's pools, and (B2) wherever the kernel puts a region with no hint: the range the kernel lets a buffer take
    for (int k = 0; k < 2; k++) {
        uintptr_t a = probe_region(k ? 0 : hint, n, PROT_NONE);
        if (!a) { VLOG("address probe B%s: no region (mmap %d)", k ? "2" : "", errno); continue; }
        munmap((void *)a, n);   // (free now: the driver's map may take it)
        probe_one(k ? "B2 (a free address the kernel chose)" : "B (a free address near the game's pools)", a, n, &bda, &map, &r);
        if (!r && bda == a && map == (void *)a) VLOG("address probe B%s: the buffer's GPU address and CPU map are both the address asked for", k ? "2" : "");
    }
    // (L) The window the kernel lets such a buffer take (KGSL's shared CPU/GPU range): a ladder of free addresses outside the guest block. Probe A's address (the
    // kernel's own choice) shows the window's top; on the Thor Max (2026-11-30) it was 0x3fffe00000 and every ask at 0x7adfc00000 was refused (-2, mmap failed)
    static const uint64_t ladder[] = {0x0400000000ull, 0x0800000000ull, 0x1000000000ull, 0x1800000000ull, 0x2000000000ull, 0x2800000000ull, 0x3000000000ull,
                                      0x3800000000ull, 0x3fc0000000ull, 0x4800000000ull, 0x6000000000ull};
    char lad[900]; int lo_ = 0; lad[0] = 0;
    uint8_t *gb = NULL; size_t gs = 0; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    uintptr_t glo = (uintptr_t)gb, ghi = glo + gs;
    for (size_t i = 0; i < sizeof ladder / sizeof *ladder; i++) {
        uint64_t a = ladder[i]; const char *res;
        if (gb && a < ghi && a + n > glo) res = "in the guest block";
        else {
            void *h = mmap((void *)(uintptr_t)a, n, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
            if (h == MAP_FAILED || (uintptr_t)h != a) { if (h != MAP_FAILED) munmap(h, n); res = "taken"; }
            else {
                munmap(h, n);
                probe_one("L (the window)", a, n, &bda, &map, &r);
                res = r ? "refused" : bda == a ? (g_probe_gpu == 1 ? "made there, GPU reads it" : "made there") : "made elsewhere";
            }
        }
        lo_ += snprintf(lad + lo_, sizeof lad - (size_t)lo_, "%s%#llx %s", i ? "; " : "", (unsigned long long)a, res);
        if (lo_ >= (int)sizeof lad) break;
    }
    VLOG("address probe L: %s", lad);
    // (G) The real case: a 2 MiB range of the guest block the game has not opened (PROT_NONE), given up for a moment and asked for, then reserved again with the block's
    // flags and name. Made there and read by the GPU: placed pools could have GPU addresses equal to the game's own. The block lies inside the window only when its base
    // is (DM_GUEST_BASE: the default 0x4000000000 is the window's end on the Thor Max)
    if (gb && gs > 4 * n) {
        uintptr_t c = 0; prun rr[4];
        for (uintptr_t t = (ghi - n) & ~(uintptr_t)(n - 1); t >= glo + n && t + 64 * n >= ghi; t -= n) {
            int k = prot_runs_text(t, t + n, rr, 4);
            if (k == 1 && rr[0].lo <= t && rr[0].hi >= t + n && rr[0].prot == PROT_NONE) { c = t; break; }
        }
        if (!c) VLOG("address probe G: no unopened 2 MiB range at the guest block's end (%#lx-%#lx)", (unsigned long)glo, (unsigned long)ghi);
        else if (syscall(__NR_munmap, c, n)) VLOG("address probe G: the range %#lx could not be given up (munmap %d)", (unsigned long)c, errno);
        else {
            probe_one("G (in the guest block)", c, n, &bda, &map, &r);
            long back = syscall(__NR_mmap, c, n, PROT_NONE, PLAT_GUEST_MAP | MAP_FIXED, -1, 0);
            if (back == (long)c) plat_mem_name_guest((void *)c, n);
            prot_mark(c, n);
            int kk = prot_runs_text(c, c + n, rr, 4);
            int restored = back == (long)c && kk == 1 && rr[0].prot == PROT_NONE;
            if (!restored) VRED("address probe G: the range %#lx was not reserved again as it was (mmap %ld, %d runs)", (unsigned long)c, back, kk);
            VLOG("address probe G: %#lx (guest block %#lx-%#lx): %s; the range reserved again: %s", (unsigned long)c, (unsigned long)glo, (unsigned long)ghi,
                 r ? "refused (outside the window?)" : bda == c ? (g_probe_gpu == 1 ? "made at the game's address, and the GPU reads it there" : "made at the game's address, the GPU read not confirmed") : "made elsewhere",
                 restored ? "yes" : "NO");
        }
    }
    flat_probe();
    VLOG("address probe: done (DM_VK_ADDR_PROBE=0: not run)");
}
// The time vka_mem_join_due waited for the queue (the upload batch's flush and vka_queue_idle; cumulative ns, the replay thread's): the pace cost line puts it apart
// from the joins' scan and work (vka_exec_begin_parts times the whole call)
static uint64_t g_join_idle_ns;
void vka_mem_join_stats(uint64_t *idle_ns) { *idle_ns = g_join_idle_ns; }
// At the start of a submission (vka_rp_sub_begin, the replay thread; nothing recorded is held back there): the joins the asks queued (Joining parts). The queue is
// waited idle once for all of them. A pool being placed (lazy 2) keeps its joins for the next submission; one finalized or placed whole since drops them
void vka_mem_join_due(void) {
    if (V.addr_cr && VKA_ENV("DM_VK_ADDR_PROBE", 0)) { static int subs; if (subs >= 0 && ++subs == 600) { subs = -1; addr_probe(); } }   // (DM_VK_ADDR_PROBE=1: once; until 2.0.873 DM_VK_PLACE_OWN ran it too, and two community Turnip builds crashed in it)
    int has_join = atomic_load_explicit(&g_join_n, memory_order_relaxed);
    int has_contig = contiguous_segs_due();
    if (!has_join && !has_contig) return;
    if (has_join) {
        pthread_mutex_lock(&g_pmu);
        int any = 0;
        for (int j = 0; j < g_njoin && !any; j++) for (int i = 0; i < g_npool; i++) if (g_pool[i].id == g_join[j].id && g_pool[i].lazy == 1) { any = 1; break; }
        if (!any) {   // all for pools gone, placed whole, or being placed: drop the first two kinds
            int w = 0; for (int j = 0; j < g_njoin; j++) { int keep = 0; for (int i = 0; i < g_npool; i++) if (g_pool[i].id == g_join[j].id && g_pool[i].lazy == 2) keep = 1; if (keep) g_join[w++] = g_join[j]; }
            g_njoin = w; atomic_store(&g_join_n, w);
            pthread_mutex_unlock(&g_pmu);
            if (!has_contig) return;
        } else {
            pthread_mutex_unlock(&g_pmu);
        }
    }
    uint64_t t0 = mono_ns();
    vka_up_flush();   // an open upload batch to the queue: it may name a part's buffer
    int idle = vka_queue_idle(); g_join_idle_ns += mono_ns() - t0;
    if (!idle) return;   // (a GPU hang, or not idle in the hang time: tried again at the next submission)
    uint64_t t1 = mono_ns();
    for (;;) {
        pthread_mutex_lock(&g_pmu);
        int r = -1, pi = -1;
        for (int j = 0; j < g_njoin && r < 0;) {
            int k = -1; for (int i = 0; i < g_npool; i++) if (g_pool[i].id == g_join[j].id) { k = i; break; }
            if (k < 0 || !g_pool[k].lazy) { g_join[j] = g_join[--g_njoin]; continue; }   // finalized, or placed whole since
            if (g_pool[k].lazy == 1) { r = j; pi = k; } else j++;
        }
        if (r < 0) { atomic_store(&g_join_n, g_njoin); pthread_mutex_unlock(&g_pmu); break; }
        typeof(g_join[0]) q = g_join[r]; g_join[r] = g_join[--g_njoin]; atomic_store(&g_join_n, g_njoin);
        // Peek without consuming the next request. A failed combined allocation still leaves both original joins possible.
        typeof(q) next = r < g_njoin ? g_join[r] : q;
        pool_ent pe = g_pool[pi]; g_pool[pi].lazy = 2;   // (as a placement: mtl_pool_need and mtl_pool_del wait for it)
        pthread_mutex_unlock(&g_pmu);
        uintptr_t jlo = 0, jhi = 0; int k0 = 0, k1 = 0, c, done = 0, shared = 0, across = 0, alias = 0; uint64_t tj = mono_ns();
        pthread_mutex_lock(&g_pl);
        _Static_assert(sizeof(uintptr_t) == 8 && offsetof(seg_t, lo) == 0 && offsetof(seg_t, hi) == 8, "vkp_join reads a segment's bounds as two uint64_t");
        c = vkp_join(g_sg, sizeof *g_sg, g_nsg, q.a, q.e, &k0, &k1);
        // Two buffers can straddle opposite ends of the same part. Joining them separately would allocate and copy the
        // first run twice. Only combine private placed parts when the second request needs that same segment too.
        if (c > 1 && next.id == q.id && next.e > g_sg[k1].hi && next.a >= g_sg[k1].lo && next.a < g_sg[k1].hi) {
            int a, b;
            if (vkp_join(g_sg, sizeof *g_sg, g_nsg, next.a, next.e, &a, &b) > 1 && a == k1) {
                uintptr_t lo = g_sg[k0].lo, hi = g_sg[b].hi;
                int own = hi - lo <= join_cap() && (!V.max_alloc || hi - lo <= V.max_alloc);
                for (int k = k0; own && k <= b; k++)
                    own = g_sg[k].fd_alias == g_sg[k0].fd_alias && g_sg[k].refs == 1 && sl_has(&pe.segs, g_sg[k].lo);
                if (own && (g_sg[k0].fd_alias ? join_alias(k0, b) : join(k0, b))) {
                    done = 1; c = b - k0 + 1; jlo = lo; jhi = hi;
                }
            }
        }
        if (c > 1 && !done) {
            jlo = g_sg[k0].lo; jhi = g_sg[k1].hi;
            int nalias = 0; for (int k = k0; k <= k1; k++) { nalias += g_sg[k].fd_alias; if (g_sg[k].refs != 1 || !sl_has(&pe.segs, g_sg[k].lo)) shared = 1; }
            alias = nalias && nalias != c;   // (placed and exported-alias parts mixed: not joined)
            int fits = jhi - jlo <= join_cap() && (!V.max_alloc || jhi - jlo <= V.max_alloc);
            // A part shared with another pool is joined as the contiguous joins do (every pool that references the parts takes the new segment),
            // since the range is one the GPU is given now. These were left to the contiguous joins at each submission's start, which ran whatever the memory-map count
            // and are now kept for map pressure (DM_VK_COALESCE_PCT): without this, Kirby and the Forgotten Land's textures in a shader-code pool that lie across a
            // part shared with another pool were skipped (missing textures, `which are not joined (a part is shared with another pool)`, 2026-11-13)
            if (!alias && fits) { done = nalias ? join_alias(k0, k1) : join(k0, k1); across = done && shared; }
        }
        pthread_mutex_unlock(&g_pl);
        pthread_mutex_lock(&g_pmu);
        // join_finish updated this pool too. The snapshot shares its storage and still has the old length.
        for (int i = 0; i < g_npool; i++) if (g_pool[i].id == pe.id) { g_pool[i].lazy = 1; break; }
        pthread_cond_broadcast(&g_lzcv);
        pthread_mutex_unlock(&g_pmu);
        static uint64_t nj; static _Atomic int nred;
        if (done) { if (++nj <= 16 || !(nj & 63)) VLOG("memory pool %#lx+%#llx: %d parts joined into one%s, %#lx+%#lx, for %#lx+%#lx (%s; queue idle %.1f ms, join %.1f ms; %llu joins)", (unsigned long)pe.mem, (unsigned long long)pe.size, c,
                                                      across ? " with the other pools that share them" : "", (unsigned long)jlo, (unsigned long)(jhi - jlo), (unsigned long)q.a, (unsigned long)(q.e - q.a), q.why, (t1 - t0) / 1e6, (mono_ns() - tj) / 1e6, (unsigned long long)nj); }
        else if (c > 1 && atomic_fetch_add(&nred, 1) < 8)
            VRED("memory pool %#lx+%#llx: %#lx+%#lx (%s) lies across %d of its parts, %#lx+%#lx, which are not joined (%s): lookups over the whole range fail (draws that need it in one piece are skipped)",
                 (unsigned long)pe.mem, (unsigned long long)pe.size, (unsigned long)q.a, (unsigned long)(q.e - q.a), q.why, c, (unsigned long)jlo, (unsigned long)(jhi - jlo),
                 alias ? "placed and exported-alias parts mixed" : jhi - jlo > join_cap() ? "more than DM_VK_PLACE_JOIN_MB" : (V.max_alloc && jhi - jlo > V.max_alloc) ? "more than one allocation can be" : "the join failed");
    }
    if (contiguous_segs_due()) {
        uint64_t tc = mono_ns(), bud = coal_budget_ns(); atomic_store(&g_coal_last, tc);
        pthread_mutex_lock(&g_pl);
        for (int it = 0; it < 32 && g_nsg > 1 && vkp_coalesce_more(it, mono_ns() - tc, bud); it++) {
            int k0 = -1, k1 = -1;
            for (int i = 0; i < g_nsg - 1; i++) {
                if (g_sg[i].hi == g_sg[i + 1].lo && !g_sg[i].fd_alias && !g_sg[i + 1].fd_alias) {
                    k0 = i; k1 = i + 1;
                    while (k1 + 1 < g_nsg && g_sg[k1].hi == g_sg[k1 + 1].lo && !g_sg[k1 + 1].fd_alias
                           && (g_sg[k1 + 1].hi - g_sg[k0].lo) <= join_cap()
                           && (!V.max_alloc || (g_sg[k1 + 1].hi - g_sg[k0].lo) <= V.max_alloc)
                           && (k1 + 1 - k0 < 32)) {
                        k1++;
                    }
                    break;
                }
            }
            if (k0 < 0) break;
            uintptr_t clo = g_sg[k0].lo, chi = g_sg[k1].hi; int ccnt = k1 - k0 + 1;
            if (!join(k0, k1)) break;
            static uint64_t n_cjoin;
            if (++n_cjoin <= 16 || !(n_cjoin & 63))
                VLOG("placed memory coalesced: %d contiguous segments joined into one %#lx+%#lx (total: %llu)", ccnt, (unsigned long)clo, (unsigned long)(chi - clo), (unsigned long long)n_cjoin);
        }
        pthread_mutex_unlock(&g_pl);
    }
}
// The live memory pools (the frame capture's regions, vka_capture.c): at most max of them, the count returned
int vka_pools(uint64_t *lo, uint64_t *size, int max) {
    pthread_mutex_lock(&g_pmu);
    int n = g_npool; for (int i = 0; i < n && i < max; i++) { lo[i] = g_pool[i].mem; size[i] = g_pool[i].size; }
    pthread_mutex_unlock(&g_pmu);
    return n;
}
int vka_pool_bda(uint64_t addr, VkDeviceAddress *bda) { VkDeviceAddress b = 0; if (!vka_addr(addr, 1, NULL, NULL, &b) || !b) return 0; *bda = b; return 1; }
void mtl_alias_drop_pool(const void *pool) { vka_tex_drop_pool(pool); }
int mtl_addr(uint64_t addr, uint64_t len, void **buf, uint64_t *off) {
    VkBuffer b; VkDeviceSize o;
    if (!vka_addr(addr, len, &b, &o, NULL)) { if (off) *off = 0; return 0; }
    if (buf) *buf = (void *)b; if (off) *off = o; return 1;
}
uint64_t vka_mem_placed_nolock(void) { return g_placed_bytes; }
uint64_t vka_mem_placed_bytes(uint64_t *peak) { pthread_rwlock_rdlock(&g_rw); uint64_t n = g_placed_bytes; if (peak) *peak = g_placed_peak; pthread_rwlock_unlock(&g_rw); return n; }

// ---------- The process's memory maps ----------
// Linux lets a process have vm.max_map_count mappings (65,530); past it every mmap, mprotect or munmap that needs one more fails with ENOMEM, in any thread: the alias
// region's MapPhysicalMemory (hle_svc.c: FATAL SVC 0x2c mprotect … errno=12), scudo, the garbage collector. The dirty-page tracker's write protections split placed
// memory, and the GPU driver's mappings (kgsl) never merge again: each split stays until the segment goes. Blocks (nvn_dirty.c, DM_DIRTY_BLOCK_KB) bound the splits
// to a placed pool's bytes / 64 KiB, which is still more than the limit for a game with gigabytes of placed texture pools that it writes over a long session (Mario Kart
// World: 34-36k maps at its title, the limit after about seven minutes of racing). So a thread reads the count every DM_VK_MAPS_PERIOD_S seconds (5), with the pieces of
// each placed segment (vka_mapbudget.h vkmb_line), and
// - makes the tracker coarser as the count climbs (vkmb_block: blocks from 40 % of the limit, 4 times larger at 50, 60 and 70 %): new splits land on fewer boundaries;
// - past DM_VK_MAPS_BUDGET percent (75) makes the CPU map of the segments with the most pieces again in one piece (compact), down to 55 %. That is a swap like a
//   placement's: the tracker is held over the segment (its protected pages released and stamped: their textures upload again), the CPU map is taken down and the
//   same memory mapped placed again at the same address, faulted in before any protection splits it (see prefault), the range's other protections put back. The
//   memory, its buffer and its GPU address stay: the GPU does not see it. Threads that touch the range meanwhile wait in the swap's fault hook. At most every 20 s
//   and DM_VK_MAPS_COMPACT_N segments (8) a round. DM_VK_MAPS_COMPACT=0 turns it off; DM_VK_MAPS=0 the whole thread.
// Open: between the unmap and the placed map (microseconds) a system call that reads or writes the range (not through the host's pre-write hook) fails with EFAULT
// instead of waiting, as during a give-back (unplace)
typedef struct { long total, guest, placed, out_kgsl, adj_same, adj_touch; } mscan;   // adj_*: neighbours inside the guest block that touch (end = start) / that touch and have the same permissions and name (the kernel would have merged them but for their flags or offsets)
static uint64_t *g_ms_lo, *g_ms_hi; static int *g_ms_pc, *g_ms_fa, g_ms_cap;   // the segments as the scan saw them, their pieces, exported alias or not (the maps thread's own)
static vkmb_hist g_ms_ghist;   // the maps inside the guest block by (name, permissions, size), with g_ms_hist (the maps thread's own)
static vkmb_hist g_ms_hist;   // the maps outside the guest block by (name, permissions, size), when DM_VK_MAPS_HIST is on (the maps thread's own)
static int maps_scan(mscan *o, int nseg, uintptr_t glo, uintptr_t ghi, vkmb_hist *hist, vkmb_hist *ghist) {
    memset(o, 0, sizeof *o); if (nseg) memset(g_ms_pc, 0, (size_t)nseg * sizeof *g_ms_pc);
    if (hist) vkmb_hist_reset(hist);
    if (ghist) vkmb_hist_reset(ghist);
    uint64_t pv_hi = 0; char pv_perms[5] = ""; char pv_name[VKMB_NAME] = "";   // the previous map of the guest block
    int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC); if (fd < 0) return 0;
    static char b[131072]; size_t have = 0; ssize_t k = 0;
    for (;;) {
        if (have == sizeof b) { k = -1; break; }   // a line longer than the buffer: not the maps' text
        if ((k = read(fd, b + have, sizeof b - have)) <= 0) break;
        have += (size_t)k; size_t s = 0;
        for (size_t i = 0; i < have; i++) if (b[i] == '\n') {
            uint64_t a; int kg;
            if (vkmb_line(b + s, i - s, &a, &kg)) {
                o->total++;
                if (a >= glo && a < ghi) { o->guest++; int g = vkmb_seg(g_ms_lo, g_ms_hi, nseg, a); if (g >= 0) { o->placed++; g_ms_pc[g]++; }
                    if (ghist) {
                        vkmb_hist_add(ghist, b + s, i - s);
                        uint64_t lo, hi; char pm[5]; const char *nm; size_t nl; char key[VKMB_NAME];
                        if (vkmb_fields(b + s, i - s, &lo, &hi, pm, &nm, &nl)) {
                            vkmb_norm(nm, nl, key);
                            if (pv_hi == lo) { o->adj_touch++; if (!strcmp(pm, pv_perms) && !strcmp(key, pv_name)) o->adj_same++; }
                            pv_hi = hi; memcpy(pv_perms, pm, 5); memcpy(pv_name, key, VKMB_NAME);
                        }
                    } }
                else { o->out_kgsl += kg; if (hist) vkmb_hist_add(hist, b + s, i - s); }
            }
            s = i + 1;
        }
        memmove(b, b + s, have - s); have -= s;
    }
    close(fd);
    return k == 0;
}
// One segment's CPU map made again in one piece (see above). Caller holds g_pl. 1 = done, 0 = the segment is no longer there as the scan saw it
static int compact(uintptr_t lo, uintptr_t hi) {
    int k = sg_find(lo); if (k < 0 || g_sg[k].lo != lo || g_sg[k].hi != hi) return 0;   // given back (or placed again) since the scan
    // An exported alias (vka_fd_alias.h) is the host's own mmap of the memory's fd, and the driver's map of it lives elsewhere: unmap_placed would take that map
    // down and a placed map is not what the alias is (on a driver without placed maps it lands elsewhere and the host stops). The maps thread never picks one
    if (g_sg[k].fd_alias) return 0;
    if (g_sg[k].own) return 0;   // (memory at its own address: its map is the driver's, fixed for the memory's life; nothing to make again)
    VkDeviceMemory mem = g_sg[k].mem; size_t n = hi - lo;
    nvn_dirty_hold((const void *)lo, n);   // (as place: no protection of the tracker's in the range until the swap ends)
    prun pr[MAXRUN]; int npr = prot_runs(lo, hi, pr, MAXRUN), exact = prot_known(pr, &npr, lo, hi);
    swap_begin(lo, hi);
    unmap_placed(mem);   // (the bytes stay in the memory: nothing to copy, and a write before this is not lost)
    sw_hole_check(lo, n, 0, "compacting pool memory");
    int ok = 0; VkResult r = VK_SUCCESS;
    for (int t = 0; t < 2 && !ok; t++) {
        VkMemoryMapPlacedInfoEXT pi = {VK_STRUCTURE_TYPE_MEMORY_MAP_PLACED_INFO_EXT, .pPlacedAddress = (void *)lo};
        VkMemoryMapInfoKHR mi = {VK_STRUCTURE_TYPE_MEMORY_MAP_INFO_KHR, .pNext = &pi, .flags = VK_MEMORY_MAP_PLACED_BIT_EXT, .memory = mem, .offset = 0, .size = V.placed_range ? n : VK_WHOLE_SIZE};
        void *q = NULL;
        if (!(r = vk.vkMapMemory2KHR(V.dev, &mi, &q)) && q == (void *)lo) ok = 1;
        else if (!r) unmap_placed(mem);
    }
    // The memory was mapped at this address before; without its map the GPU and the CPU would see different bytes (the segment's lookups still name it)
    if (!ok) die("compacting pool memory %#lx+%#zx: the placed map at the same address failed (%d)", (unsigned long)lo, n, r);
    prefault(lo, hi);   // before any protection splits it (see prefault)
    prot_apply(pr, npr);
    swap_end_ok(exact);
    swap_end();
    nvn_dirty_unhold();
    return 1;
}
// The largest groups of maps outside the guest block (vka_mapbudget.h vkmb_hist), from DM_VK_MAPS_HIST percent of vm.max_map_count (40, the share where the dirty
// tracker starts coarsening; 0 off): when the count climbs past it, at each further 10 % step, and every 30 s while it stays over. The count falls and climbs again
// in cycles, so each climb past the share gets its own lines
static void maps_hist_log(const mscan *m, int pct, int step, int hist_pct, uint64_t now) {
    static int armed = 1, last_step = -1; static uint64_t last_ns;
    if (hist_pct <= 0) return;
    if (pct < hist_pct) { armed = 1; last_step = -1; return; }
    if (!armed && step <= last_step && now - last_ns < 30000000000ull) return;
    const vkmb_hist *h = &g_ms_hist; int idx[10], n = vkmb_hist_top(h, idx, 10), groups = 0;
    for (int i = 0; i < VKMB_HCAP; i++) groups += h->e[i].used;
    VLOG("memory maps outside the guest block: %ld of %ld in all (%d %% of the limit), %.0f MiB, in %d groups of (name, permissions, size)%s; the largest by maps (DM_VK_MAPS_HIST):",
         m->total - m->guest, m->total, pct, h->bytes / 1048576.0, groups, h->dropped ? ", some not sorted: the table is full" : "");
    for (int j = 0; j < n; j++) {
        const vkmb_hent *e = &h->e[idx[j]];
        VLOG("  maps outside #%d: %ld maps (%.1f %%), %.1f MiB: %s %s %s", j + 1, e->n, h->lines ? e->n * 100.0 / h->lines : 0.0, e->bytes / 1048576.0,
             e->perms, vkmb_bucket_name[e->bucket], e->name);
    }
    if (h->dropped) VLOG("  maps outside: %ld maps not sorted (more than %d groups)", h->dropped, VKMB_HCAP);
    {   // the guest block's own: what its maps are (a split from a protection, a fixed map of another flag set, a kgsl piece) and how many neighbours touch
        const vkmb_hist *g = &g_ms_ghist; int gi[10], gn = vkmb_hist_top(g, gi, 10);
        VLOG("memory maps inside the guest block: %ld, %.0f MiB; %ld touch the map before them, %ld of those with the same permissions and name (the kernel merges such neighbours unless their flags or file offsets differ); the largest by maps:",
             m->guest, g->bytes / 1048576.0, m->adj_touch, m->adj_same);
        for (int j = 0; j < gn; j++) {
            const vkmb_hent *e = &g->e[gi[j]];
            VLOG("  maps inside #%d: %ld maps (%.1f %%), %.1f MiB: %s %s %s", j + 1, e->n, g->lines ? e->n * 100.0 / g->lines : 0.0, e->bytes / 1048576.0, e->perms, vkmb_bucket_name[e->bucket], e->name);
        }
        if (g->dropped) VLOG("  maps inside: %ld maps not sorted (more than %d groups)", g->dropped, VKMB_HCAP);
    }
    void vka_pso_builds_log(void); vka_pso_builds_log();   // the compiles running now (the driver's compiler is the suspect for the scudo secondary maps)
    armed = 0; last_step = step; last_ns = now;
}
static void maps_tick(int *line_due) {
    static uint64_t last_compact_ns, last_line_ns; static int last_step = -1, nred_read, nred_cover;
    int mx = 0; plat_maps_count(&mx);   // (vm.max_map_count, read once)
    uint8_t *gb; size_t gs; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    pthread_rwlock_rdlock(&g_rw);
    int nseg = g_nsg;
    if (nseg > g_ms_cap) { int c = nseg + nseg / 2 + 64; g_ms_lo = realloc(g_ms_lo, (size_t)c * 8); g_ms_hi = realloc(g_ms_hi, (size_t)c * 8); g_ms_pc = realloc(g_ms_pc, (size_t)c * sizeof *g_ms_pc); g_ms_fa = realloc(g_ms_fa, (size_t)c * sizeof *g_ms_fa); g_ms_cap = c; }
    for (int i = 0; i < nseg; i++) { g_ms_lo[i] = g_sg[i].lo; g_ms_hi[i] = g_sg[i].hi; g_ms_fa[i] = g_sg[i].fd_alias; }
    pthread_rwlock_unlock(&g_rw);
    int hist_pct = VKA_ENV("DM_VK_MAPS_HIST", 40);
    mscan m; uint64_t t0 = mono_ns();
    if (!maps_scan(&m, nseg, (uintptr_t)gb, (uintptr_t)gb + gs, hist_pct > 0 ? &g_ms_hist : NULL, hist_pct > 0 ? &g_ms_ghist : NULL) || !m.total) { if (!nred_read++) VRED("memory maps: /proc/self/maps could not be read: the maps budget is off"); return; }
    double scan_ms = (mono_ns() - t0) / 1e6;
    atomic_store(&g_maps_n, (int)m.total); atomic_store(&g_maps_max, mx);
    int pct = (int)(m.total * 100 / mx), step = pct / 10, act = 0;
    size_t want = vkmb_block(m.total, mx, 64 << 10), had = nvn_dirty_block_bytes();
    if (want > had) { nvn_dirty_block_at_least(want); act = 1; }
    long shed = vkmb_shed(m.total, mx, VKA_ENV("DM_VK_MAPS_BUDGET", VKMB_BUDGET_PCT), VKMB_TARGET_PCT);
    int npieced = 0; long inseg = 0; for (int i = 0; i < nseg; i++) if (g_ms_pc[i] > 1) { npieced++; inseg += g_ms_pc[i] - 1; }
    if (shed > 0 && VKA_ENV("DM_VK_MAPS_COMPACT", 1) && mono_ns() - last_compact_ns >= 20000000000ull) {
        int maxn = VKA_ENV("DM_VK_MAPS_COMPACT_N", 8); if (maxn < 1) maxn = 1; if (maxn > 256) maxn = 256;
        int idx[256]; long covered = 0, shed_done = 0; int k = vkmb_pick(g_ms_pc, g_ms_fa, nseg, shed, idx, maxn, &covered), done = 0;
        uint64_t c0 = mono_ns(), bytes = 0;
        for (int j = 0; j < k; j++) {
            pthread_mutex_lock(&g_pl);
            if (compact((uintptr_t)g_ms_lo[idx[j]], (uintptr_t)g_ms_hi[idx[j]])) { done++; shed_done += g_ms_pc[idx[j]] - 1; bytes += g_ms_hi[idx[j]] - g_ms_lo[idx[j]]; }
            pthread_mutex_unlock(&g_pl);
        }
        last_compact_ns = mono_ns(); act = 1;
        VLOG("memory maps: %ld of %d (%d %%), over the budget: %d placed segments (%.0f MiB) made one piece each again, about %ld maps fewer, %.1f ms (their textures upload again)",
             m.total, mx, pct, done, bytes / 1048576.0, shed_done, (mono_ns() - c0) / 1e6);
        if (covered < shed && nred_cover < 4) { nred_cover++;
            VRED("memory maps: %ld of %d, %ld over the target: placed memory's pieces cover only %ld of them (%ld maps in placed memory, %ld more in the guest block, %ld outside it)",
                 m.total, mx, shed, covered, m.placed, m.guest - m.placed, m.total - m.guest); }
        if (covered < shed && (m.guest - m.placed) > 2000) {
            nvn_dirty_release_all();
            act = 1;
            VLOG("memory maps: released dirty tracking protections across all pools to merge %ld guest anonymous maps", m.guest - m.placed);
        }
    }
    uint64_t now = mono_ns();
    if (*line_due || act || step != last_step || now - last_line_ns >= 60000000000ull) {
        VLOG("memory maps: %ld of %d (vm.max_map_count, %d %%): placed memory %ld in %d segments (%d split, %ld pieces more than one each), guest block anonymous %ld, outside the guest block %ld (%ld of them kgsl); dirty tracking by %s%zu KiB; read in %.1f ms (DM_VK_MAPS); the driver's CPU maps kept after vkUnmapMemory %llu of %llu",
             m.total, mx, pct, m.placed, nseg, npieced, inseg, m.guest - m.placed, m.total - m.guest, m.out_kgsl,
             nvn_dirty_block_bytes() ? "blocks of " : "pages of ", nvn_dirty_block_bytes() ? nvn_dirty_block_bytes() >> 10 : (size_t)getpagesize() >> 10, scan_ms,
             (unsigned long long)atomic_load(&g_um_kept), (unsigned long long)atomic_load(&g_um_n));
        void vka_hostmem_log(void); vka_hostmem_log();   // the live Vulkan objects and the heap beside the maps (vka_hostmem.c): who holds the scudo blocks and kgsl maps
        last_line_ns = now; last_step = step; *line_due = 0;
    }
    maps_hist_log(&m, pct, step, hist_pct, now);
}
static void *maps_main(void *arg) {
    (void)arg; pthread_setname_np(pthread_self(), "vk-maps");
    int line_due = 1;
    for (;;) {
        int s = VKA_ENV("DM_VK_MAPS_PERIOD_S", 5); if (s < 1) s = 1;
        sleep((unsigned)s);
        maps_tick(&line_due);
    }
    return NULL;
}
static void maps_start_once(void) {
    if (!VKA_ENV("DM_VK_MAPS", 1)) { VLOG("DM_VK_MAPS=0: the memory maps are not counted (no budget for the dirty tracker, no compaction)"); return; }
    pthread_t th; if (pthread_create(&th, NULL, maps_main, NULL)) { VRED("memory maps: the counting thread did not start"); return; }
    pthread_detach(th);
}
static void maps_start(void) { static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, maps_start_once); }

// The `[mem] rss:` line (vka_rsslog.h; docs/reference/memory.md "A per-category RSS line"): where the process's RAM is, by category, every DM_MEM_RSSLOG seconds (60; 0 off)
// and at the first frame the game presents. Its own thread, never the render thread: /proc/self/smaps costs tens of ms with tens of thousands of maps and holds the
// address space's lock for each read, so it is read once a minute, in one pass of 128 KiB reads with no allocation
static void rss_slurp(const char *path, char *b, size_t n) {
    b[0] = 0; int fd = open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return;
    size_t have = 0; ssize_t k; while (have + 1 < n && (k = read(fd, b + have, n - 1 - have)) > 0) have += (size_t)k;
    close(fd); b[have] = 0;
}
static void rss_log(const char *why) {
    uint8_t *gb; size_t gs; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    static char buf[131072], roll[2048], mi[4096], line[1536];
    vkrs_t st; vkrs_init(&st);
    int fd = open("/proc/self/smaps", O_RDONLY | O_CLOEXEC); if (fd < 0) return;
    size_t have = 0; ssize_t k; uint64_t t0 = mono_ns();
    for (;;) {
        if (have == sizeof buf) have = 0;   // a line longer than the buffer is not smaps' text: dropped
        if ((k = read(fd, buf + have, sizeof buf - have)) <= 0) break;
        have += (size_t)k; size_t s = 0;
        for (size_t i = 0; i < have; i++) if (buf[i] == '\n') { vkrs_line(&st, (uint64_t)(uintptr_t)gb, (uint64_t)(uintptr_t)gb + gs, buf + s, i - s); s = i + 1; }
        memmove(buf, buf + s, have - s); have -= s;
    }
    close(fd);
    double ms = (mono_ns() - t0) / 1e6;
    rss_slurp("/proc/self/smaps_rollup", roll, sizeof roll); rss_slurp("/proc/meminfo", mi, sizeof mi);
    vkrs_format(line, sizeof line, &st, roll, mi);
    LOG("[mem] rss: %s; read in %.0f ms (%s, DM_MEM_RSSLOG)", line, ms, why);
}
static void *rss_main(void *arg) {
    (void)arg; pthread_setname_np(pthread_self(), "vk-rss");
    const char *e = getenv("DM_MEM_RSSLOG"); int period = e && *e ? atoi(e) : 60;
    if (period <= 0) return NULL;
    uint64_t vka_frame(void); int first = 0; uint64_t last = mono_ns();
    for (;;) {
        sleep(1);
        uint64_t now = mono_ns();
        if (!first && vka_frame() > 0) { first = 1; last = now; rss_log("first frame"); }
        else if (now - last >= (uint64_t)period * 1000000000ull) { last = now; rss_log("periodic"); }
    }
    return NULL;
}
static void rss_start_once(void) { pthread_t th; if (!pthread_create(&th, NULL, rss_main, NULL)) pthread_detach(th); }
static void rss_start(void) { static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, rss_start_once); }

// Hooks called by hle_svc.c for guest address-space layout, opening and release
void dm_gfx_guest_region(void *base, size_t size, const char *name) {
    int i = name && !strcmp(name, "alias") ? 1 : 0;
    g_give_reg[i].lo = (uintptr_t)base;
    g_give_reg[i].hi = (uintptr_t)base + size;
}
void dm_gfx_guest_open(void *lo, size_t n) {
    if (n) give_wait_range((uintptr_t)lo, (uintptr_t)lo + n);
}
int dm_gfx_guest_release(uintptr_t lo, uintptr_t hi) { return vka_mem_release(lo, hi); }
// A guest code address as module and offset (log lines; vka_draw.c's dispatch census): 0 = in no module
int vka_mod_off(uint64_t addr, const char **name, uint64_t *off) {
    module_t *m = addr ? module_of((const void *)(uintptr_t)addr) : NULL;
    if (!m) return 0;
    *name = m->name; *off = addr - (uint64_t)(uintptr_t)m->base; return 1;
}
// ---------- File-backed pools (DM_MEM_FILEBACK; vka_fileback.h) ----------
// From Anka Native (EddizEge's MIT fork, v0.2.2; NOTICE.md). DM_MEM_FILEBACK (read once; default 1 with the shader kind, every game; 0 turns it off; the launcher's
// per-game "RAM saver (uses storage)" sets DM_MEM_FILEBACK_KINDS=shader,texture): a memory pool of the kinds DM_MEM_FILEBACK_KINDS names (default "shader";
// "shader,texture" adds the large ones) becomes, at
// nvnMemoryPoolInitialize (hle_nvn.c, after mtl_pool_add), a MAP_SHARED mapping of an unlinked sparse file in TMPDIR (the app's cache folder) instead of private anonymous
// memory, by the swap the placements use: the range read-only (writers wait in the fault hook and the pre-write hook), the pages that hold data copied into the file's
// mapping elsewhere, that mapping moved over the range with mremap, the protections put back. Why: a pool the GPU is not given is written once and read rarely on the CPU
// (the host hashes shader code, vka_tex.c reads texture storage to make its images), and as anonymous memory under pressure it sits in zram, which keeps ~0.6-0.7 of each
// byte in RAM; as clean file pages the kernel drops it and reads it back from flash when touched. Only pools the GPU has not been given: one placed later (mtl_pool_need)
// has its pages replaced by the placed map as any pool's (the bytes copied first), and that part of the file is punched out (fb_placed). At nvnMemoryPoolFinalize
// (mtl_pool_del) what is still the file's goes back to anonymous memory with its bytes (the file's data extents) and the file range is punched; a release of guest memory
// under it (vka_mem_release) drops it (the host maps fresh pages there next). Kinds: shader = NVN_MEMORY_POOL_FLAGS_SHADER_CODE; texture = any other pool of
// DM_MEM_FILEBACK_MB (64) MiB or more that is neither virtual, physical nor compressible (a game's large texture pools: each area load writes what it streams into them to
// flash, so only when chosen). The shader kind needs a shader-code pool that stays unplaced: hle_nvn.c "Shader-code pools" (DM_VK_PLACE_SHADER_POOLS=0, the default)
// places one only for a command that hands the GPU data in it, not for the program addresses the game takes; with DM_VK_PLACE_SHADER_POOLS=1 its address places it and
// punches it out of the file at once, so the kind is off then (the copy and the flash writes would be for nothing). Shader code is written once per load and read on the
// CPU only (keys_hash), so its flash writes are about the game's shader code a boot. A failure
// leaves the range anonymous with its bytes ([RED] line), never half moved. Logged: each pool moved and given back (the first 8, then every 64th), the MiB moved and read
// back, the file's blocks on disk, the process's write_bytes since the first move (all of its writes to storage, not only these), the failures
static pthread_mutex_t g_fbmu = PTHREAD_MUTEX_INITIALIZER;   // the table and the file's size; lock order g_pl, then g_fbmu (never held across a swap)
static vkfb_tab g_fb;                                         // pieces still mapped from the file (g_fb_n declared above)
static int g_fb_fd = -2, g_fb_pm = -2, g_fb_err; static uint64_t g_fb_next;
static struct { uint64_t pools, moved, back, cut, fails, back_fails, gone; int64_t wb0; } g_fbs;
static uint64_t fb_mem_total(void) {   // /proc/meminfo MemTotal in bytes, 0 unknown
    FILE *f = fopen("/proc/meminfo", "re"); if (!f) return 0;
    char ln[128]; unsigned long long kb = 0; while (fgets(ln, sizeof ln, f)) if (sscanf(ln, "MemTotal: %llu kB", &kb) == 1) break;
    fclose(f); uint64_t t = (uint64_t)kb << 10; vka_mc_adjust(&t, NULL, 0); return t;   // (DM_MEM_CLASS_GB)
}
static int fb_kinds(void) {   // bit 1 shader, bit 2 texture; 0 off
    static int v = -1;
    if (v >= 0) return v;
    const char *e = getenv("DM_MEM_FILEBACK"), *k = getenv("DM_MEM_FILEBACK_KINDS");
    int on = e && *e ? atoi(e) > 0 : 1; v = 0;   // (default on: the shader kind)
    if (on) { const char *ks = k && *k ? k : "shader"; v = (strstr(ks, "shader") ? 1 : 0) | (strstr(ks, "texture") ? 2 : 0);
              // (build 514) The profile's ram_saver_fileback_texture off: the texture kind RAM saver asks for is left out, unless DM_MEM_FILEBACK_TEXTURE=1. Ocarina of Time
              // rewrites its texture pools at every area load: 7.3 GB of file pages dirtied in 3.5 minutes with ~500 MB always waiting for flash, 5.8 hitches of 250 ms or
              // more a minute; with them anonymous, 2.8 GB in 21 minutes and 1.7 a minute (AYN Thor Max, 2026-12-06, docs/reference/memory.md)
              // (build 529) Only on phones over the 12 GB class: on smaller ones that kept up to the texture pools' size more in RAM, and testers who had turned
              // RAM saver on for want of memory saw it spike after 514. DM_MEM_FILEBACK_TEXTURE=1 keeps the texture kind, =0 leaves it out, unset decides by MemTotal
              const char *ft = getenv("DM_MEM_FILEBACK_TEXTURE");
              uint64_t total = fb_mem_total();
              int keep = ft && *ft ? atoi(ft) > 0 : DM_GAME_RAM_SAVER_FILEBACK_TEXTURE || (total && total <= VKTL_12GB);
              if ((v & 2) && !keep) {
                  v &= ~2; VLOG("file-backed pools: texture kind left out for this game (the profile's ram_saver_fileback_texture off, MemTotal %llu MiB over the 12 GB class; DM_MEM_FILEBACK_TEXTURE=1 keeps it)",
                                (unsigned long long)(total >> 20)); }
              else if ((v & 2) && !DM_GAME_RAM_SAVER_FILEBACK_TEXTURE)
                  VLOG("file-backed pools: texture kind kept (MemTotal %llu MiB, the 12 GB class or under%s): the profile leaves it out only on phones with more memory", (unsigned long long)(total >> 20), ft && *ft ? ", DM_MEM_FILEBACK_TEXTURE" : "");
              if ((v & 1) && !nvn_shader_pools_deferred()) { v &= ~1; VLOG("file-backed pools: shader kind off: DM_VK_PLACE_SHADER_POOLS=1 places shader-code pools for their address"); }
              if (v) VLOG("file-backed pools (DM_MEM_FILEBACK): %s%s%s (DM_MEM_FILEBACK_KINDS=%s), an unlinked file in %s", v & 1 ? "shader-code pools" : "", v == 3 ? " and " : "",
                   v & 2 ? "texture pools (large: flash writes at every area load)" : "", ks, getenv("TMPDIR") ? getenv("TMPDIR") : "(no TMPDIR: off)");
              if (!v && !strstr(ks, "shader") && !strstr(ks, "texture")) VRED("DM_MEM_FILEBACK_KINDS=%s names no kind (shader, texture): file-backed pools stay off", ks); }
    return v;
}
static int64_t proc_write_bytes(void) {   // /proc/self/io write_bytes, -1 unknown
    FILE *f = fopen("/proc/self/io", "re"); if (!f) return -1;
    char ln[128]; long long v = -1; while (fgets(ln, sizeof ln, f)) if (sscanf(ln, "write_bytes: %lld", &v) == 1) break;
    fclose(f); return v;
}
static void fb_line(char *b, size_t n) {   // (caller holds g_fbmu) the state for the log lines
    int64_t d = g_fb_fd >= 0 ? vkfb_disk(g_fb_fd) : -1, wb = proc_write_bytes();
    snprintf(b, n, "%d pieces, %.1f MiB file-backed; moved %.1f MiB in %llu pools, read back %.1f MiB, %.1f MiB cut by placements or releases; file blocks %.1f MiB (reserved at each move, written or not); process write_bytes %.1f MiB since the first; %llu failures",
             g_fb.n, vkfb_tab_bytes(&g_fb) / 1048576.0, g_fbs.moved / 1048576.0, (unsigned long long)g_fbs.pools, g_fbs.back / 1048576.0, g_fbs.cut / 1048576.0, d >= 0 ? d / 1048576.0 : -1.0,
             wb >= 0 && g_fbs.wb0 >= 0 ? (wb - g_fbs.wb0) / 1048576.0 : -1.0, (unsigned long long)(g_fbs.fails + g_fbs.back_fails));
}
int dm_gfx_fileback_line(char *b, size_t n) {   // hle_nvn.c shp_report: the totals line (0: no pool was moved and none failed)
    pthread_mutex_lock(&g_fbmu);
    int any = g_fbs.pools || g_fbs.fails; if (any) fb_line(b, n);
    pthread_mutex_unlock(&g_fbmu);
    return any;
}
// Read the file-backed total without waiting while the image cache holds its lock.
uint64_t vka_fileback_bytes(void) {
    static _Atomic uint64_t last;
    if (!pthread_mutex_trylock(&g_fbmu)) {
        atomic_store_explicit(&last, vkfb_tab_bytes(&g_fb), memory_order_relaxed);
        pthread_mutex_unlock(&g_fbmu);
    }
    return atomic_load_explicit(&last, memory_order_relaxed);
}
// The readable runs of a range (vka_fileback.h's copies): 0 = a run is not mapped or the runs were not read (not moved then)
static int fb_runs(uintptr_t lo, uintptr_t hi, prun *pr, int *npr, vkfb_run *rr, int *nrr) {
    *npr = prot_runs(lo, hi, pr, MAXRUN); *nrr = 0;
    if (!prot_known(pr, npr, lo, hi)) return 0;
    for (int i = 0; i < *npr; i++) if (pr[i].prot & PROT_READ) rr[(*nrr)++] = (vkfb_run){pr[i].lo, pr[i].hi};
    return 1;
}
static int fb_texture_allowed(void) {
    if (!VKA_ENV("DM_MEM_FILEBACK_ADAPTIVE", 0)) return 1;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    static uint64_t checked;
    static int held;
    uint64_t now = mono_ns();
    pthread_mutex_lock(&mu);
    if (!checked || now - checked >= 500000000ull) {
        char b[2048];
        rss_slurp("/proc/meminfo", b, sizeof b);
        const char *t = strstr(b, "MemTotal:"), *a = strstr(b, "MemAvailable:");
        uint64_t total = t ? strtoull(t + 9, NULL, 10) >> 10 : 0;
        uint64_t avail = a ? strtoull(a + 13, NULL, 10) >> 10 : 0;
        vka_mc_adjust(&total, &avail, 20);   // (DM_MEM_CLASS_GB)
        rss_slurp("/proc/pressure/memory", b, sizeof b);
        const char *field = strstr(b, "some avg10=");
        double psi = field ? strtod(field + 11, NULL) : -1;
        int was = held;
        held = vkfb_hold(held, total, avail, psi);
        if (was != held) VLOG("file-backed pools: new texture pools %s (MemAvailable %llu MiB, PSI %.1f%%)",
                              held ? "stay anonymous" : "can use storage", (unsigned long long)avail, psi);
        checked = now;
    }
    int allowed = !held;
    pthread_mutex_unlock(&mu);
    return allowed;
}
// ---------- Free memory kept (DM_MEM_FREE_KEEP_MB) ----------
// DM_MEM_FREE_KEEP_MB=n (live, default 0 = off): while MemFree is under n MiB, a thread of low priority hands the file-backed pools' pages back to the kernel, 2 MiB at a time in
// address order, until a quarter more than n is free. They are clean copies of the file, read back when touched. Why not leave it to the kernel: it does so only once something needs
// the memory, and that something then stands still for it. Ocarina of Time on the 16 GB AYN Thor Max kept 3 GB of pools in RAM with 100-250 MiB free (4.4 GB "available"), and Android's
// low-memory killer answered each start of the home screen (about 130 MB) with "critical pressure and device is low on memory", twice a second for minutes (2.0.766-2.0.769). Each
// start makes a GPU context, and four of five GPU hangs seen in those minutes held that process's buffer addresses. At most 256 MiB a turn, 2 s apart; 20 s after a turn that found
// little. A stretch that is back in RAM after it was let go is left alone for a while (vkfb_may_go)
#ifndef MADV_PAGEOUT
#define MADV_PAGEOUT 21
#endif
static uint64_t mem_free_mb(uint64_t *avail) {
    char b[1024]; rss_slurp("/proc/meminfo", b, sizeof b); const char *f = strstr(b, "MemFree:"), *a = strstr(b, "MemAvailable:");
    if (avail) *avail = a ? strtoull(a + 13, NULL, 10) >> 10 : 0;
    return f ? strtoull(f + 8, NULL, 10) >> 10 : UINT64_MAX;
}
// DM_MEM_FREE_KEEP_NORMAL_MB=n (live, default 0 = off): the same while the kernel's Normal zone has under n MiB free and a thread somewhere had to free memory itself since the last look
// (/proc/vmstat allocstall), whatever is free elsewhere, and then stretches in use go too, at most 256 MiB every 3 s. The driver's memory and the kernel's own can come only from that
// zone; the Movable zone (4 GiB on the AYN Thor Max) holds the rest of the free pages, so MemFree says 400-500 MiB while the zone has 45-100. On 2026-12-24 (2.0.772) Android ended
// the home screen and others 344 times in 100 s like that, from one area load on, and stopped when the zone was back over 180. Nothing where /proc/zoneinfo or vmstat is closed to apps
static int64_t zone_normal_free_mb(void) {
    static char b[16384]; rss_slurp("/proc/zoneinfo", b, sizeof b); const char *z = strstr(b, "zone   Normal"), *f = z ? strstr(z, "pages free") : NULL;
    return f ? (int64_t)(strtoull(f + 10, NULL, 10) >> 8) : -1;
}
static int64_t alloc_stalls(void) {
    static char b[16384]; rss_slurp("/proc/vmstat", b, sizeof b); int64_t n = -1;
    for (const char *k = b; (k = strstr(k, "\nallocstall_")); ) { k = strchr(k, ' '); if (!k) break; n = (n < 0 ? 0 : n) + (int64_t)strtoull(k, NULL, 10); }
    return n;
}
static void *memkeep_main(void *arg) {
    (void)arg; pthread_setname_np(pthread_self(), "vk-memkeep"); setpriority(PRIO_PROCESS, 0, 10);
    uint64_t t_press = 0, npress = 0, t_turn = 0; int64_t zlow = INT64_MAX, stalls = -1, st0 = -1;
    uintptr_t cur = 0; static vkfb_heat heat[VKFB_HEAT]; uint64_t turns = 0, wturns = 0, out = 0, busy = 0, hot = 0, lowest = UINT64_MAX, t_log = mono_ns(), under = 0, polls = 0; int err = 0, said = 0;
    for (;;) {
        int keep = VKA_ENV("DM_MEM_FREE_KEEP_MB", 0);
        if (keep <= 0) { usleep(2000000); continue; }
        uint64_t avail = 0, fr = mem_free_mb(&avail); polls++; if (fr < lowest) lowest = fr;
        int zkeep = VKA_ENV("DM_MEM_FREE_KEEP_NORMAL_MB", 0); int64_t zn = zkeep > 0 ? zone_normal_free_mb() : -1; if (zn >= 0 && zn < zlow) zlow = zn;
        int64_t st = zn >= 0 ? alloc_stalls() : -1; int stalled = st >= 0 && stalls >= 0 && st > stalls; stalls = st; if (st0 < 0) st0 = st;
        int press = stalled && zn < zkeep && mono_ns() - t_press > 3000000000ull;
        if (press) { t_press = mono_ns(); npress++; }
        if (fr < (uint64_t)keep) under++;
        if (press || (fr < (uint64_t)keep && mono_ns() >= t_turn)) {
            uint64_t t0 = mono_ns(), want = press ? 256ull << 20 : ((uint64_t)keep + (uint64_t)keep / 4 - fr) << 20, got = 0, seen = 0, all = vka_fileback_bytes(); if (want > 256ull << 20) want = 256ull << 20;
            uint32_t now_s = (uint32_t)(t0 / 1000000000ull); hot = 0;
            while (got < want && seen < all) {
                uintptr_t lo, hi; uint64_t off; pthread_mutex_lock(&g_fbmu); int ok = vkfb_next(&g_fb, &cur, 2 << 20, &lo, &hi, &off); pthread_mutex_unlock(&g_fbmu); if (!ok) break;
                // (without the lock from here: a range placed or given back meanwhile is refused by the kernel, or its pages go to swap; its bytes are the same either way)
                seen += hi - lo; int r0 = vkfb_resident(lo, hi); if (r0 < 128) continue;   // (a quarter of the 2 MiB: a few pages read back are not worth a turn)
                if (!vkfb_may_go(heat, lo, now_s)) { hot += hi - lo; if (!press) continue; }
                if (madvise((void *)lo, hi - lo, MADV_PAGEOUT)) { err = errno; if (err == EINVAL && !said) { said = 1; VLOG("free memory kept: MADV_PAGEOUT refused at %#lx (%s)", (unsigned long)lo, strerror(err)); } continue; }
                int r1 = vkfb_resident(lo, hi); if (r1 >= 0 && r1 < r0) { got += (uint64_t)(r0 - r1) * VKFB_PG; vkfb_went(heat, lo, now_s); }
                if (r1 > r0 / 2) sync_file_range(g_fb_fd, (off64_t)off, (off64_t)(hi - lo), SYNC_FILE_RANGE_WRITE);   // (not written to flash yet: started now, gone at the next turn)
                usleep(500);
            }
            turns++; wturns++; out += got; busy += mono_ns() - t0; t_turn = mono_ns() + (got < 16u << 20 ? 20000000000ull : 2000000000ull);
            if (turns <= 4) VLOG("free memory kept: %llu MiB free (%llu available), under %d: %.1f MiB of file-backed pools let go of RAM in %.0f ms (%.0f of %.0f MiB looked at), %llu MiB free now (DM_MEM_FREE_KEEP_MB)",
                                 (unsigned long long)fr, (unsigned long long)avail, keep, got / 1048576.0, (mono_ns() - t0) / 1e6, seen / 1048576.0, all / 1048576.0, (unsigned long long)mem_free_mb(NULL));
        }
        if (mono_ns() - t_log > 30000000000ull && polls) {
            VLOG("free memory kept, the last %.0f s: lowest %llu MiB free, now %llu; under %d MiB at %llu of %llu looks; %llu turns let %.1f MiB go in %.0f ms; %.0f MiB in use; the Normal zone's lowest %lld MiB, %lld allocations stood still, %llu turns for them took pages in use too (DM_MEM_FREE_KEEP_NORMAL_MB)", (mono_ns() - t_log) / 1e9, (unsigned long long)lowest,
                 (unsigned long long)fr, keep, (unsigned long long)under, (unsigned long long)polls, (unsigned long long)wturns, out / 1048576.0, busy / 1e6, hot / 1048576.0, zlow == INT64_MAX ? -1ll : (long long)zlow, (long long)(stalls - st0), (unsigned long long)npress);
            t_log = mono_ns(); lowest = UINT64_MAX; under = polls = wturns = out = busy = npress = 0; zlow = INT64_MAX; st0 = stalls;
        }
        usleep(250000);
    }
    return NULL;
}
// ---------- Idle game memory out of RAM (DM_MEM_HEAP_OUT_MB) ----------
// DM_MEM_HEAP_OUT_MB=n (live once set at the start, default 0 = off): while MemAvailable is under n MiB, a thread of low priority hands the game's own memory (the guest block's private
// anonymous maps) to the kernel's compressed swap, 2 MiB at a time (MADV_PAGEOUT), and leaves a stretch that comes back alone for a minute, twice as long each time (vkfb_heat).
// Pokemon Pokopia keeps 2,755 MiB of it in RAM from its first minute on and touches 339 MiB of that in 45 s of play; 770 MiB of it are zeros, which zram keeps for nothing, the rest
// shrinks to about a third (AYN Thor Max, 2026-12-24). The kernel does the same by itself, but only once memory has run out, and then Android ends the game before it is done.
// No byte can be lost: the kernel moves the pages, and a touch brings one back. Not under a fifth of the swap left (at least 384 MiB): with none left the killer is stricter still
static void meminfo_mb(uint64_t *avail, uint64_t *stotal, uint64_t *sfree) {
    char b[2048]; rss_slurp("/proc/meminfo", b, sizeof b); const char *a = strstr(b, "MemAvailable:"), *t = strstr(b, "SwapTotal:"), *f = strstr(b, "SwapFree:");
    *avail = a ? vka_mc_avail(strtoull(a + 13, NULL, 10), 10) >> 10 : 0; *stotal = t ? strtoull(t + 10, NULL, 10) >> 10 : 0; *sfree = f ? strtoull(f + 9, NULL, 10) >> 10 : 0;
}
enum { HO_CHUNK = 2 << 20, HO_RANGES = 8192 };
static int heapout_ranges(uint64_t (*rg)[2], uint64_t glo, uint64_t ghi) {   // the guest block's private anonymous maps the game can read, whole stretches of 2 MiB of each
    FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; int n = 0; if (!f) return 0;
    while (n < HO_RANGES && fgets(ln, sizeof ln, f)) {
        unsigned long lo, hi, ino; char pm[8]; int at = 0;
        if (sscanf(ln, "%lx-%lx %7s %*x %*s %lu %n", &lo, &hi, pm, &ino, &at) < 4 || hi <= glo) continue;
        if (lo >= ghi) break;
        if (pm[0] != 'r' || pm[3] != 'p' || ino || (at && ln[at] == '/')) continue;
        uint64_t a = (lo + HO_CHUNK - 1) & ~(uint64_t)(HO_CHUNK - 1), e = hi & ~(uint64_t)(HO_CHUNK - 1);
        if (e > a) { rg[n][0] = a; rg[n][1] = e; n++; }
    }
    fclose(f); return n;
}
static int heapout_present(int pm, uint64_t lo) {   // pages of the stretch in RAM (pagemap bit 63), -1 not known
    static uint64_t v[HO_CHUNK / VKFB_PG]; if (pread(pm, v, sizeof v, (off_t)(lo / VKFB_PG * 8)) != (ssize_t)sizeof v) return -1;
    int k = 0; for (size_t i = 0; i < sizeof v / sizeof *v; i++) k += (int)(v[i] >> 63);
    return k;
}
static void *heapout_main(void *arg) {
    (void)arg; pthread_setname_np(pthread_self(), "vk-heapout"); setpriority(PRIO_PROCESS, 0, 10);
    int pm = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC); static uint64_t rg[HO_RANGES][2]; static vkfb_heat heat[VKFB_HEAT];
    uint8_t *gb = NULL; size_t gs = 0; void svc_guest_range(uint8_t **base, size_t *size); svc_guest_range(&gb, &gs);
    if (pm < 0 || !gb || !gs) { VLOG("idle game memory stays in RAM: no page map (DM_MEM_HEAP_OUT_MB)"); if (pm >= 0) close(pm); return NULL; }
    void *t = mmap(NULL, VKFB_PG, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); int no = t == MAP_FAILED || madvise(t, VKFB_PG, MADV_PAGEOUT); if (t != MAP_FAILED) munmap(t, VKFB_PG);
    if (no) { VLOG("idle game memory stays in RAM: this kernel has no MADV_PAGEOUT (DM_MEM_HEAP_OUT_MB)"); close(pm); return NULL; }
    uint64_t passes = 0, all = 0, wout = 0, wback = 0, wns = 0, t_log = mono_ns(), wp = 0;
    for (;;) {
        int want = VKA_ENV("DM_MEM_HEAP_OUT_MB", 0); uint64_t av, st, sf; meminfo_mb(&av, &st, &sf); uint64_t flo = st / 5 > 384 ? st / 5 : 384;
        if (want > 0 && vka_frame() && av < (uint64_t)want && sf > flo) {
            uint64_t t0 = mono_ns(), out = 0, back = 0, in = 0, a0 = av, s0 = sf; int n = heapout_ranges(rg, (uint64_t)gb, (uint64_t)gb + gs), k = 0, stop = 0, err = 0;
            for (int i = 0; i < n && !stop; i++) for (uint64_t a = rg[i][0]; a < rg[i][1] && !stop; a += HO_CHUNK) {
                int r0 = heapout_present(pm, a); if (r0 < 0) continue;
                in += (uint64_t)r0; if (r0 < 64) continue;   // (a few pages that came back are not worth a turn)
                uint32_t now_s = (uint32_t)(mono_ns() / 1000000000ull);
                if (!vkfb_may_go(heat, a, now_s)) { back += (uint64_t)r0; continue; }
                if (madvise((void *)a, HO_CHUNK, MADV_PAGEOUT)) { err = 1; continue; }   // (the map changed meanwhile: a pool placed there)
                int r1 = heapout_present(pm, a); if (r1 >= 0 && r1 < r0) { out += (uint64_t)(r0 - r1); vkfb_went(heat, a, now_s); }
                if (!(++k & 15)) { meminfo_mb(&av, &st, &sf); if (av >= (uint64_t)want + 512 || sf <= flo) stop = 1; }
                usleep(1500);
            }
            passes++; wp++; all += out; wout += out; wback = back; wns += mono_ns() - t0; meminfo_mb(&av, &st, &sf);
            if (passes <= 4) VLOG("idle game memory: %.0f of %.0f MiB pushed out of RAM in %.0f ms (%.0f MiB in use, left alone); available %llu -> %llu MiB, swap free %llu -> %llu of %llu MiB%s (DM_MEM_HEAP_OUT_MB=%d)", out / 256.0, in / 256.0,
                                  (mono_ns() - t0) / 1e6, back / 256.0, (unsigned long long)a0, (unsigned long long)av, (unsigned long long)s0, (unsigned long long)sf, (unsigned long long)st, err ? "; some refused" : "", want);
        }
        if (mono_ns() - t_log > 60000000000ull && wp) {
            VLOG("idle game memory, the last %.0f s: %.0f MiB pushed out in %llu passes (%.0f ms), %.0f in all; %.0f MiB in use, left alone; available %llu MiB, swap free %llu of %llu MiB", (mono_ns() - t_log) / 1e9, wout / 256.0,
                 (unsigned long long)wp, wns / 1e6, all / 256.0, wback / 256.0, (unsigned long long)av, (unsigned long long)sf, (unsigned long long)st);
            t_log = mono_ns(); wout = wns = wp = 0;
        }
        usleep(3000000);
    }
    return NULL;
}
static void heapout_make(void) { pthread_t th; if (getenv("DM_MEM_HEAP_OUT_MB")) { if (pthread_create(&th, NULL, heapout_main, NULL)) VRED("idle game memory: no thread"); else pthread_detach(th); } }
static void heapout_start(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, heapout_make); }
static void memkeep_start(void) { pthread_t th; if (pthread_create(&th, NULL, memkeep_main, NULL)) VRED("free memory kept: no thread"); else pthread_detach(th); }
void dm_gfx_pool_fileback(const void *mem, uint64_t size, int kind) {   // hle_nvn.c nvnMemoryPoolInitialize, after mtl_pool_add; kind 1 shader code, 2 other
    int k = fb_kinds(); if (!(k & kind) || !size) return;
    if (kind == 2) { static int64_t mb = -1; if (mb < 0) { const char *e = getenv("DM_MEM_FILEBACK_MB"); mb = e && *e ? atoll(e) : 64; } if (size < (uint64_t)mb << 20 || !fb_texture_allowed()) return; }
    uintptr_t lo = (uintptr_t)mem, hi = lo + size; const char *what = kind == 1 ? "shader code" : "texture";
    if ((lo | size) & (VKFB_PG - 1)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("file-backed pools: pool %#lx+%#llx is not page aligned: stays anonymous", (unsigned long)lo, (unsigned long long)size); return; }
    uint64_t t0 = mono_ns();
    pthread_mutex_lock(&g_pl);   // no placement over it meanwhile
    int si = sg_find(hi - 1), placed = si >= 0 && g_sg[si].hi > lo;   // (the last segment starting below hi: segments are disjoint and sorted)
    pthread_mutex_lock(&g_fbmu);
    int over = 0; for (int i = 0; i < g_fb.n; i++) over |= g_fb.p[i].lo < hi && lo < g_fb.p[i].hi;
    if (g_fb_fd == -2) {
        const char *dir = getenv("TMPDIR"); g_fb_fd = dir && *dir ? vkfb_open(dir, &g_fb_err) : (g_fb_err = ENOENT, -1);
        g_fb_pm = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC); g_fbs.wb0 = proc_write_bytes();
        if (g_fb_fd < 0) VRED("file-backed pools: no unlinked file in TMPDIR %s (%s): pools stay anonymous memory", dir ? dir : "(unset)", strerror(g_fb_err));
        else VLOG("file-backed pools: unlinked file in %s (descriptor %d)%s", dir, g_fb_fd, g_fb_pm < 0 ? "; /proc/self/pagemap not readable: every readable page of a pool is looked at (zero pages still skipped)" : "");
    }
    int room = (g_fb_fd >= 0 && !placed && !over) ? vkfb_tab_room(&g_fb, 1) : 0;
    if (room) g_fb.reserved++;
    int64_t off = !room ? -ENOMEM : vkfb_alloc(g_fb_fd, &g_fb_next, size);
    if (room && off < 0) g_fb.reserved--;
    pthread_mutex_unlock(&g_fbmu);
    if (off < 0) {
        pthread_mutex_unlock(&g_pl);
        if (g_fb_fd >= 0 && (placed || over)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("file-backed pools: pool %#lx+%#llx (%s) %s: stays as it is", (unsigned long)lo, (unsigned long long)size, what,
                                                                                     placed ? "is placed memory already" : "overlaps a file-backed piece"); }
        else if (g_fb_fd >= 0) { g_fbs.fails++; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("file-backed pools: pool %#lx+%#llx (%s): the file did not grow (%s): stays anonymous memory", (unsigned long)lo, (unsigned long long)size, what, strerror((int)-off)); }
        return;
    }
    nvn_dirty_hold(mem, size);   // (as place: the tracker's protections must not change under the swap)
    prun pr[MAXRUN]; vkfb_run rr[MAXRUN]; int npr, nrr, r = -EFAULT, lost = 0; uint64_t copied = 0;
    int known = fb_runs(lo, hi, pr, &npr, rr, &nrr), exact = known;
    if (known) {
        int keep_cache = (kind == 2) && VKA_ENV("DM_MEM_FILEBACK_KEEP_CACHE", 0) && !vka_mem_trim_active();
        swap_begin(lo, hi);
        prot_readonly(pr, npr);   // writers wait in the fault hook from here
        r = vkfb_to_file_ex(g_fb_fd, (uint64_t)off, lo, size, rr, nrr, g_fb_pm, &copied, &lost, !keep_cache);
        if (lost > 0) plat_mem_name_guest((void *)lo, size);   // (mapped again as anonymous memory from the copy)
        if (!r || lost > 0) prot_apply(pr, npr);   // the new mapping is read-write: the protections the range had
        else if (!lost) for (int i = 0; i < npr; i++) sw_mprotect(pr[i].lo, pr[i].hi - pr[i].lo, pr[i].prot);   // not moved: the old pages, their protections back
        swap_end_ok(exact && !lost);   // (lost < 0: the failed mremap took the range down and it could not be mapped again; the file holds its only copy)
        swap_end();
    }
    nvn_dirty_unhold();
    pthread_mutex_unlock(&g_pl);
    char st[400];
    pthread_mutex_lock(&g_fbmu);
    if (g_fb.reserved > 0) g_fb.reserved--;
    if (!r || lost < 0) vkfb_tab_insert(&g_fb, lo, hi, (uint64_t)off);   // room was pre-reserved before moving pages (Asterwake 75c23524); lost < 0: kept, the file has the only copy (Banana Native 76ec7bba, GPL)
    int nlog = 0; if (!r) { g_fbs.pools++; g_fbs.moved += copied; atomic_store(&g_fb_n, g_fb.n); nlog = g_fbs.pools <= 8 || !(g_fbs.pools & 63); } else g_fbs.fails++;
    if (r && r != -ENOMEM && lost >= 0) vkfb_punch(g_fb_fd, (uint64_t)off, size);
    fb_line(st, sizeof st);
    pthread_mutex_unlock(&g_fbmu);
    if (lost < 0) VRED("file-backed pools: pool %#lx-%#lx (%s): unmapped after a failed recovery; its range of the file is kept", (unsigned long)lo, (unsigned long)hi, what);
    else if (r == -ENOMEM && known) {   // moved, but not recorded: back to anonymous memory now
        pthread_mutex_lock(&g_pl); swap_begin(lo, hi); prot_readonly(pr, npr); uint64_t c2; int l2;
        int r2 = vkfb_to_anon(g_fb_fd, (uint64_t)off, lo, size, rr, nrr, &c2, &l2); if (!r2 || l2 > 0) plat_mem_name_guest((void *)lo, size); prot_apply(pr, npr); swap_end_ok(0); swap_end(); pthread_mutex_unlock(&g_pl);
        if (!r2 || l2 > 0) { pthread_mutex_lock(&g_fbmu); vkfb_punch(g_fb_fd, (uint64_t)off, size); pthread_mutex_unlock(&g_fbmu); }
        VRED("file-backed pools: pool %#lx+%#llx (%s): no room in the table: %s", (unsigned long)lo, (unsigned long long)size, what, !r2 || l2 > 0 ? "moved back to anonymous memory" : "STAYS FILE-BACKED, not in the table");
    } else if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8)
        VRED("file-backed pools: pool %#lx+%#llx (%s) not moved: %s%s; it stays anonymous memory with its bytes. %s", (unsigned long)lo, (unsigned long long)size, what,
             known ? strerror(-r) : "its protections were not read or a page of it is not mapped", lost ? " (the range was taken down by the failed mremap and mapped again from the copy)" : "", st); }
    else if (nlog) VLOG("file-backed pools: pool %#lx+%.1f MiB (%s): %.1f MiB of data moved to the file (%.1f ms); %s", (unsigned long)lo, size / 1048576.0, what, copied / 1048576.0, (mono_ns() - t0) / 1e6, st);
    if (!r && getenv("DM_MEM_FREE_KEEP_MB")) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, memkeep_start); }
    if (!r) sync_file_range(g_fb_fd, off, (off64_t)size, SYNC_FILE_RANGE_WRITE);   // its dirty pages start to go to flash now (no wait), so they are clean, and droppable, sooner
}
// A placement replaced [lo, hi) (caller holds g_pl): file-backed pieces there are no longer mapped; their file ranges are punched (the bytes went into the placed memory)
static void fb_placed(uintptr_t lo, uintptr_t hi) {
    if (!atomic_load_explicit(&g_fb_n, memory_order_relaxed)) return;
    pthread_mutex_lock(&g_fbmu);
    int k = 0, bad = 0;
    vkfb_piece p;
    for (;;) {
        int r = vkfb_take(&g_fb, lo, hi, &p);
        if (r < 0) { bad = 1; break; }
        if (r == 0) break;
        vkfb_punch(g_fb_fd, p.off, p.hi - p.lo);
        g_fbs.cut += p.hi - p.lo;
        k++;
    }
    atomic_store(&g_fb_n, g_fb.n);
    pthread_mutex_unlock(&g_fbmu);
    if (bad) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VRED("file-backed pools: placement %#lx-%#lx: table split out of memory after %d pieces", (unsigned long)lo, (unsigned long)hi, k); }
    else if (k) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("file-backed pools: placement %#lx-%#lx took %d file-backed piece%s (punched out of the file)", (unsigned long)lo, (unsigned long)hi, k, k == 1 ? "" : "s"); }
}
// [lo, hi) finalized (back: its pieces go back to anonymous memory, with their bytes) or released by the host (back 0: dropped, the host maps fresh pages there)
static void fb_gone(uintptr_t lo, uintptr_t hi, int back) {
    if (!atomic_load_explicit(&g_fb_n, memory_order_relaxed) || hi <= lo) return;
    uint64_t t0 = mono_ns();
    if (back) pthread_mutex_lock(&g_pl);   // (no placement over it meanwhile; a release runs with the range going away)
    pthread_mutex_lock(&g_fbmu);
    int cap = g_fb.n + 1; vkfb_piece *cut = malloc((size_t)cap * sizeof *cut);
    int k = cut ? vkfb_cut(&g_fb, lo, hi, cut, cap) : 0;
    if (k > cap) k = cap;
    if (!back) for (int i = 0; i < k; i++) { vkfb_punch(g_fb_fd, cut[i].off, cut[i].hi - cut[i].lo); g_fbs.cut += cut[i].hi - cut[i].lo; }
    atomic_store(&g_fb_n, g_fb.n);
    pthread_mutex_unlock(&g_fbmu);
    uint64_t rb = 0; int failed = 0, lostn = 0;
    for (int i = 0; back && i < k; i++) {
        uintptr_t a = cut[i].lo, e = cut[i].hi; prun pr[MAXRUN]; vkfb_run rr[MAXRUN]; int npr, nrr, l = 0, r = -EFAULT; uint64_t c = 0;
        int known = fb_runs(a, e, pr, &npr, rr, &nrr);
        if (known) {
            swap_begin(a, e); prot_readonly(pr, npr);
            r = vkfb_to_anon(g_fb_fd, cut[i].off, a, e - a, rr, nrr, &c, &l);
            if (!r || l > 0) plat_mem_name_guest((void *)a, e - a);   // (named as the guest block again, as sw_mmap_fixed does: it merges with its neighbours)
            if (!r || l > 0) prot_apply(pr, npr); else if (!l) for (int j = 0; j < npr; j++) sw_mprotect(pr[j].lo, pr[j].hi - pr[j].lo, pr[j].prot);
            swap_end_ok(!r && !l); swap_end();
        }
        pthread_mutex_lock(&g_fbmu);
        if (l < 0) VRED("file-backed pools: %#lx-%#lx unmapped after a failed recovery; its range of the file is kept", (unsigned long)a, (unsigned long)e);
        if (!r || l > 0) { vkfb_punch(g_fb_fd, cut[i].off, e - a); rb += c; lostn += l; }   // (l < 0: the file has the only copy, Banana Native 76ec7bba, GPL)
        else { failed++; vkfb_tab_add(&g_fb, a, e, cut[i].off); atomic_store(&g_fb_n, g_fb.n); }   // still the file's: kept in the table (a later release or this range's next pool finds it)
        pthread_mutex_unlock(&g_fbmu);
    }
    if (back) pthread_mutex_unlock(&g_pl);
    free(cut);
    if (!k) return;
    char st[400]; pthread_mutex_lock(&g_fbmu); g_fbs.back += rb; g_fbs.back_fails += (uint64_t)failed; g_fbs.gone++; uint64_t ng = g_fbs.gone; fb_line(st, sizeof st); pthread_mutex_unlock(&g_fbmu);
    if (failed) VRED("file-backed pools: %#lx-%#lx: %d of %d pieces did not go back to anonymous memory (a mapping or the protections failed): they stay file-backed with their bytes. %s", (unsigned long)lo, (unsigned long)hi, failed, k, st);
    else if (ng <= 8 || !(ng & 63) || lostn) VLOG("file-backed pools: %#lx-%#lx %s: %d piece%s, %.1f MiB read back (%.1f ms)%s; %s", (unsigned long)lo, (unsigned long)hi, back ? "finalized, back to anonymous memory" : "released (dropped)",
                                                  k, k == 1 ? "" : "s", rb / 1048576.0, (mono_ns() - t0) / 1e6, lostn ? " (a failed mremap took a range down: mapped again from the copy)" : "", st);
}
#endif
