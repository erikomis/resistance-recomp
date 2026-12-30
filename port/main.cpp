/*
 * ps3recomp game project -- entry point template.
 *
 * This is the runner. It boots a lifted title through the toolkit's PPU
 * scaffold: allocate the flat guest VM, load the PPU ELF named on the command
 * line, register the lifted function table and the HLE NID handlers, start a
 * frame clock, and dispatch the entry OPD.
 *
 * The scaffold does the work; nothing below reimplements it. ppu_load_elf,
 * ppu_recomp_register, ppu_hle_init, ppu_sysprx_register, ppu_fs_register,
 * lv2_init_syscalls and ppu_run all come from the toolkit, compiled into this
 * project from PS3RECOMP_DIR (see CMakeLists.txt). What is left here is the
 * part a port owns: which backend to present through, how the frame clock is
 * paced, and whatever diagnostics the title turns out to need.
 *
 * runtime/ppu/tests/boot_main.cpp in the toolkit is the same boot in its
 * fully-instrumented form -- crash filter, hang watchdog, guest-PC sampling
 * profiler. Read it when a boot goes wrong; copy from it what the title
 * needs. It is deliberately not what a fresh project starts with.
 *
 * The one part that IS duplicated from it is the frame clock below, because a
 * port is expected to change its pacing and a shared one would be the wrong
 * shape for that. It was copied faithfully, comments and all. If a pacing bug
 * is fixed in one of the two, look at the other.
 *
 * This builds on Windows, macOS and Linux. CI builds and runs it against the
 * boot smoke title on the last two, and compile-checks it against clang-cl on
 * the first (tools/check_ppu_scaffold.py).
 */

/* The lifter's generated header, which declares ppu_context and the function
 * table. It comes first: everything below is written against that struct. */
#include "ppu_recomp.h"

/* The Win32 names -- Sleep, GetTickCount64, CreateThread, InterlockedIncrement,
 * VirtualAlloc, the scalar typedefs -- from one place. On Windows this is a
 * passthrough to <windows.h>; off Windows the toolkit's shim supplies the same
 * names over pthreads and mmap, so the call sites below are written once. */
#include "win32_compat.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>   /* the main thread's run loop */
#include <pthread.h>
#elif defined(__ANDROID__)
#include <pthread.h>
#endif

#ifndef _WIN32
#include <sys/mman.h>   /* mmap: the guest arena, see alloc_guest_vm */
#endif

#ifdef _WIN32
/* timeBeginPeriod: <windows.h> arrives with WIN32_LEAN_AND_MEAN set, which
 * excludes the multimedia timer API, so it is asked for by name -- and after
 * windows.h, since timeapi.h uses UINT. No shim exists off Windows because
 * there is nothing to shim: the 15.6 ms default timer granularity this works
 * around is a Windows problem. */
#include <timeapi.h>
#endif

/* ---------------------------------------------------------------------------
 * What the scaffold gives this file
 * -----------------------------------------------------------------------*/
extern "C" {
uint32_t ppu_load_elf(const char* path);      /* ELF -> guest RAM, returns entry OPD */
void     ppu_recomp_register(void);           /* generated: lifted table -> address map */
void     ppu_hle_init(void);                  /* firmware import NID -> HLE handler */
void     ppu_sysprx_register(void);           /* boot-critical CRT (sys_initialize_tls, ...) */
void     ppu_fs_register(void);               /* cellFs over the real game directory */
void     lv2_init_syscalls(void);             /* the lv2 syscall table */
int      ppu_run(uint32_t entry_opd, uint32_t stack_top);
void     cellGame_init_from_paramsfo(const char* sfo_path);

/* This project's own: load whatever real system PRX modules the title needs
 * into guest RAM and register their exports. stubs.cpp has the empty version
 * a game with no lifted PRX wants. */
void     ps3_load_prx_modules(void);

extern const char* ppu_vfs_root;              /* host dir the PS3 mount points map into */

/* sys_ppu_thread.c: the main thread's stack for get_stack_information. */
extern uint32_t g_ppu_main_stack_addr;
extern uint32_t g_ppu_main_stack_size;

/* The status the guest handed to sys_process_exit. A title that exits that way
 * never returns through ppu_run, so this is only read on the path where the
 * entry function unwound instead. */
extern int     g_sys_process_exit_called;
extern int32_t g_sys_process_exit_code;

/* Host-provided symbols the runtime and the HLE libraries link against. */
uint8_t* vm_base = nullptr;
extern uint32_t ppu_vm_size;                  /* ppu_loader.cpp: the OOB guard */

/* Guest-callback dispatch. g_ps3_guest_caller is the hook the HLE runtime
 * calls back into recompiled code through -- cellSysutil events and the GCM
 * vblank/flip handlers. ppu_guest_call does the OPD -> dispatch. */
typedef void (*ps3_guest_caller_fn)(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                                    uint64_t, uint64_t, uint64_t, uint64_t);
extern ps3_guest_caller_fn g_ps3_guest_caller;
uint64_t ppu_guest_call(uint32_t, uint64_t, uint64_t, uint64_t, uint64_t,
                        uint64_t, uint64_t, uint64_t, uint64_t);

/* The GCM half of the frame clock. */
void     cellGcmTickVBlank(void);
void     cellGcmTickFlip(void);
int      cellGcm_take_flip_pending(void);
void     cellGcm_rsx_process_fifo(void);      /* drain get -> put */
/* The toolkit's doorbell (libs/video/gcm_doorbell.h, PS3_GCM_DOORBELL=1, from
 * the inFAMOUS 2 port): the frame-clock loop's wait between passes. Weak, so
 * the loop sleeps as before when it is absent. */
#ifndef _WIN32
uint64_t host_monotonic_ns(void);
__attribute__((weak)) void cellGcm_frameclock_wait(unsigned poll_us, unsigned until_tick_us);
#endif
unsigned cellGcm_flip_request_count(void);
#ifdef __APPLE__
void* objc_autoreleasePoolPush(void);
void  objc_autoreleasePoolPop(void* pool);
#endif
}

/* ---------------------------------------------------------------------------
 * RSX present backend
 * -----------------------------------------------------------------------*/
/* D3D12 on Windows, Metal on Apple, and the null backend's headless software
 * path anywhere else -- the same selection runtime/host/host_posix.c and the
 * toolkit's boot harness make. All three expose the same three entry points,
 * so the frame clock below is backend-agnostic. */
