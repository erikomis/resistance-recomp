/*
 * The main thread's wait for a job flag, made to sleep on the flag itself.
 *
 * func_000B7DFC in game.self v1.7 waits for a 32-bit state word an SPU job
 * writes (done = 3 or 4): read the word, call func_000B7C68 (20 x 4 db8cyc
 * pauses), read the timebase for its 1 s timeout, again. Lifted, one pass is
 * ~100 ns, so the main thread spins on its core for as long as the job takes
 * (6.6% of the main thread in a 12/22 tablet profile, plus most of the
 * timebase reads attributed to it).
 *
 * res_flag_wait is an entry hook on func_000B7C68 (tools/ppu_entry_hooks.py,
 * RES_PPU_FLAG_WAIT), whose only caller is that loop; there r31 is the guest
 * address of the state word. On AArch64 Linux with the generic timer's event
 * stream (HWCAP_EVTSTRM), it loads the word exclusively and, if it is not done
 * yet, waits with WFE: the SPU's store to that line clears the exclusive
 * monitor and wakes the core at once, and the event stream ends the wait
 * after at most ~100 us anyway, so nothing can be missed. The core idles in
 * between instead of spinning. The guest sees the same loop, only fewer
 * passes. RES_FLAG_WAIT=0 turns it off at run time. Elsewhere it does nothing.
 *
 * res_spu_progress_wait does the same for the main thread's wait for SPU job
 * progress, func_00088BAC: `while (!func_005351D0(p)) func_000D8718();`, where
 * 005351D0 is true once the smallest of seven u16 progress counters the SPU
 * jobs write (obj+0x12 .. obj+0x1E, obj = *(p+4)) has reached the target
 * *(u16*)(p+0x26), and p = *(r30 - 0x7FD0). In the SPU-bound level 41 that
 * loop is most of the main thread's ~40% waiting (12/23 l41 profile), all of it
 * spinning through func_000D8718's pauses and timebase reads; three more loops
 * of the same shape check func_00535288 instead (func_0010B724 is as big in
 * level 52). The hook is on func_000D8718's entry, which eleven spin loops
 * share, and acts only for those four callers (k_progress_sites): it loads the
 * counters' line
 * exclusively and, if the counters are not there yet, waits with WFE until an
 * SPU writes the line (or the event stream ends it, ~100 us). Counters that
 * straddle two 64-byte lines are left to the old spin. RES_PROGRESS_WAIT=0
 * turns it off at run time.
 *
 * res_job_wait does it for the two WWS job-manager waits that spin through
 * the engine's delay function (func_00050EFC, hooked as res_spin_pause;
 * 12/24 l52 profile: 22%, 22% and 5.6% of the main thread's pause calls):
 *   func_00051514: while (!(*(u16*)(obj + 0xC) & 0x100)) delay();
 *   func_00050F80: while (!(*(u16*)(obj + 0x18) & 0x8000)) delay();
 *   func_00052784: while ((*A & 0x40) || (*B & 0x08)) delay();
 * with obj in r31 at the first two, A = *(r29) and B = *(r31) at the third. res_spin_pause calls it first; for those
 * call sites (matched by the return address, and only once the guest word
 * before it is checked to be `bl 0x50EFC`, so the EBOOT, whose delay function
 * is elsewhere, never matches) it loads the word exclusively and waits with
 * WFE if the bit is not set, and res_spin_pause then skips its own sleep.
 * Opt-in in the runtime (RES_JOB_WAIT=1); the Android app sets it by default.
 */

#include <cstdint>
#include <cstdlib>
#include "ppu_recomp.h"   /* ppu_context */

#if defined(__aarch64__) && defined(__linux__)
#include <sys/auxv.h>
#ifndef HWCAP_EVTSTRM
#define HWCAP_EVTSTRM (1 << 2)
#endif

extern "C" uint8_t* vm_base;

static int flag_wait_ok()
{
    static int s_ok = -1;
    int ok = __atomic_load_n(&s_ok, __ATOMIC_RELAXED);
    if (__builtin_expect(ok < 0, 0)) {
        const char* e = getenv("RES_FLAG_WAIT");
        ok = !(e && e[0] == '0') && (getauxval(AT_HWCAP) & HWCAP_EVTSTRM) != 0;
        __atomic_store_n(&s_ok, ok, __ATOMIC_RELAXED);
    }
    return ok;
}

