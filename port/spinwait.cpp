/*
 * The engine's spin delay, made to give its core back.
 *
 * Every executable of the game has one leaf function that is 32 times
 * `or r31,r31,r31` and a blr: the Cell's db8cyc, an 8-cycle pause, so about
 * 256 cycles of nothing (0x5CA40 in the EBOOT, 0x613B4 in the v1.7 EBOOT,
 * 0x50DA8 in game.self 01.00, 0x50EFC in v1.7). The job manager's wait loops
 * call it between two reads of memory an SPU job will write when it is done
 * (func_00051514 in v1.7, the PPU waiting for its WWS jobs). On a PS3 that
 * spin costs the waiting thread only. Lifted, a call is a few host
 * nanoseconds, so the loop holds a Mac core at 100% for as long as the SPUs
 * take, heats the machine and competes with the threads it waits for.
 *
 * res_spin_pause is an insn-patch hook at the delay function's entry
 * (port/patches/<elf>.insn.json). Calls less than RES_SPIN_GAP_NS apart
 * (default 2000) are one wait; once a wait has lasted RES_SPIN_AFTER_US
 * (default 200) each further call first sleeps RES_SPIN_SLEEP_US (default 20;
 * 0 turns the pause off and leaves only the count). Any real work between two
 * calls ends the wait. Most waits are short: in "The Cathedral", uncapped,
 * about 12,000 a second, most under 10 us, on the main thread's critical
 * path. Sleeping in those (after 64 calls, about 1 us) took it from 54 to 31
 * fps; the long ones (1-10 ms, the CPU this is about) are past 200 us.
 *
 * RES_SPIN_STATS=1 logs, every 5 s, how many waits there were, how long they
 * lasted and how much of them was spent asleep.
 */

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#ifdef __ANDROID__
#include <sys/prctl.h>
#endif

struct ppu_context;

extern "C" uint64_t host_monotonic_ns(void);
extern "C" int res_job_wait(ppu_context* ctx);   /* flagwait.cpp: WFE on the WWS job flags */

namespace {

#if defined(__ANDROID__) && defined(__aarch64__)
uint64_t g_cnt_mult = 0;   /* fixed-point (ns << 24) / cntfrq_el0 */
static inline uint64_t spin_now_ns()
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    if (__builtin_expect(g_cnt_mult != 0, 1))
        return (uint64_t)(((__uint128_t)v * g_cnt_mult) >> 24);
    return host_monotonic_ns();
}
#else
static inline uint64_t spin_now_ns() { return host_monotonic_ns(); }
#endif

int      g_sleep_us = -1;
uint64_t g_after;
uint64_t g_jw_max;   /* RES_JOB_WAIT_US: WFE only in the first N us of a wait (0: always) */
uint64_t g_gap;
int      g_stats;
long     g_slack_ns = 1000;   /* PS3_TB_SLACK_NS, shared with sys_timer.c's poll sleep; 0 = leave as is */

struct Stats {
    std::atomic<uint64_t> waits{0}, calls{0}, spin_ns{0}, sleep_ns{0}, slept{0};
    std::atomic<uint64_t> hist[6]{};      /* < 10 us, 100 us, 1 ms, 10 ms, 100 ms, more */
    std::atomic<uint64_t> last_print{0};
};
Stats g_st;

void init()
{
#if defined(__ANDROID__) && defined(__aarch64__)
    uint64_t freq = 0;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    if (freq > 0) g_cnt_mult = (uint64_t)(((__uint128_t)1000000000ull << 24) / freq);
#endif
    const char* e = getenv("RES_SPIN_SLEEP_US"); g_sleep_us = e ? atoi(e) : 20;
    if (g_sleep_us < 0) g_sleep_us = 0;
    e = getenv("RES_SPIN_AFTER_US"); g_after = (e ? (uint64_t)atoll(e) : 200u) * 1000u;
    e = getenv("RES_JOB_WAIT_US"); g_jw_max = (e ? (uint64_t)atoll(e) : 0u) * 1000u;
    e = getenv("RES_SPIN_GAP_NS"); g_gap = e ? (uint64_t)atoll(e) : 2000u;
    e = getenv("RES_SPIN_STATS"); g_stats = e && *e && *e != '0';
    e = getenv("PS3_TB_SLACK_NS"); if (e) g_slack_ns = atol(e);
    if (g_stats)
        fprintf(stderr, "[spin] pause after %llu us of waiting, %d us asleep per call, gap %llu ns\n",
                (unsigned long long)(g_after / 1000u), g_sleep_us, (unsigned long long)g_gap);
}

void end_wait(uint64_t start, uint64_t last)
{
    const uint64_t d = last - start;
    g_st.waits++; g_st.spin_ns += d;
    int b = 0;
    for (uint64_t lim = 10000; b < 5 && d >= lim; lim *= 10) b++;
    g_st.hist[b]++;
}