#if defined(__ANDROID__) && defined(PS3RECOMP_RSX_VULKAN)
/* Android: the Vulkan backend (from the PES 2013 port, Adreno-tested) over the
 * same register-file draw engine the Metal backend runs. */
extern "C" int  rsx_vulkan_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_vulkan_backend_present(void);
extern "C" int  rsx_vulkan_backend_pump_messages(void);
#  define rsx_backend_init    rsx_vulkan_backend_init
#  define rsx_backend_present rsx_vulkan_backend_present
#  define rsx_backend_pump    rsx_vulkan_backend_pump_messages
#  define RSX_BACKEND_NAME    "Vulkan"
#elif defined(_WIN32)
extern "C" int  rsx_d3d12_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_d3d12_backend_present(void);
extern "C" int  rsx_d3d12_backend_pump_messages(void);
#  define rsx_backend_init    rsx_d3d12_backend_init
#  define rsx_backend_present rsx_d3d12_backend_present
#  define rsx_backend_pump    rsx_d3d12_backend_pump_messages
#  define RSX_BACKEND_NAME    "D3D12"
#elif defined(__APPLE__)
extern "C" int  rsx_metal_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_metal_backend_present(void);
extern "C" int  rsx_metal_backend_pump_messages(void);
#  define rsx_backend_init    rsx_metal_backend_init
#  define rsx_backend_present rsx_metal_backend_present
#  define rsx_backend_pump    rsx_metal_backend_pump_messages
#  define RSX_BACKEND_NAME    "Metal"
#else
extern "C" int  rsx_null_backend_init(uint32_t w, uint32_t h, const char* title);
extern "C" void rsx_null_backend_present(void);
extern "C" int  rsx_null_backend_pump_messages(void);
#  define rsx_backend_init    rsx_null_backend_init
#  define rsx_backend_present rsx_null_backend_present
#  define rsx_backend_pump    rsx_null_backend_pump_messages
#  define RSX_BACKEND_NAME    "null (headless software)"
#endif

/* ---------------------------------------------------------------------------
 * Configuration
 * -----------------------------------------------------------------------*/
/* The flat VM must span every region the PS3 memory map uses, not just the
 * game image: sys_ppu_thread_create puts thread stacks at 0xD0000000, so a
 * smaller arena makes every spawned thread's stack access out of bounds. */
#define VM_SIZE       0x100010000ull   /* the full 32-bit guest space + a 64K guard */
#define STACK_TOP     0x0FF00000u      /* main-thread stack, below the 0x10000000 segment */
#define MAIN_STACK_SIZE 0x00100000u    /* what the main thread is told it has */
#define WINDOW_WIDTH  1280
#define WINDOW_HEIGHT 720
static int g_rsx_ready = 0;

/* patches.cpp: the optional game patches (RES_UNLOCK_FPS, RES_FOV,
 * RES_MENU_60FPS), applied to the loaded ELF before the guest starts. */
extern "C" void res_apply_patches(void);
extern "C" double g_res_vblank_hz;   /* patches.cpp: the unlock-fps patch's vblank rate */
#ifdef __linux__
#include <sys/prctl.h>
#include <sys/syscall.h>
#endif
#ifdef __ANDROID__
extern "C" uint64_t host_monotonic_ns(void);
extern "C" void res_android_set_turbo(int enable);
extern "C" void ps3_android_adpf_register_thread(int32_t tid);
extern "C" void ps3_android_adpf_frame(int64_t target_ns, int64_t actual_ns);
extern "C" void ps3_android_adpf_shutdown(void);
extern "C" volatile uint64_t g_res_campaign_adpf_ns;
#endif

/* ---------------------------------------------------------------------------
 * Frame clock
 * -----------------------------------------------------------------------*/
/* On real hardware the RSX raises a vblank interrupt about 60 times a second
 * and that is what drives the game's frame loop. With no RSX it is synthesized
 * here: a host thread calls cellGcmTickVBlank/TickFlip, which invoke the
 * handlers the guest registered, and drains the GCM FIFO. Without this the
 * title initialises, registers its handlers and then waits forever.
 *
 * The ticks are driven off real elapsed time rather than off how long present()
 * took. A hidden or occluded window makes present block hard, and pacing the
 * ticks behind it paces the whole game behind it. */
static volatile LONG g_frames_presented = 0;

/* Frames handed to the backend at a guest FLIP boundary -- one per frame the
 * guest actually finished. The presents made before the guest's first flip, so
 * a fresh window is not left blank through a long boot, carry no guest frame
 * and are deliberately not counted. */
extern "C" unsigned ppu_boot_frames_presented(void)
{
    return (unsigned)g_frames_presented;
}

/* The window is closed and the process is ending (PS3_CLEAN_EXIT): the frame
 * clock keeps draining the FIFO and taking flips, but nothing is presented. */
static bool win_gone = false;

static void present_guest_frame(void)
{
    if (!win_gone) rsx_backend_present();
    /* This thread increments and guest threads read, so interlocked rather
     * than a volatile ++, which on arm64 is neither atomic nor a fence. */
    InterlockedIncrement(&g_frames_presented);
#ifdef __ANDROID__
    static uint64_t s_prev_pres_ns = 0;
    const uint64_t now = host_monotonic_ns();
    const uint64_t camp = __atomic_load_n(&g_res_campaign_adpf_ns, __ATOMIC_ACQUIRE);
    /* During active gameplay, res_campaign_frame reports true work duration
     * (excluding the 30 FPS cap sleep). In menus/cutscenes/briefings, report
     * inter-present duration here so ADPF stays active. */
    if (s_prev_pres_ns && now > s_prev_pres_ns && (!camp || now - camp > 250000000ULL)) {
        const uint64_t dt = now - s_prev_pres_ns;
        if (dt < 250000000ULL) ps3_android_adpf_frame(28000000LL, (int64_t)dt);
    }
    s_prev_pres_ns = now;
#endif
}

/* ---------------------------------------------------------------------------
 * Quitting: window closed, SIGTERM, SIGINT, SIGHUP
 * -----------------------------------------------------------------------*/