extern "C" void res_flag_wait(ppu_context* ctx)
{
    const uint32_t ea = (uint32_t)ctx->gpr[31];
    if ((ea & 3u) || !vm_base || !flag_wait_ok()) return;
    const uint32_t* p = (const uint32_t*)(vm_base + ea);
    uint32_t raw;
    __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(raw) : "r"(p) : "memory");
    const uint32_t v = __builtin_bswap32(raw);   /* guest memory is big-endian */
    if (v == 3u || v == 4u) __asm__ volatile("clrex" ::: "memory");
    else                    __asm__ volatile("wfe" ::: "memory");
}

static int progress_wait_ok()
{
    static int s_ok = -1;
    int ok = __atomic_load_n(&s_ok, __ATOMIC_RELAXED);
    if (__builtin_expect(ok < 0, 0)) {
        const char* e = getenv("RES_PROGRESS_WAIT");
        ok = !(e && e[0] == '0') && (getauxval(AT_HWCAP) & HWCAP_EVTSTRM) != 0;
        __atomic_store_n(&s_ok, ok, __ATOMIC_RELAXED);
    }
    return ok;
}

static inline uint32_t be32_at(uint32_t ea) { uint32_t v; __builtin_memcpy(&v, vm_base + ea, 4); return __builtin_bswap32(v); }
static inline uint32_t be16_at(uint32_t ea) { uint16_t v; __builtin_memcpy(&v, vm_base + ea, 2); return __builtin_bswap16(v); }

/* The four loops that wait for SPU job progress through func_000D8718, by the
 * return address they call it with (12/23 l41/l52 profiles), the TOC-relative
 * slot r30 + off that holds q, and the predicate they re-check:
 *   0 = func_005351D0: done when min(counters) >= *(u16*)(q + 0x26)
 *   1 = func_00535288: done when min(counters) >= the first free queue slot,
 *       counting up from *(u16*)(obj + 0x10) past the entries whose halfword
 *       at obj + 0x22 + 8*i is non-zero. */
/* libs/spurs/cellSpurs.c: SPURS_POKE=1 makes the SPURS kernels poll now.
 * Called before the LDAXR: its futex syscall would clear the exclusive
 * monitor, and a WFE armed before it would then miss the store it waits for. */
extern "C" void cellSpursPokeKernels(void);

struct progress_site { uint32_t lr; int32_t off; int kind; };
static const progress_site k_progress_sites[] = {
    { 0x00088BD8u, -0x7FD0, 0 },   /* func_00088BAC */
    { 0x0010B778u, -0x7FF4, 1 },   /* func_0010B724 (big in level 52) */
    { 0x000F68B8u, -0x7FFC, 1 },   /* func_000F6860 */
    { 0x000E1B88u, -0x8000, 1 },   /* func_000E1B5C */
};

extern "C" void res_spu_progress_wait(ppu_context* ctx)
{
    const uint32_t lr = (uint32_t)ctx->lr;
    const progress_site* site = nullptr;
    for (const progress_site& s : k_progress_sites) if (s.lr == lr) { site = &s; break; }
    if (!site) return;                                /* the other spin loops on func_000D8718 */
    if (!vm_base || !progress_wait_ok()) return;
    const uint32_t q = be32_at((uint32_t)ctx->gpr[30] + (uint32_t)site->off);
    if (!q || (q & 1u)) return;
    const uint32_t obj = be32_at(q + 4u);
    const uint32_t c0 = obj + 0x12u;                  /* counters: c0 .. c0 + 13 */
    if (!obj || (c0 & 1u) || ((c0 & 63u) + 14u) > 64u) return;
    uint32_t target;
    if (site->kind == 0) {
        target = be16_at(q + 0x26u);
    } else {
        uint32_t idx = be16_at(obj + 0x10u), n = 0;
        while (be16_at(obj + 0x22u + idx * 8u) != 0u) { if (++n > 4096u) return; idx++; }
        target = idx & 0xFFFFu;
    }
    cellSpursPokeKernels();
    uint32_t raw;
    __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(raw) : "r"(vm_base + (c0 & ~3u)) : "memory");
    (void)raw;
    uint32_t mn = 0xFFFFu;
    for (uint32_t i = 0; i < 14u; i += 2u) { const uint32_t c = be16_at(c0 + i); if (c < mn) mn = c; }
    if (mn >= target) __asm__ volatile("clrex" ::: "memory");   /* done: let the guest see it */
    else              __asm__ volatile("wfe" ::: "memory");
}