void maybe_print(uint64_t now)
{
    uint64_t lp = g_st.last_print.load(std::memory_order_relaxed);
    if (lp == 0) { g_st.last_print.compare_exchange_strong(lp, now); return; }
    if (now - lp < 5000000000ull || !g_st.last_print.compare_exchange_strong(lp, now)) return;
    const double secs = (double)(now - lp) / 1e9;
    fprintf(stderr, "[spin] %.0f waits/s, %.0f calls/s, waiting %.1f%% of a core (%.1f%% asleep), "
                    "<10us %llu <100us %llu <1ms %llu <10ms %llu <100ms %llu more %llu\n",
            (double)g_st.waits.exchange(0) / secs, (double)g_st.calls.exchange(0) / secs,
            100.0 * (double)g_st.spin_ns.exchange(0) / 1e9 / secs,
            100.0 * (double)g_st.sleep_ns.exchange(0) / 1e9 / secs,
            (unsigned long long)g_st.hist[0].exchange(0), (unsigned long long)g_st.hist[1].exchange(0),
            (unsigned long long)g_st.hist[2].exchange(0), (unsigned long long)g_st.hist[3].exchange(0),
            (unsigned long long)g_st.hist[4].exchange(0), (unsigned long long)g_st.hist[5].exchange(0));
}

/* Per-wait state, one per guest thread. Not thread_local: in the Android
 * shared library every thread_local access is a tlsdesc_resolver_dynamic
 * call, and this runs ~12,000 times a second on the main thread (5.8% of it
 * in the 12/22 tablet profile was that resolver, called from here). The
 * caller's ppu_context is per guest thread and stable, so it is the key: a
 * thread claims a slot near its hash with a CAS and only it touches the
 * slot afterwards; with no free slot within 16 probes it falls back to the
 * thread_local, same behaviour at the old cost. */
struct SpinState { uint64_t start, last; unsigned streak; int slack_set; };
struct alignas(64) SpinSlot { std::atomic<uintptr_t> key{0}; SpinState st{}; };
SpinSlot g_spin_slots[64];

__attribute__((noinline)) SpinState* spin_state_tls()
{
    static thread_local SpinState t_st;
    return &t_st;
}

inline SpinState* spin_state(const void* ctx)
{
    const uintptr_t k = (uintptr_t)ctx;
    const unsigned h = (unsigned)(((uint64_t)k * 0x9E3779B97F4A7C15ull) >> 58);
    SpinSlot* s = &g_spin_slots[h];
    if (__builtin_expect(s->key.load(std::memory_order_relaxed) == k && k, 1)) return &s->st;
    if (k) {
        for (unsigned i = 0; i < 16; i++) {
            SpinSlot* p = &g_spin_slots[(h + i) & 63u];
            uintptr_t cur = p->key.load(std::memory_order_relaxed);
            if (cur == k) return &p->st;
            if (cur == 0 && p->key.compare_exchange_strong(cur, k, std::memory_order_relaxed)) {
                p->st = SpinState{};
                return &p->st;
            }
        }
    }
    return spin_state_tls();
}

}  // namespace

extern "C" void res_spin_pause(ppu_context* ctx)
{
    if (g_sleep_us < 0) init();
    SpinState* const ss = spin_state(ctx);
    uint64_t& t_start = ss->start;
    uint64_t& t_last = ss->last;
    unsigned& t_streak = ss->streak;

    uint64_t now = spin_now_ns();
    if (t_last && now - t_last < g_gap) {
        ++t_streak;
    } else {
        if (g_stats && t_streak) end_wait(t_start, t_last);
        t_start = now; t_streak = 1;
    }
    if (g_stats) { g_st.calls++; maybe_print(now); }
    /* The WWS job-manager waits: the core idles in WFE until an SPU writes
     * the flag's line (or the ~100 us event stream ends it); no sleep on top.
     * WFE keeps the core, unlike nanosleep: with RES_JOB_WAIT_US=N a wait that
     * has lasted N us goes back to the sleep below, so a long wait hands its
     * core to the SPU threads it waits for while short ones still wake at once. */
    if ((g_jw_max == 0 || now - t_start < g_jw_max) && res_job_wait(ctx)) { t_last = spin_now_ns(); return; }
    if (g_sleep_us > 0 && now - t_start >= g_after) {
#ifdef __ANDROID__
        /* 50 us of default timer slack turned each 20 us sleep into ~70 us.
         * PS3_TB_SLACK_NS (default 1000) sets it, 0 leaves the thread's own. */
        if (!ss->slack_set) {
            ss->slack_set = 1;
            if (g_slack_ns > 0) prctl(PR_SET_TIMERSLACK, (unsigned long)g_slack_ns, 0, 0, 0);
        }
#endif
        struct timespec ts = { 0, (long)g_sleep_us * 1000L };
        nanosleep(&ts, nullptr);
        const uint64_t after = spin_now_ns();
        if (g_stats) { g_st.sleep_ns += after - now; g_st.slept++; }
        now = after;
    }
    t_last = now;
}