/* The launcher (tools/host_window) closes its window by setting `closed` in
 * the control page and sending SIGTERM, and kills the game 3 s later if it is
 * still there; the launcher app's Stop sends SIGTERM too. It always came to
 * the kill: SDL (cellPad's game-controller init, cellAudio's audio init)
 * installs its own SIGINT/SIGTERM handlers whenever they are at SIG_DFL, and
 * those only post an SDL_QUIT event that nothing here reads, so the signal did
 * nothing. Closing the window only stopped the frame clock's FIFO drain, so
 * the guest spun on its RSX fence until the kill, the process outlived its
 * window, and the stdout buffer (the [cellFs]/[cellSaveData]/... lines) was
 * lost.
 *
 * PS3_CLEAN_EXIT (default 1; =0 restores the old behaviour): the handlers are
 * installed here first (and SDL is told to keep out), and a close, from the
 * window or from a signal, ends the process at once: wait for a save in
 * progress (cellSaveData, at most 2 s), flush the logs, _exit(0). exit() would
 * run the C++ static destructors and the Metal and SDL teardown under guest
 * threads that are still running. From the Resistance 2 port.
 *
 * The in-game menu's "Quit game" (libs/video/ps3_overlay.mm) comes here too,
 * through ps3_host_quit. The wait is the quit gate (include/ps3emu/
 * quit_gate.h): from the moment the quit starts no save and no write to
 * /dev_hdd0 (quick.sav, the profile) begins, and the ones under way finish
 * -- at most 2 s for a close or a signal (the launcher kills the game 3 s
 * after its SIGTERM), 30 s from the menu, where nothing is waiting to kill
 * the game. The exit status is 0 either way. */
#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <time.h>
#include "ps3emu/quit_gate.h"
extern "C" int cellSaveData_busy(void);
static int g_clean_exit = -1;            /* resolved in quit_install() */
static int g_quit_pipe[2] = { -1, -1 };
static volatile int g_quit_started = 0;

static bool clean_exit_on(void)
{
    if (g_clean_exit < 0) {
        const char* e = getenv("PS3_CLEAN_EXIT");
        g_clean_exit = e && *e ? (e[0] != '0') : 1;
    }
    return g_clean_exit != 0;
}

/* Runs once, on the quit thread. Never returns. */
static void quit_now(const char* why, int wait_ms)
{
    fprintf(stderr, "[boot] quit (%s)\n", why);
    const int left = ps3_quit_gate_wait(wait_ms);
    if (left || cellSaveData_busy())
        fprintf(stderr, "[boot] quit: a save or write was still open after %d ms\n", wait_ms);
#ifdef __ANDROID__
    res_android_set_turbo(0);
    ps3_android_adpf_shutdown();
#endif
    fflush(stdout);
    fflush(stderr);
    _exit(0);
}

static void* quit_thread(void*)
{
    for (;;) {
        unsigned char c = 0;
        const ssize_t n = read(g_quit_pipe[0], &c, 1);
        if (n == 1) {
            const char* why = c == SIGTERM ? "SIGTERM" : c == SIGINT ? "SIGINT"
                            : c == SIGHUP ? "SIGHUP" : c == 'm' ? "in-game menu" : "window closed";
            quit_now(why, c == 'm' ? 30000 : 2000);
        }
        if (n == 0) return nullptr;
    }
}

static void quit_signal(int sig)
{
    const unsigned char c = (unsigned char)sig;
    const ssize_t r = write(g_quit_pipe[1], &c, 1);   /* async-signal-safe */
    (void)r;
}

/* From the frame clock: the window is gone. */
static void quit_request_window_closed(void)
{
    if (g_quit_started) return;
    g_quit_started = 1;
    const unsigned char c = 0;
    const ssize_t r = write(g_quit_pipe[1], &c, 1);
    (void)r;
}

/* The in-game menu's "Quit game" (ps3_overlay.mm): the same clean exit. With
 * PS3_CLEAN_EXIT=0 there is no quit thread; this thread then waits at the
 * gate and exits itself. */
extern "C" void ps3_host_quit(const char* why)
{
    if (clean_exit_on() && g_quit_pipe[1] >= 0) {
        if (g_quit_started) return;
        g_quit_started = 1;
        const unsigned char c = 'm';
        if (write(g_quit_pipe[1], &c, 1) == 1) return;
    }
    /* Not on the caller's thread (the presenting one): the game goes on
     * while a save finishes. */
    pthread_t th;
    if (pthread_create(&th, nullptr, [](void*) -> void* { quit_now("in-game menu", 30000); return nullptr; },
                       nullptr) == 0) {
        pthread_detach(th);
        return;
    }
    quit_now(why ? why : "in-game menu", 30000);
}

/* Before anything initialises SDL. The pipe is close-on-exec: the EBOOT's
 * exitspawn execs game.self, which installs its own. */
static void quit_install(void)
{
    if (!clean_exit_on()) return;
    if (pipe(g_quit_pipe) != 0) { g_clean_exit = 0; return; }
    fcntl(g_quit_pipe[0], F_SETFD, FD_CLOEXEC);
    fcntl(g_quit_pipe[1], F_SETFD, FD_CLOEXEC);
    setenv("SDL_NO_SIGNAL_HANDLERS", "1", 0);
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, quit_thread, nullptr) != 0) {
        pthread_attr_destroy(&attr);
        g_clean_exit = 0;
        return;
    }
    pthread_attr_destroy(&attr);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = quit_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
}
/* The hang report (RES_HANG_SECS=<s>, 30 by default, 0 turns it off). Once
 * the game has flipped a frame, a thread checks the flip count every second;
 * when it has not moved for <s> seconds the game is reported as stuck, once
 * per stall (and at most three times a run): every guest thread's last
 * direct call site, the threads inside an HLE call, then a 3-second host
 * `sample` of the whole process (SPU threads included), all on stderr, so it
 * lands in the launcher's log and in a Debug mode report. Nothing is
 * stopped: a long load that ends on its own only leaves a report behind.
 * Loading screens and movies flip, so 30 s without a frame is not normal. */
#include <spawn.h>
#include <limits.h>
#include <sys/wait.h>
extern "C" unsigned cellGcm_flip_request_count(void);
extern "C" void ppu_report_guest_lrs(void);
extern "C" const char* g_hle_inflight[64];
extern "C" void spu_coh_report(void);
extern char** environ;

