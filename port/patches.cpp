/*
 * Optional game patches: unlocked frame rate and a wider field of view.
 *
 * They are the community patches RPCS3 ships in its patch.yml for this game
 * ("Unlock FPS" and "Extended FOV" for game.self, by Whatcookie, FlexBy,
 * illusion and Score; "60 FPS (menus + multiplayer)" for the EBOOT), carried
 * over to the static recompilation. All are off unless asked for:
 *
 *   RES_UNLOCK_FPS=1   campaign (game.self 01.00 or v1.7): frame limiter off
 *                      and the minimum timestep 1/30 -> 1/240 s. The game then
 *                      flips once per vblank at most: about 60 fps on the
 *                      frame clock's 62.5 Hz (on a PS3 it is half the vblank
 *                      rate, which is why RPCS3 pairs it with 120 Hz; here
 *                      PS3_VBLANK_HZ=120 lets it run past 100 fps).
 *   RES_FOV=<float>    campaign: the field-of-view factor (the game's own is
 *                      1.0; RPCS3's "Extended FOV" is 0.7).
 *   RES_MENU_60FPS=1   EBOOT (front end, multiplayer): one vblank per frame
 *                      instead of two, and its timesteps 1/30 -> 1/60 s.
 *   RES_SPEAKERS=0     both: the game's speaker-count getter reads its global
 *                      again. On by default: the getter answers 6 (the 5.1
 *                      layout the runtime reports). The global starts at 2 and
 *                      the audio-out setup sets it to 6 on another thread, so a
 *                      sound setup that read it first mixed the whole session
 *                      in the 2ch layout. From the Resistance PC port by
 *                      Psyykosis (MIT).
 *   RES_FRAME_CAP_FIX=0  campaign: keep the frame cap a checkpoint reload can
 *                      leave behind (see res_campaign_frame below). On by
 *                      default.
 *
 * A patch is two halves. The data half (timesteps, FOV) is written into guest
 * memory here, after the ELF is loaded and before the guest starts. The code
 * half cannot be: a static recompilation never executes the guest's code
 * words. Those instructions were lifted in both forms instead (ppu_lifter.py
 * --insn-patches with port/patches/<elf>.insn.json), and the lifted
 * code picks one by the g_res_* switches defined below.
 *
 * Every patch set is keyed to the words it expects at and around its
 * addresses; an ELF that does not hold all of them gets nothing.
 */

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <mach/mach_time.h>
#include <time.h>
#include <unistd.h>
#endif

extern "C" {
extern uint8_t* vm_base;
#ifndef _WIN32
extern uint64_t host_monotonic_ns(void);
#endif
#ifdef __ANDROID__
extern void ps3_android_adpf_register_thread(int32_t tid);
extern void ps3_android_adpf_frame(int64_t target_ns, int64_t actual_ns);
extern int64_t ps3_android_adpf_busiest_cpu_ns(void);
#endif
/* Timestamp (ns) of the last ADPF report from res_campaign_frame so
 * present_guest_frame only sends fallback reports during menus/cutscenes. */
volatile uint64_t g_res_campaign_adpf_ns = 0;
/* Read by the lifted code at the patched instructions. */
int g_res_unlock_fps = 0;
int g_res_menu_60fps = 0;
int g_res_speakers = 1;
/* The vblank rate this process's patches want (0 = the frame clock's own
 * default); PS3_VBLANK_HZ still wins. */
double g_res_vblank_hz = 0.0;
}