static int job_wait_ok()
{
    static int s_ok = -1;
    int ok = __atomic_load_n(&s_ok, __ATOMIC_RELAXED);
    if (__builtin_expect(ok < 0, 0)) {
        const char* e = getenv("RES_JOB_WAIT");          /* the Android app defaults it to 1 */
        ok = (e && e[0] == '1') && (getauxval(AT_HWCAP) & HWCAP_EVTSTRM) != 0;
        __atomic_store_n(&s_ok, ok, __ATOMIC_RELAXED);
    }
    return ok;
}

/* Call sites of the delay function in game.self v1.7: return address, offset of
 * the polled big-endian u16 from r31, the bit that ends the wait. off 0 marks
 * func_00052784's wait, `while ((*A & 0x40) || (*B & 0x08)) delay();` with the
 * u32 words A = *(r29) and B = *(r31) (lwz r10,0(r29); lwz r0,0(r10); ...). */
struct job_site { uint32_t lr; uint16_t off; uint16_t bit; };
static const job_site k_job_sites[] = {
    { 0x00051590u, 0x0Cu, 0x0100u },   /* func_00051514 */
    { 0x000515A4u, 0x0Cu, 0x0100u },   /* func_00051514 */
    { 0x00051038u, 0x18u, 0x8000u },   /* func_00050F80 */
    { 0x00052A54u, 0x00u, 0x0000u },   /* func_00052784: two words, see above */
};
static int8_t s_job_site_ok[sizeof(k_job_sites) / sizeof(k_job_sites[0])];   /* 0 unknown, 1 yes, -1 no */

/* 1: handled (the bit is set, or this thread waited in WFE); 0: not one of ours. */
extern "C" int res_job_wait(ppu_context* ctx)
{
    const uint32_t lr = (uint32_t)ctx->lr;
    unsigned i = 0;
    for (; i < sizeof(k_job_sites) / sizeof(k_job_sites[0]); i++) if (k_job_sites[i].lr == lr) break;
    if (i == sizeof(k_job_sites) / sizeof(k_job_sites[0]) || !vm_base) return 0;
    int8_t ok = __atomic_load_n(&s_job_site_ok[i], __ATOMIC_RELAXED);
    if (__builtin_expect(ok == 0, 0)) {
        /* bl 0x50EFC at lr - 4: opcode 18, LK = 1, AA = 0 */
        const uint32_t at = lr - 4u;
        const uint32_t want = 0x48000001u | ((0x00050EFCu - at) & 0x03FFFFFCu);
        ok = (job_wait_ok() && be32_at(at) == want) ? 1 : -1;
        __atomic_store_n(&s_job_site_ok[i], ok, __ATOMIC_RELAXED);
    }
    if (ok < 0) return 0;
    if (k_job_sites[i].off == 0) {
        /* Wait on the line of whichever word still holds the loop: A while its
         * 0x40 is set, else B while its 0x08 is set. Any wake re-polls both. */
        const uint32_t a = be32_at((uint32_t)ctx->gpr[29]);
        const uint32_t b = be32_at((uint32_t)ctx->gpr[31]);
        if (!a || !b || ((a | b) & 3u)) return 0;
        cellSpursPokeKernels();
        uint32_t raw;
        __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(raw) : "r"(vm_base + a) : "memory");
        if (__builtin_bswap32(raw) & 0x40u) { __asm__ volatile("wfe" ::: "memory"); return 1; }
        __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(raw) : "r"(vm_base + b) : "memory");
        if (__builtin_bswap32(raw) & 0x08u) __asm__ volatile("wfe" ::: "memory");
        else                                __asm__ volatile("clrex" ::: "memory");
        return 1;
    }
    const uint32_t ea = (uint32_t)ctx->gpr[31] + k_job_sites[i].off;
    if (ea & 1u) return 0;
    cellSpursPokeKernels();
    uint32_t raw;
    __asm__ volatile("ldaxr %w0, [%1]" : "=&r"(raw) : "r"(vm_base + (ea & ~3u)) : "memory");
    const uint32_t w = __builtin_bswap32(raw);              /* guest memory is big-endian */
    const uint32_t h = (ea & 2u) ? (w & 0xFFFFu) : (w >> 16);
    if (h & k_job_sites[i].bit) __asm__ volatile("clrex" ::: "memory");
    else                        __asm__ volatile("wfe" ::: "memory");
    return 1;
}
#else
extern "C" void res_flag_wait(ppu_context* ctx) { (void)ctx; }
extern "C" void res_spu_progress_wait(ppu_context* ctx) { (void)ctx; }
extern "C" int res_job_wait(ppu_context* ctx) { (void)ctx; return 0; }
#endif