static void hang_report(unsigned secs, unsigned flips)
{
    fprintf(stderr, "[hang] no new frame for %u s (flip %u); guest threads, by the last direct call:\n",
            secs, flips);
    ppu_report_guest_lrs();
    int any = 0;
    for (int t = 0; t < 64; t++) {
        const char* n = g_hle_inflight[t];
        if (!n) continue;
        fprintf(stderr, "[hang]   guest-tid %-3d inside %s\n", t, n);
        any = 1;
    }
    if (!any) fprintf(stderr, "[hang]   no guest thread is inside an HLE call\n");
    fprintf(stderr, "[hang] SPU contexts (where each one is and what it waits for):\n");
    spu_coh_report();
    /* The sample goes into a private directory (mode 0700, mkdtemp) in this
     * user's own temporary folder, never at a fixed name in the shared /tmp,
     * where another account could plant a symlink for sample to write through. */
    char pid[16], dir[PATH_MAX], out[PATH_MAX + 16];
    snprintf(pid, sizeof pid, "%d", (int)getpid());
    char base[PATH_MAX] = "";
#ifdef __APPLE__
    const size_t tl = confstr(_CS_DARWIN_USER_TEMP_DIR, base, sizeof base);
    if (tl == 0 || tl > sizeof base) base[0] = 0;
#else
    { const char* t = getenv("TMPDIR"); snprintf(base, sizeof base, "%s/", t && *t ? t : "/tmp"); }
#endif
    /* mkdtemp makes the folder itself, 0700 and new, so even a shared base is safe. */
    if (!base[0] || snprintf(dir, sizeof dir, "%sres-hang-XXXXXX", base) >= (int)sizeof dir ||
        !mkdtemp(dir)) {
        fprintf(stderr, "[hang] could not make a temporary folder: host sample skipped\n");
        fflush(stderr);
        return;
    }
    snprintf(out, sizeof out, "%s/sample.txt", dir);
    char* argv[] = { (char*)"/usr/bin/sample", pid, (char*)"3", (char*)"-mayDie",
                     (char*)"-file", out, nullptr };
    pid_t child;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    const int rc = posix_spawn(&child, argv[0], &fa, nullptr, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    int st = 0;
    if (rc != 0 || waitpid(child, &st, 0) < 0) {
        fprintf(stderr, "[hang] could not run /usr/bin/sample (%d)\n", rc);
        fflush(stderr);
        rmdir(dir);
        return;
    }
    const int fd = open(out, O_RDONLY | O_NOFOLLOW);
    FILE* f = fd >= 0 ? fdopen(fd, "r") : nullptr;
    if (!f) {
        if (fd >= 0) close(fd);
        fprintf(stderr, "[hang] sample wrote nothing\n");
    } else {
        fprintf(stderr, "[hang] ---- host sample (every thread, 3 s) ----\n");
        char line[1024];
        while (fgets(line, sizeof line, f)) fputs(line, stderr);
        fclose(f);
        fprintf(stderr, "[hang] ---- end of the host sample ----\n");
    }
    fflush(stderr);
    unlink(out);
    rmdir(dir);
}

static void* hang_thread(void* arg)
{
    const unsigned limit = (unsigned)(uintptr_t)arg;
    unsigned last = cellGcm_flip_request_count(), still = 0, reports = 0;
    int reported = 0;
    for (;;) {
        sleep(1);
        const unsigned now = cellGcm_flip_request_count();
        if (now != last) {
            if (reported) fprintf(stderr, "[hang] frames again (flip %u) after %u s\n", now, still);
            last = now; still = 0; reported = 0;
            continue;
        }
        if (now == 0 || g_quit_started) continue;   /* still booting, or quitting */
        if (++still >= limit && !reported && reports < 3) {
            hang_report(still, now);
            reported = 1;
            reports++;
        }
    }
    return nullptr;
}

static void hang_install(void)
{
    const char* e = getenv("RES_HANG_SECS");
    const long secs = e && *e ? strtol(e, nullptr, 10) : 30;
    if (secs <= 0) return;
    pthread_t th;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &attr, hang_thread, (void*)(uintptr_t)secs) != 0)
        fprintf(stderr, "[hang] could not start the hang report thread\n");
    pthread_attr_destroy(&attr);
}
#else
static bool clean_exit_on(void) { return false; }
static void quit_request_window_closed(void) {}
static void quit_install(void) {}
static void hang_install(void) {}
extern "C" void ps3_host_quit(const char* why) { (void)why; fflush(stdout); fflush(stderr); _exit(0); }
#endif

#ifdef __ANDROID__
/* Where the RSX thread runs (Android). It is the bottleneck in Resistance
 * gameplay on the 8s Gen 4 (1 X4 at capacity 1024, 5 A720 at 852/792, 2 A520),
 * yet the scheduler kept it on an A720 two thirds of the time.
 *   RES_RSX_CPUS=7,6   affinity: only these CPUs
 *   RES_RSX_UCLAMP=n   sched_setattr util-clamp minimum (0..1024): the
 *                      scheduler places it on a CPU of at least that capacity
 * Both unset by default. */
#include <sched.h>
#include <errno.h>
#include <mutex>
/* <set> for RES_RSX_CPUS / RES_SPU_CPUS: a list of cores and ranges
 * ("2-6", "0,1,7") or, from cpuinfo_max_freq, prime (the fastest cores),
 * fast (all but the slowest), noslow (neither prime nor slowest), slow, all.
 * False and `out` untouched when unset, not understood or empty here. */