namespace {

struct Word { uint32_t addr, value; };

struct PatchSet {
    const char* name;
    const Word* sig;        /* all must match, or the set is not applied */
    size_t      nsig;
    uint32_t    min_dt;     /* minimum timestep (1/30 s), 0 = none */
    uint32_t    fov;        /* field-of-view factor (1.0), 0 = none */
    uint32_t    pace;       /* the word holding the frame-pacing block's address */
};

/* game.self v1.7 (RPCS3 PPU-a08a187d78dd68ebc15b4c6c34335ea55d8dc0f7) */
const Word kGameV17[] = {
    {0x001E6F64, 0x7FBFE840}, {0x001E6F68, 0x419DFFDC}, {0x001E6F6C, 0x4BE989BD},
    {0x00688F00, 0x3D088889}, {0x00688F08, 0x102CB2D4},
    {0x006C6C38, 0x3EDBB51E}, {0x006C6C3C, 0x3F800000},
};
/* game.self 01.00 (RPCS3 PPU-0cc2ddc637def2fe22b5e89563f773e4c0cae024) */
const Word kGame100[] = {
    {0x001E5DAC, 0x7FBFE840}, {0x001E5DB0, 0x419DFFDC}, {0x001E5DB4, 0x4BE999ED},
    {0x00678ED0, 0x3D088889}, {0x00678ED8, 0x102CBED4},
    {0x006B638C, 0xBEDBB51E}, {0x006B6390, 0x3F800000},
};
const PatchSet kCampaign[] = {
    {"game.self v1.7",  kGameV17, sizeof kGameV17 / sizeof *kGameV17, 0x00688F00, 0x006C6C3C, 0x00688C88},
    {"game.self 01.00", kGame100, sizeof kGame100 / sizeof *kGame100, 0x00678ED0, 0x006B6390, 0x00678C58},
};

/* EBOOT.BIN, disc 01.00 (RPCS3 PPU-cb404d48...) */
const Word kEboot[] = {
    {0x0003F264, 0x2F800002}, {0x0003F268, 0x419EF3DC},
    {0x0003F274, 0x38600002}, {0x0003F278, 0x48060EFD},
    {0x0008D680, 0x38600002}, {0x0008D684, 0x48012AF1},
    {0x0073A3D8, 0x3D088889}, {0x0073A3E0, 0x10347CD4},
    {0x00732F00, 0x101B990E}, {0x00732F04, 0x3D088889},
};
const uint32_t kEbootDt[] = {0x0073A3D8, 0x00732F04};

uint32_t rd32(uint32_t a)
{
    const uint8_t* p = vm_base + a;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void wr32(uint32_t a, uint32_t v)
{
    uint8_t* p = vm_base + a;
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

void wrf32(uint32_t a, float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    wr32(a, v);
}

bool matches(const Word* w, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (rd32(w[i].addr) != w[i].value) return false;
    return true;
}

bool env_on(const char* name)
{
    const char* e = getenv(name);
    return e && *e && strcmp(e, "0") != 0;
}

}  // namespace

/* The campaign's frame-time target: the float at +4 of the frame-pacing block
 * (0x10331FC0 in v1.7, 0x10330B40 in 01.00). The main loop's frame limiter
 * (func_001E6EC4 in v1.7) waits until 0.9 x target has passed since the last
 * frame. The game sets it to 1/30 s while it loads and at a checkpoint, and to
 * 0 (no wait) when play starts and when the player respawns -- but the respawn
 * path (func_002AD4DC) clears it in one of its states only. After the other
 * kinds of checkpoint reload it stayed at 1/30, and the game ran at a flat 33
 * fps (30.3 ms frames) until the next level loaded, from 50-60 before. A PS3,
 * held to 30 by vsync, never showed it. */
static uint32_t s_frame_target;

/* Called from the player's look code every frame the player has control
 * (mouselook.cpp's res_mouselook_pre): a 1/30 target left there is cleared,
 * as the game itself does when play starts. Also paces gameplay cleanly to
 * RES_FPS_CAP (e.g. 30 Hz) without halving to 20 FPS on 60 Hz vblank ticks,
 * and reports active frame work duration to Android ADPF. */
extern "C" void res_campaign_frame(void)
{
    const uint32_t a = s_frame_target;
    if (a && rd32(a) == 0x3D088889u) {   /* 1/30 */
        wr32(a, 0);
        static int n;
        if (n++ < 4)
            fprintf(stderr, "[patch] frame cap: a 1/30 s frame target left by a load or a checkpoint was cleared "
                            "(RES_FRAME_CAP_FIX=0 keeps it)\n");
    }

#if defined(__linux__) || defined(__APPLE__)
    static int s_init = 0;
    static uint64_t s_period_ns = 0;
    static uint64_t s_next_due_ns = 0;
    static uint64_t s_last_wake_ns = 0;
#ifdef __APPLE__
    static mach_timebase_info_data_t s_tb = { 0, 0 };
#endif
    if (!s_init) {
        s_init = 1;
#ifdef __linux__
        /* RES_TIMERSLACK_NS (default 1000): this thread's timer slack, for
         * the pacer's sleeps. inFAMOUS 1 runs 50000 (50 us): wakeups batch
         * with others, fewer early wakes for the cores (a heat A/B). */
        {
            const char* ts = getenv("RES_TIMERSLACK_NS");
            const long v = ts && *ts ? atol(ts) : 1000L;
            prctl(PR_SET_TIMERSLACK, (unsigned long)(v >= 1 && v <= 1000000 ? v : 1000L), 0, 0, 0);
        }
#endif
#ifdef __APPLE__
        mach_timebase_info(&s_tb);
#endif
#ifdef __ANDROID__
        ps3_android_adpf_register_thread((int32_t)syscall(SYS_gettid));
#endif
        const char* e = getenv("RES_FPS_CAP");
        double hz = 0.0;
        if (e && *e) {
            hz = atof(e);
        }
#ifdef __APPLE__
        else if (g_res_unlock_fps) {
            /* With 60 fps unlocked and VSync on (default), pace gameplay cleanly
             * to 60.0 Hz while vblank ticks at 120 Hz. Without a pacer, the
             * campaign ran uncapped at 50-95 fps into a 60 Hz CAMetalLayer and
             * dropped 20-35% of frames irregularly, making 60 fps feel choppy.
             * Set RES_FPS_CAP=0 (or PS3_VSYNC=0) for uncapped. */
            const char* vs = getenv("PS3_VSYNC");
            const bool vsync_off = vs && vs[0] == '0' && vs[1] == '\0';
            if (!vsync_off) hz = 60.0;
        }
#endif
        if (hz >= 10.0 && hz <= 240.0) {
            s_period_ns = (uint64_t)(1e9 / hz + 0.5);
            fprintf(stderr, "[patch] frame pacer %.2f Hz (%llu us%s)\n",
                    hz, (unsigned long long)(s_period_ns / 1000),
                    (e && *e) ? ", RES_FPS_CAP" : ", 60 fps vsync");
        }
    }

    const uint64_t now = host_monotonic_ns();
#ifdef __ANDROID__
    if (s_last_wake_ns && now > s_last_wake_ns) {
        const uint64_t work_ns = now - s_last_wake_ns;
        if (work_ns < 250000000ULL) {
            /* Ask ADPF for ~85% of the frame budget so Android 16 keeps CPU
             * clocks high enough to never miss the 30 FPS deadline.
             * RES_ADPF_TARGET_PCT (50..150, default 85): the work is wall time
             * including waits, so below 30 fps every frame reads as late and
             * the session keeps raising clocks; 100 asks only for the frame
             * itself (a heat A/B, no graphics change). */
            static int s_pct = -1;
            if (s_pct < 0) {
                const char* p = getenv("RES_ADPF_TARGET_PCT");
                const int v = p && *p ? atoi(p) : 85;
                s_pct = v >= 50 && v <= 150 ? v : 85;
            }
            const int64_t target = s_period_ns ? (int64_t)(s_period_ns * (uint64_t)s_pct / 100) : 16666667LL;
            /* RES_ADPF_ACTUAL=cpu: report the busiest session thread's CPU
             * time since the last frame instead (inFAMOUS 1: steadier fps,
             * the prime core settling lower). =hybrid (Demon's Souls): the
             * wall time when the frame ran >5% past its period, since one
             * thread's CPU time undershoots a frame made of a chain of
             * threads; otherwise that CPU time x1.25. Default: wall time. */
            static int s_cpu = -1;
            if (s_cpu < 0) {
                const char* m = getenv("RES_ADPF_ACTUAL");
                s_cpu = !m ? 0 : strcmp(m, "cpu") == 0 ? 1 : strcmp(m, "hybrid") == 0 ? 2 : 0;
                if (s_cpu == 1) fprintf(stderr, "[adpf] actual = CPU time of the busiest session thread\n");
                if (s_cpu == 2) fprintf(stderr, "[adpf] actual = wall time if >5%% late, else busiest thread CPU x1.25\n");
            }
            int64_t actual = (int64_t)work_ns;
            if (s_cpu) {
                const int64_t c = ps3_android_adpf_busiest_cpu_ns();   /* called every frame: it keeps the deltas */
                const uint64_t period = s_period_ns ? s_period_ns : 33333333ULL;
                if (s_cpu == 1) { if (c > 0) actual = c; }
                else if (c > 0 && work_ns * 100 <= period * 105) actual = c + c / 4;
            }
            ps3_android_adpf_frame(target, actual);
            __atomic_store_n(&g_res_campaign_adpf_ns, now, __ATOMIC_RELEASE);
        }
    }
#endif

    if (s_period_ns) {
        if (!s_next_due_ns || now > s_next_due_ns + 250000000ULL) {
            s_next_due_ns = now + s_period_ns;
            s_last_wake_ns = now;
            return;
        }
        uint64_t t = now;
        while (t < s_next_due_ns) {
            const uint64_t rem = s_next_due_ns - t;
            if (rem > 150000ULL) {
                uint64_t slp = rem - 100000ULL;
                if (slp > 10000000ULL) slp = 10000000ULL;
#ifdef __APPLE__
                const uint64_t ticks = (slp / s_tb.numer) * s_tb.denom +
                                       (slp % s_tb.numer) * s_tb.denom / s_tb.numer;
                mach_wait_until(mach_absolute_time() + ticks);
#else
                struct timespec ts = { 0, (long)slp };
                nanosleep(&ts, nullptr);
#endif
            } else {
#if defined(__aarch64__)
                __asm__ __volatile__("yield" ::: "memory");
#endif
            }
            t = host_monotonic_ns();
        }
        if (t > s_next_due_ns + s_period_ns) {
            /* Slow frame: start next frame immediately without burst catch-up. */
            s_next_due_ns = t + s_period_ns;
        } else {
            s_next_due_ns += s_period_ns;
        }
        s_last_wake_ns = t;
    } else {
        s_last_wake_ns = now;
    }
#endif
}

/* Apply what the environment asks for to the ELF just loaded. */
extern "C" void res_apply_patches(void)
{
    const bool unlock = env_on("RES_UNLOCK_FPS");
    const char* fov_s = getenv("RES_FOV");
    const bool menu60 = env_on("RES_MENU_60FPS");
    if (const char* e = getenv("RES_SPEAKERS"); e && strcmp(e, "0") == 0) {
        g_res_speakers = 0;
        fprintf(stderr, "[patch] RES_SPEAKERS=0: the speaker-count getter reads its global\n");
    }
    if (!vm_base) return;
    if (const char* e = getenv("RES_FRAME_CAP_FIX"); !(e && strcmp(e, "0") == 0)) {
        for (const PatchSet& ps : kCampaign) {
            if (!matches(ps.sig, ps.nsig)) continue;
            const uint32_t block = rd32(ps.pace);
            if (block >= 0x10000000u && block < 0x20000000u) s_frame_target = block + 4;
            break;
        }
    }
    if (!unlock && !(fov_s && *fov_s) && !menu60) return;

    for (const PatchSet& ps : kCampaign) {
        if (!matches(ps.sig, ps.nsig)) continue;
        if (unlock) {
            g_res_unlock_fps = 1;
            wrf32(ps.min_dt, 1.0f / 240.0f);
            fprintf(stderr, "[patch] %s: unlock fps (frame limiter off, min timestep 1/240)\n",
                    ps.name);
            /* Uncapped, the campaign flips on every vblank tick it makes. On
             * 16 ms ticks a 17 ms frame waits for the tick after next (32 ms),
             * which held it to ~50. On 120 Hz ticks it measured 75 fps on a
             * loaded machine, game speed unchanged (the patch moves the game
             * to real time steps). Capping flips at 60 (PS3_FLIP_MAX_HZ=60)
             * measured lower, 50: the game waits for the previous flip before
             * its next frame, so a held flip adds to the frame time. Read by
             * the frame clock after this; set PS3_VBLANK_HZ to override. Not
             * an environment variable: an exitspawn back to the menus would
             * inherit it, and the EBOOT's fixed 1/60 timesteps would then run
             * at double speed on 120 Hz ticks. */
            g_res_vblank_hz = 120.0;
        }
        if (fov_s && *fov_s) {
            const float f = (float)atof(fov_s);
            if (f > 0.1f && f < 4.0f) {
                wrf32(ps.fov, f);
                fprintf(stderr, "[patch] %s: fov factor %.3f (game default 1.0)\n", ps.name, f);
            } else {
                fprintf(stderr, "[patch] RES_FOV=%s ignored (0.1 .. 4)\n", fov_s);
            }
        }
        return;
    }

    /* The front end: the campaign switches are for the game.self it spawns
     * (which inherits this environment), so only RES_MENU_60FPS applies. */
    if (matches(kEboot, sizeof kEboot / sizeof *kEboot)) {
        if (menu60) {
            g_res_menu_60fps = 1;
            for (uint32_t a : kEbootDt) wrf32(a, 1.0f / 60.0f);
            fprintf(stderr, "[patch] EBOOT: 60 fps menus (one vblank per frame, timestep 1/60)\n");
        }
        return;
    }

    fprintf(stderr, "[patch] RES_UNLOCK_FPS/RES_FOV/RES_MENU_60FPS: no patch set matches "
                    "this ELF; nothing applied\n");
}