static bool res_android_parse_cpus(const char* knob, cpu_set_t* out)
{
    const char* e = getenv(knob);
    if (!e || !*e) return false;
    long freq[64];
    int n = 0;
    long lo = 0, hi = 0;
    for (; n < 64; n++) {
        char path[96];
        snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/cpufreq/cpuinfo_max_freq", n);
        FILE* f = fopen(path, "r");
        if (!f) break;
        if (fscanf(f, "%ld", &freq[n]) != 1) freq[n] = 0;
        fclose(f);
        if (!lo || freq[n] < lo) lo = freq[n];
        if (freq[n] > hi) hi = freq[n];
    }
    cpu_set_t set;
    CPU_ZERO(&set);
    const bool all = !strcmp(e, "all"), prime = !strcmp(e, "prime"), fast = !strcmp(e, "fast"),
               noslow = !strcmp(e, "noslow"), slow = !strcmp(e, "slow");
    if (all || prime || fast || noslow || slow) {
        for (int i = 0; i < n; i++) {
            const bool is_prime = freq[i] == hi, is_slow = freq[i] == lo && lo != hi;
            if (all || (prime && is_prime) || (fast && !is_slow) || (noslow && !is_prime && !is_slow) ||
                (slow && is_slow))
                CPU_SET(i, &set);
        }
    } else {
        for (const char* q = e; *q;) {
            char* end;
            const long a = strtol(q, &end, 10);
            if (end == q) { CPU_ZERO(&set); break; }
            long b = a;
            if (*end == '-') { const char* r = end + 1; b = strtol(r, &end, 10); if (end == r) { CPU_ZERO(&set); break; } }
            for (long c = a; c <= b; c++) if (c >= 0 && c < CPU_SETSIZE) CPU_SET((int)c, &set);
            if (*end == ',') end++;
            else if (*end) { CPU_ZERO(&set); break; }
            q = end;
        }
    }
    if (CPU_COUNT(&set) == 0) {
        fprintf(stderr, "[android] %s=%s not understood, ignored\n", knob, e);
        return false;
    }
    *out = set;
    return true;
}

static void res_android_rsx_thread_placement(void)
{
    cpu_set_t set;
    if (res_android_parse_cpus("RES_RSX_CPUS", &set)) {
        const int rc = sched_setaffinity(0, sizeof set, &set);
        fprintf(stderr, "[rsx] thread affinity %s (%d cores): %s\n", getenv("RES_RSX_CPUS"), CPU_COUNT(&set),
                rc == 0 ? "set" : strerror(errno));
    }
    const char* u = getenv("RES_RSX_UCLAMP");
    if (u && *u) {
        struct { uint32_t size; uint32_t policy; uint64_t flags; int32_t nice; uint32_t prio;
                 uint64_t runtime, deadline, period; uint32_t umin, umax; } a;
        memset(&a, 0, sizeof a);
        a.size = sizeof a;
        a.flags = 0x08 | 0x10 /* KEEP_POLICY | KEEP_PARAMS */ | 0x20 /* UTIL_CLAMP_MIN */;
        a.umin = (uint32_t)atoi(u);
        const long rc = syscall(SYS_sched_setattr, 0, &a, 0);
        fprintf(stderr, "[rsx] thread uclamp.min %u: %s\n", a.umin, rc == 0 ? "set" : strerror(errno));
    }
}

/* Called at the start of each SPU host thread (runtime, weak elsewhere).
 * RES_SPU_CPUS=<set> (unset: the scheduler decides): inFAMOUS 1 measured
 * +18% moving with its SPU threads off the slow cores and the prime core
 * ("noslow") and its frame thread off the slow ones. */
extern "C" void ps3_android_spu_thread_started(uint32_t index)
{
    static std::once_flag once;
    static cpu_set_t set;
    static bool have;
    std::call_once(once, [] { have = res_android_parse_cpus("RES_SPU_CPUS", &set); });
    if (!have) return;
    const int rc = sched_setaffinity(0, sizeof set, &set);
    static std::atomic<int> logged{0};
    if (logged.fetch_add(1) < 12)
        fprintf(stderr, "[spu] thread %u affinity %s (%d cores): %s\n", index, getenv("RES_SPU_CPUS"),
                CPU_COUNT(&set), rc == 0 ? "set" : strerror(errno));
}
#endif

static DWORD WINAPI frame_clock(LPVOID)
{
#ifdef __linux__
    prctl(PR_SET_TIMERSLACK, 1000UL, 0, 0, 0);
#endif
#ifdef __ANDROID__
    ps3_android_adpf_register_thread((int32_t)syscall(SYS_gettid));
    res_android_rsx_thread_placement();
#endif
    fprintf(stderr, "[rsx] frame clock thread started\n");
    fflush(stderr);
    int rsx_ok = g_rsx_ready;

    /* PS3_FRAMECLOCK_US=<us>: the sleep between two passes of this loop.
     * The FIFO has no doorbell: a put the guest writes, a flip it asks for,
     * waits here until the next pass, so this is also the latency of every
     * one of those. It was a fixed 4 ms, which left the RSX thread idle up to
     * 4 ms after each flip request. Default 1000; 4000 is the old pacing. */
    int clock_us = 1000;
    { const char* e = getenv("PS3_FRAMECLOCK_US"); if (e && atoi(e) > 0) clock_us = atoi(e); }
    /* PS3_VBLANK_HZ=<hz> (10..1000): the vblank rate, which also bounds the
     * flip rate. Default exact 60.0 Hz (16.6667 ms) on a nanosecond rational
     * accumulator -- the old 16000 us (62.5 Hz) integer millisecond clock
     * beat against 60/120 Hz macOS VSync displays at 2.5 Hz (1.25 Hz at
     * 30 fps) and ran vblank-paced video +4.17% faster than 48 kHz audio. */
    double vblank_hz = 60.0;
    const char* vhz = getenv("PS3_VBLANK_HZ");
    if (vhz || g_res_vblank_hz > 0) {
        const double hz = vhz ? atof(vhz) : g_res_vblank_hz;
        if (hz >= 10.0 && hz <= 1000.0) {
            vblank_hz = hz;
            fprintf(stderr, "[rsx] vblank %.2f Hz (%.1f us)\n", hz, 1e6 / hz);
        }
    }
    const double tick_period_ns = 1e9 / vblank_hz;
#ifndef _WIN32
    uint64_t tick_epoch_ns = host_monotonic_ns();
#else
    uint64_t tick_epoch_ns = (uint64_t)GetTickCount64() * 1000000ull;
#endif
    uint64_t tick_count = 0;
    uint64_t next_tick_ns = tick_epoch_ns;
    ULONGLONG last_pump = 0;

    /* PS3_RSX_AUTORELEASE (default 1; =0 is the old loop), from the
     * Resistance 2 port: drain an autorelease pool on every pass of this
     * loop. The draw engine runs here, on a plain thread with no pool, and
     * every Metal object it gets autoreleased (a texture descriptor for each
     * target it creates) was kept until exit: in R2, +150k
     * MTLTextureDescriptorInternal, +38 MB in 200 s of a paused menu. With
     * the pool the footprint stays flat. */
#ifdef __APPLE__
    const bool rsx_pool = [] { const char* e = getenv("PS3_RSX_AUTORELEASE"); return !(e && e[0] == '0'); }();
#endif
    for (;;) {
#ifdef __APPLE__
        struct PoolScope {
            void* p;
            explicit PoolScope(bool on) : p(on ? objc_autoreleasePoolPush() : nullptr) {}
            ~PoolScope() { if (p) objc_autoreleasePoolPop(p); }
        } pool_scope(rsx_pool);
#endif
#ifdef _WIN32
        Sleep((DWORD)((clock_us + 999) / 1000));
#else
        /* PS3_GCM_DOORBELL=1: sleep until the guest gives the RSX something
         * to do or the next vblank tick, whichever is first (off, or no
         * doorbell in the toolkit: the plain usleep). */
        if (&cellGcm_frameclock_wait) {
            const uint64_t cur_ns = host_monotonic_ns();
            const unsigned left_us = next_tick_ns > cur_ns
                ? (unsigned)((next_tick_ns - cur_ns + 999ull) / 1000ull) : 0u;
            cellGcm_frameclock_wait((unsigned)clock_us, left_us);
        } else
            usleep((useconds_t)clock_us);
#endif
#ifndef _WIN32
        const uint64_t now_ns = host_monotonic_ns();
        const ULONGLONG now = (ULONGLONG)(now_ns / 1000000ull);
#else
        ULONGLONG now = GetTickCount64();
        const uint64_t now_ns = (uint64_t)now * 1000000ull;
#endif

        int fired = 0;
        while ((int64_t)(now_ns - next_tick_ns) >= 0 && fired < 240) {
            cellGcmTickVBlank();
            cellGcmTickFlip();
            /* Present a pending flip BEFORE draining any further. The flip
             * fires at a get==put frame boundary on the guest thread, so the
             * batch held right now is exactly the completed frame; presenting
             * after the drain races the guest's next-frame writes and shows a
             * mixed one. */
            if (rsx_ok && cellGcm_take_flip_pending())
                present_guest_frame();
            /* Drain the FIFO every tick. This is what writes the RSX sync-fence
             * labels the game's per-frame logic blocks on, so it has to keep
             * advancing at 60 Hz even while present() throttles. */
            if (rsx_ok) cellGcm_rsx_process_fifo();
            tick_count++;
            next_tick_ns = tick_epoch_ns + (uint64_t)((double)tick_count * tick_period_ns + 0.5);
            fired++;
        }
        if (fired >= 240) {                     /* fell too far behind -- resync */
            tick_epoch_ns = now_ns;
            tick_count = 0;
            next_tick_ns = now_ns;
        }

        /* Drain at the outer cadence too, not only on the 16 ms tick: titles
         * fence every render pass on a label the drain writes, and one wave of
         * those at 16 ms apiece paces the guest into single-figure frame rates.
         * The real RSX writes them in microseconds. */
        if (rsx_ok) {
            if (cellGcm_take_flip_pending())
                present_guest_frame();
            cellGcm_rsx_process_fifo();

            /* Window events at most every 4 ms, as before PS3_FRAMECLOCK_US:
             * a windowed pump is a dispatch_sync to the main thread, and this
             * loop now runs every 1 ms. */
            const int pump_due = now - last_pump >= 4 || now < last_pump;
            if (pump_due && !win_gone) {
                last_pump = now;
                if (rsx_backend_pump() != 0) {
                    /* Window closed. With PS3_CLEAN_EXIT the process ends
                     * (quit_now); until then the FIFO keeps draining, so the
                     * guest is not left spinning on its RSX fence. */
                    if (clean_exit_on()) {
                        win_gone = true;
                        quit_request_window_closed();
                    } else {
                        rsx_ok = 0;
                        continue;
                    }
                }
            }
            /* Present a flip the drain just reached, now: the drain stops at
             * the flip, so the batch is exactly the finished frame. Consuming
             * the pending flag here matters -- this used to present on the
             * flip count changing and leave the flag set, so the check above
             * re-showed the same frame on the next pass with no draws: every
             * frame was presented twice. Before the first flip present at the
             * pump's cadence, so the window is not blank during boot. */
            if (cellGcm_take_flip_pending())
                present_guest_frame();
            else if (pump_due && !win_gone && cellGcm_flip_request_count() == 0)
                rsx_backend_present();
        }
    }
    return 0;
}

/* ---------------------------------------------------------------------------
 * VFS root
 * -----------------------------------------------------------------------*/
/* Derive the directory holding PS3_GAME from the EBOOT path
 * <root>/PS3_GAME/USRDIR/EBOOT.elf -> <root>. $PS3_VFS_ROOT overrides. */
static char s_vfs_root[1024];

static void derive_vfs_root(const char* eboot)
{
    const char* env = getenv("PS3_VFS_ROOT");
    if (env && *env) { ppu_vfs_root = env; return; }

    strncpy(s_vfs_root, eboot, sizeof s_vfs_root - 1);
    for (char* p = s_vfs_root; *p; p++) if (*p == '\\') *p = '/';
    /* strip EBOOT.elf, USRDIR and PS3_GAME */
    for (int i = 0; i < 3; i++) { char* s = strrchr(s_vfs_root, '/'); if (s) *s = 0; }
    if (!s_vfs_root[0]) strcpy(s_vfs_root, ".");
    ppu_vfs_root = s_vfs_root;
}

/* ---------------------------------------------------------------------------
 * Guest VM
 * -----------------------------------------------------------------------*/
#ifdef _WIN32
/* Demand-paging for the flat VM: reserve the whole 4 GB guest space, which
 * costs no commit, and commit each 64 KB page on first access. Every 32-bit
 * guest offset is then valid, so a garbage guest pointer reads zero instead of
 * killing the process. Faults outside the arena fall through untouched. */
static LONG WINAPI vm_commit_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION) {
        ULONG_PTR fault = ep->ExceptionRecord->ExceptionInformation[1];
        uintptr_t base  = (uintptr_t)vm_base;
        if (vm_base && fault >= base && fault < base + VM_SIZE) {
            void* page = (void*)(fault & ~(uintptr_t)0xFFFF);
            if (VirtualAlloc(page, 0x10000, MEM_COMMIT, PAGE_READWRITE))
                return EXCEPTION_CONTINUE_EXECUTION;
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

static bool alloc_guest_vm(void)
{
#ifdef _WIN32
    AddVectoredExceptionHandler(1, vm_commit_veh);
    vm_base = (uint8_t*)VirtualAlloc(NULL, VM_SIZE, MEM_RESERVE, PAGE_READWRITE);
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
#else
    /* No vectored exception handlers off Windows, so the arena is mapped up
     * front and lazily backed by the OS: only pages the title touches cost
     * anything. It spans the whole 32-bit space plus the guard, as on Windows:
     * Resistance's game.self starts a raw SPU after the intro movie, and the
     * raw SPU windows (local store and problem-state registers, spu_raw.c)
     * live at 0xE0000000+. An arena that stopped there turned every MFC proxy
     * DMA register store into an "OOB access" and the level never loaded.
     *
     * mmap, not calloc: vm_commit() hands vm_base + addr to mprotect, which
     * takes page-aligned addresses only. glibc serves an allocation this big
     * from its own mmap chunk and returns a pointer 16 bytes past the page
     * start, so every commit failed with EINVAL and sys_memory_allocate
     * answered ENOMEM to every call. mmap's base is page-aligned and zeroed. */
    void* p = mmap(NULL, VM_SIZE, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    vm_base = (p == MAP_FAILED) ? nullptr : (uint8_t*)p;
    ppu_vm_size = 0;              /* the whole space is backed; no OOB guard needed */
#endif
    return vm_base != nullptr;
}

/* ---------------------------------------------------------------------------
 * Main
 * -----------------------------------------------------------------------*/
static void harness_guest_caller(uint32_t opd, uint64_t a0, uint64_t a1,
                                 uint64_t a2, uint64_t a3, uint64_t a4,
                                 uint64_t a5, uint64_t a6, uint64_t a7)
{
    ppu_guest_call(opd, a0, a1, a2, a3, a4, a5, a6, a7);
}

#ifdef __ANDROID__
/* SDLActivity enters libmain.so through SDL_main (C linkage). res_android.cpp
 * makes the folders, the log and the environment tools/play.sh makes on the Mac,
 * and hands back the argv it would pass. */
extern "C" int SDL_main(int argc, char** argv);
void res_android_setup(int* argc, char*** argv);
#define main SDL_main
#endif

int main(int argc, char** argv)
{
#ifdef __ANDROID__
    res_android_setup(&argc, &argv);
#endif
    if (argc < 2) {
        printf("usage: %s <PPU ELF>\n", argv[0]);
        return 2;
    }

#ifdef _WIN32
#pragma comment(lib, "winmm.lib")
    /* 1 ms timer resolution. The default granularity is about 15.6 ms, which
     * inflates every shorter wait the title makes and throttles the whole
     * thing. POSIX timers are already fine-grained. */
    timeBeginPeriod(1);
    setvbuf(stdout, NULL, _IONBF, 0);   /* unbuffered: do not lose prints on a kill */
#endif

    printf("=== ps3recomp game runner ===\n");

    /* The toolkit's SPURS kernel-style workload selection is opt-in there;
     * this game needs it. With the old round-robin selection every workload
     * but wid 0 yielded at its first poll, and the gameplay jobs
     * (igGeomCullClip, SpuBucketerDrawSort) timed out. SPURS_RPCS3_SCHED=0
     * in the environment still turns it off. */
    {
        const char* s = getenv("SPURS_RPCS3_SCHED");
#ifdef _WIN32
        if (!s) _putenv_s("SPURS_RPCS3_SCHED", "1");
        else if (strcmp(s, "0") == 0) _putenv_s("SPURS_RPCS3_SCHED", "");
#else
        if (!s) setenv("SPURS_RPCS3_SCHED", "1", 1);
        else if (strcmp(s, "0") == 0) unsetenv("SPURS_RPCS3_SCHED");
#endif
    }
    /* The draw engine's surface and depth tables: 512 slots unless
     * PS3RECOMP_ENG_SURFACE_SLOTS says otherwise (the toolkit's default is
     * 128). Resistance fills small targets at new addresses every frame, and
     * in "Outgunned"'s big fight 128 slots kept evicting real targets too;
     * an evicted target loses what the GPU drew into it, which shows as
     * flicker. 512 left only those stale small targets to evict, at the
     * same frame rate (40.6 vs 41.6 fps, headless). */
    if (!getenv("PS3RECOMP_ENG_SURFACE_SLOTS")) {
#ifdef _WIN32
        _putenv_s("PS3RECOMP_ENG_SURFACE_SLOTS", "512");
#else
        setenv("PS3RECOMP_ENG_SURFACE_SLOTS", "512", 1);
#endif
    }

    /* The DualSense / DualShock 4 light bar in the series' orange (the
     * launcher's "game's colour"); PS3_PAD_LIGHT=off or another RRGGBB
     * overrides it. */
#ifndef _WIN32
    setenv("PS3_PAD_LIGHT", "ff5a00", 0);
#endif

    /* SIGTERM/SIGINT/SIGHUP and the window closing end the process
     * (PS3_CLEAN_EXIT). First, before the backend or anything else can
     * initialise SDL and take the signals over. */
    quit_install();
    hang_install();

    const char* title = getenv("PS3_TITLE");
    if (!title || !*title) title = "Resistance: Fall of Man";
    g_rsx_ready = (rsx_backend_init(WINDOW_WIDTH, WINDOW_HEIGHT, title) == 0);
    fprintf(stderr, "[rsx] %s backend init %s\n", RSX_BACKEND_NAME,
            g_rsx_ready ? "OK -- window open" : "FAILED");

    if (!alloc_guest_vm()) {
        fprintf(stderr, "ERROR: could not allocate the guest address space\n");
        return 1;
    }

    uint32_t entry = ppu_load_elf(argv[1]);
    if (!entry) {
        fprintf(stderr, "ERROR: could not load %s\n", argv[1]);
        return 1;
    }

    res_apply_patches();

    derive_vfs_root(argv[1]);
    printf("[boot] VFS root: %s\n", ppu_vfs_root);
    char sfo_path[1024];
    snprintf(sfo_path, sizeof(sfo_path), "%s/PS3_GAME/PARAM.SFO", ppu_vfs_root);
    cellGame_init_from_paramsfo(sfo_path);

    ppu_recomp_register();   /* lifted function table -> address map */
    ps3_load_prx_modules();  /* this game's lifted system PRX, if it has any */
    ppu_hle_init();          /* firmware import NID -> HLE handlers */
    ppu_sysprx_register();   /* boot-critical CRT */
    ppu_fs_register();       /* cellFs over the game directory */
    lv2_init_syscalls();     /* the lv2 syscall table */

    /* Install the guest-callback hook, then start the frame clock. It no-ops
     * until the title registers its vblank and flip handlers during init. */
    g_ps3_guest_caller = harness_guest_caller;
    CreateThread(NULL, 4u * 1024 * 1024, frame_clock, NULL, 0, NULL);

    printf("\n[boot] dispatching entry OPD 0x%08X (stack top 0x%08X)\n\n",
           entry, STACK_TOP);

    /* The main thread's stack, as sys_ppu_thread_get_stack_information reports
     * it: the 1 MB below STACK_TOP the guest really runs on. */
    g_ppu_main_stack_addr = STACK_TOP - MAIN_STACK_SIZE;
    g_ppu_main_stack_size = MAIN_STACK_SIZE;

    /* A process started by sys_game_process_exitspawn (stubs.cpp) gets the
     * parent's data block where lv2 leaves it: Resistance's game.self looks for
     * it at (stack addr + size - 0x1000) and accepts it when it starts with
     * "ELFtastic!" (func_001E96A4). The guest stack starts below it. */
    uint32_t run_stack_top = STACK_TOP;
    if (const char* df = getenv("RES_SPAWN_DATA")) {
        if (FILE* f = fopen(df, "rb")) {
            uint8_t buf[0x1000];
            size_t n = fread(buf, 1, sizeof buf, f);
            fclose(f);
            /* RES_LEVEL=<n>: start the campaign in level n (the disc's
             * packed/levels/level<n>: 20-22, 30-32, ... 110-112, 120-121).
             * The front end passes the level to start in the block itself: a
             * flag byte at +0x10 and a big-endian int at +0x11, read by
             * func_001EA984 into the variables "-level" sets (0 = the first
             * level of a new campaign). game.self's own "-level" argument is
             * overwritten by the block, so the block is the place to set it. */
            const char* lv = getenv("RES_LEVEL");
            if (lv && *lv && n >= 0x15 && memcmp(buf, "ELFtastic!", 10) == 0) {
                const uint32_t level = (uint32_t)strtoul(lv, nullptr, 10);
                buf[0x11] = (uint8_t)(level >> 24); buf[0x12] = (uint8_t)(level >> 16);
                buf[0x13] = (uint8_t)(level >> 8);  buf[0x14] = (uint8_t)level;
                printf("[boot] RES_LEVEL: starting in level %u\n", level);
            }
            memcpy(vm_base + STACK_TOP - 0x1000, buf, n);
            run_stack_top = STACK_TOP - 0x1000;
            printf("[boot] exitspawn data: %zu bytes at 0x%08X\n", n, STACK_TOP - 0x1000);
        }
        /* RES_SPAWN_KEEP=1 leaves the file for a rerun of the child alone. */
        if (!getenv("RES_SPAWN_KEEP")) remove(df);
        unsetenv("RES_SPAWN_DATA");
    }

#if defined(__APPLE__)
    /* AppKit only runs on the process's main thread: the Metal backend pumps
     * the window's events with dispatch_sync onto the main queue. With the
     * guest on the main thread nothing ever serviced that queue, so the frame
     * clock blocked in its first event pump, the FIFO never drained and the
     * title spun for ever in its "get == put" wait (func_000A00DC). The guest
     * runs on its own thread instead (the 256 MB host stack every guest thread
     * gets) and the main thread turns the run loop. Same fix as the inFAMOUS 2
     * port. */
    int rc;
    {
        struct boot_args { uint32_t entry; uint32_t stack_top; int rc; volatile int done; };
        static boot_args ba;
        ba.entry = entry; ba.stack_top = run_stack_top; ba.rc = 0; ba.done = 0;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256u * 1024u * 1024u);
        pthread_t th;
        auto body = [](void* a) -> void* {
            boot_args* b = (boot_args*)a;
            b->rc = ppu_run(b->entry, b->stack_top);
            __atomic_store_n(&b->done, 1, __ATOMIC_RELEASE);
            CFRunLoopStop(CFRunLoopGetMain());
            return nullptr;
        };
        if (pthread_create(&th, &attr, body, &ba) != 0) {
            fprintf(stderr, "[boot] could not start the guest thread\n");
            return 1;
        }
        pthread_attr_destroy(&attr);
        while (!__atomic_load_n(&ba.done, __ATOMIC_ACQUIRE))
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.05, false);
        pthread_join(th, nullptr);
        rc = ba.rc;
    }
#elif defined(__ANDROID__)
    /* SDL_main runs on a Java thread with a small stack; lifted code recurses
     * on the host stack as deep as the guest does. Its own thread, with the
     * 256 MB every other guest thread gets (mapped, committed as used). */
    int rc;
    {
        struct boot_args { uint32_t entry; uint32_t stack_top; int rc; };
        static boot_args ba;
        ba.entry = entry; ba.stack_top = run_stack_top; ba.rc = 0;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256u * 1024u * 1024u);
        pthread_t th;
        auto body = [](void* a) -> void* {
            boot_args* b = (boot_args*)a;
            b->rc = ppu_run(b->entry, b->stack_top);
            return nullptr;
        };
        if (pthread_create(&th, &attr, body, &ba) != 0) {
            fprintf(stderr, "[boot] could not start the guest thread\n");
            return 1;
        }
        pthread_attr_destroy(&attr);
        pthread_join(th, nullptr);
        rc = ba.rc;
    }
#else
    int rc = ppu_run(entry, run_stack_top);
#endif
    printf("\n[boot] ppu_run returned %d (entry function unwound)\n", rc);

    /* A title that called sys_process_exit never reaches this line: that path
     * ends in the host exit(). Getting here means the entry function returned
     * instead, so hand back the status the guest published if it published
     * one. Returning a hardcoded 0 would report success for a run that never
     * got anywhere. */
    return g_sys_process_exit_called ? (int)g_sys_process_exit_code : 0;
}
