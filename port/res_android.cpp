/* Android (EXPERIMENTAL): what tools/play.sh does on the Mac before the game
 * starts, done inside the app. Adapted from the PES 2013 port's pes_android.cpp.
 *
 * Everything lives in the app's internal storage (filesDir), where reads do
 * not go through the shared-storage FUSE layer:
 *
 *   <root>/disc/PS3_GAME/...        the disc (tools: android/push_data.sh)
 *   <root>/elf/EBOOT.elf            the decrypted front end (libmain.so runs it)
 *   <root>/elf/game.elf             the decrypted v1.7 game.self (libgame.so)
 *   <root>/env.txt                  optional: VAR=value per line, wins
 *
 * and the app makes:
 *
 *   <root>/dev_hdd0, dev_hdd1       saves, the game's install, cache (the Mac layout)
 *   <root>/cache/{spirv,pipeguard}  shader caches
 *   <root>/tmp                      the exitspawn data block
 *   <root>/log/<role>-last.log      stdout/stderr (also logcat, tag Resistance)
 *
 * Two libraries share this file: libmain.so (RES_ANDROID_ROLE "main", the
 * EBOOT) and libgame.so ("game", game.self). Each runs in its own Activity and
 * process; sys_game_process_exitspawn (stubs.cpp) asks Java to start the other
 * one (res_android_spawn) and this process ends. The Java side hands the
 * spawn's environment back as "--env NAME=value" arguments. */
#ifdef __ANDROID__

#include <SDL2/SDL.h>
#include <android/log.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <jni.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#ifndef RES_ANDROID_ROLE
#define RES_ANDROID_ROLE "main"
#endif

static std::string s_root;
static FILE* s_logf = nullptr;
static int s_log_pipe[2] = { -1, -1 };

static void* log_pump(void*)
{
    char buf[4096];
    std::string line;
    for (;;) {
        const ssize_t n = read(s_log_pipe[0], buf, sizeof buf);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        if (s_logf) { fwrite(buf, 1, (size_t)n, s_logf); fflush(s_logf); }
        for (ssize_t i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                __android_log_write(ANDROID_LOG_INFO, "Resistance", line.c_str());
                line.clear();
            } else if (line.size() < 2000) {
                line.push_back(buf[i]);
            }
        }
    }
    return nullptr;
}

/* stdout and stderr go nowhere in an app: send both through a pipe to logcat
 * and to <root>/log/<role>-last.log (the previous one is kept as -prev). */
static void log_start(void)
{
    const std::string dir = s_root + "/log";
    mkdir(dir.c_str(), 0755);
    const std::string last = dir + "/" RES_ANDROID_ROLE "-last.log";
    rename(last.c_str(), (dir + "/" RES_ANDROID_ROLE "-prev.log").c_str());
    s_logf = fopen(last.c_str(), "w");
    if (pipe(s_log_pipe) != 0) return;
    setvbuf(stdout, nullptr, _IOLBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    dup2(s_log_pipe[1], STDOUT_FILENO);
    dup2(s_log_pipe[1], STDERR_FILENO);
    pthread_t th;
    pthread_create(&th, nullptr, log_pump, nullptr);
    pthread_detach(th);
}

static void mkdirs(const std::string& path)
{
    std::string cur;
    size_t i = 0;
    while (i <= path.size()) {
        const size_t j = path.find('/', i);
        cur = path.substr(0, j == std::string::npos ? path.size() : j);
        if (!cur.empty()) mkdir(cur.c_str(), 0755);
        if (j == std::string::npos) break;
        i = j + 1;
    }
}

static bool exists(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

/* ---------------------------------------------------------------------------
 * Adreno Turbo (/dev/kgsl-3d0 KGSL_PROP_PWRCTRL)
 * After libadrenotools (BSD-2-Clause) and soyjxck/dod3-recomp (MIT): holds Qualcomm Adreno
 * clocks at max while foregrounded so the governor does not droop between
 * submits, and restores normal power control on background or exit.
 * -----------------------------------------------------------------------*/
#define RES_KGSL_IOC_TYPE      0x09
#define RES_KGSL_PROP_PWRCTRL  0xE
struct res_kgsl_prop {
    unsigned int type;
    void* value;
    size_t sizebytes;
};
#define RES_IOCTL_KGSL_SETPROPERTY _IOW(RES_KGSL_IOC_TYPE, 0x32, struct res_kgsl_prop)

static std::atomic<int> s_turbo_active{0};

extern "C" void res_android_set_turbo(int enable)
{
    const char* e = getenv("RES_ADRENO_TURBO");
    if (enable && e && (strcmp(e, "0") == 0 || strcasecmp(e, "off") == 0)) return;
    int fd = open("/dev/kgsl-3d0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return;
    uint32_t pwrctrl = enable ? 0u : 1u;   /* 0 = disable idle power control (max clocks) */
    struct res_kgsl_prop prop = { RES_KGSL_PROP_PWRCTRL, &pwrctrl, sizeof(pwrctrl) };
    int rc = ioctl(fd, RES_IOCTL_KGSL_SETPROPERTY, &prop);
    close(fd);
    if (rc == 0) {
        int prev = s_turbo_active.exchange(enable ? 1 : 0, std::memory_order_acq_rel);
        if (prev != (enable ? 1 : 0))
            printf("[android] Adreno Turbo %s (kgsl pwrctrl=%u)\n",
                   enable ? "ON" : "OFF", (unsigned)pwrctrl);
    }
}

/* ---------------------------------------------------------------------------
 * Android Dynamic Performance Framework (ADPF / APerformanceHintManager)
 * Adapted from soyjxck/dod3-recomp (src/os/android/adpf.cpp; MIT,
 * Copyright (c) 2026 soyjxck and the dod3-recomp contributors): dynamically
 * resolves API 33/34 symbols from libandroid.so so NDK builds targeting older
 * API levels link cleanly and Android 13-16 devices get full CPU scheduling
 * hints for PPU, RSX, and SPU threads.
 * -----------------------------------------------------------------------*/
struct APerformanceHintManager;
struct APerformanceHintSession;

namespace {

constexpr int kAdpfMaxTids = 32;
constexpr int64_t kAdpfMinActualNs = 100000LL;
constexpr int64_t kAdpfMaxActualNs = 250000000LL;

struct AdpfApi {
    APerformanceHintManager* (*getManager)(void) = nullptr;
    APerformanceHintSession* (*createSession)(APerformanceHintManager*, const int32_t*, size_t, int64_t) = nullptr;
    int64_t (*getPreferredUpdateRateNanos)(APerformanceHintManager*) = nullptr;
    int (*updateTargetWorkDuration)(APerformanceHintSession*, int64_t) = nullptr;
    int (*reportActualWorkDuration)(APerformanceHintSession*, int64_t) = nullptr;
    void (*closeSession)(APerformanceHintSession*) = nullptr;
    int (*setThreads)(APerformanceHintSession*, const pid_t*, size_t) = nullptr;
};

std::mutex s_adpf_mu;
void* s_adpf_lib = nullptr;
AdpfApi s_adpf_api;
APerformanceHintManager* s_adpf_mgr = nullptr;
APerformanceHintSession* s_adpf_sess = nullptr;
bool s_adpf_init_tried = false;
bool s_adpf_shutdown = false;
int32_t s_adpf_tids[kAdpfMaxTids];
int s_adpf_num_tids = 0;
int64_t s_adpf_pref_rate_ns = 0;
int64_t s_adpf_last_target_ns = 0;
int64_t s_adpf_last_report_ns = 0;
int64_t s_adpf_pending_max_ns = 0;

int64_t adpf_mono_ns()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

void adpf_prune_dead_locked()
{
    const pid_t pid = getpid();
    int keep = 0;
    for (int i = 0; i < s_adpf_num_tids; i++) {
        if (s_adpf_tids[i] > 0 && syscall(SYS_tgkill, pid, (pid_t)s_adpf_tids[i], 0) == 0)
            s_adpf_tids[keep++] = s_adpf_tids[i];
    }
    s_adpf_num_tids = keep;
}

int adpf_set_threads_locked()
{
    adpf_prune_dead_locked();
    if (s_adpf_num_tids <= 0) return 0;
    pid_t pids[kAdpfMaxTids];
    for (int i = 0; i < s_adpf_num_tids; i++) pids[i] = (pid_t)s_adpf_tids[i];
    int rc = s_adpf_api.setThreads(s_adpf_sess, pids, (size_t)s_adpf_num_tids);
    if (rc != 0) {
        adpf_prune_dead_locked();
        if (s_adpf_num_tids <= 0) return 0;
        for (int i = 0; i < s_adpf_num_tids; i++) pids[i] = (pid_t)s_adpf_tids[i];
        rc = s_adpf_api.setThreads(s_adpf_sess, pids, (size_t)s_adpf_num_tids);
    }
    return rc;
}

void adpf_close_stale_locked(const char* op, int rc)
{
    fprintf(stderr, "[adpf] %s failed (%d); closing stale session\n", op, rc);
    if (s_adpf_sess && s_adpf_api.closeSession) s_adpf_api.closeSession(s_adpf_sess);
    s_adpf_sess = nullptr;
    s_adpf_last_target_ns = 0;
    s_adpf_last_report_ns = 0;
    s_adpf_pending_max_ns = 0;
}

void adpf_init_locked()
{
    s_adpf_init_tried = true;
    const char* e = getenv("RES_ADPF");
    if (e && (strcmp(e, "0") == 0 || strcasecmp(e, "off") == 0)) {
        fprintf(stderr, "[adpf] disabled (RES_ADPF=%s)\n", e);
        return;
    }
    s_adpf_lib = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (!s_adpf_lib) return;
    s_adpf_api.getManager = reinterpret_cast<decltype(s_adpf_api.getManager)>(
        dlsym(s_adpf_lib, "APerformanceHint_getManager"));
    s_adpf_api.createSession = reinterpret_cast<decltype(s_adpf_api.createSession)>(
        dlsym(s_adpf_lib, "APerformanceHint_createSession"));
    s_adpf_api.getPreferredUpdateRateNanos = reinterpret_cast<decltype(s_adpf_api.getPreferredUpdateRateNanos)>(
        dlsym(s_adpf_lib, "APerformanceHint_getPreferredUpdateRateNanos"));
    s_adpf_api.updateTargetWorkDuration = reinterpret_cast<decltype(s_adpf_api.updateTargetWorkDuration)>(
        dlsym(s_adpf_lib, "APerformanceHint_updateTargetWorkDuration"));
    s_adpf_api.reportActualWorkDuration = reinterpret_cast<decltype(s_adpf_api.reportActualWorkDuration)>(
        dlsym(s_adpf_lib, "APerformanceHint_reportActualWorkDuration"));
    s_adpf_api.closeSession = reinterpret_cast<decltype(s_adpf_api.closeSession)>(
        dlsym(s_adpf_lib, "APerformanceHint_closeSession"));
    s_adpf_api.setThreads = reinterpret_cast<decltype(s_adpf_api.setThreads)>(
        dlsym(s_adpf_lib, "APerformanceHint_setThreads"));
    if (!s_adpf_api.getManager || !s_adpf_api.createSession || !s_adpf_api.getPreferredUpdateRateNanos ||
        !s_adpf_api.updateTargetWorkDuration || !s_adpf_api.reportActualWorkDuration || !s_adpf_api.closeSession) {
        dlclose(s_adpf_lib); s_adpf_lib = nullptr; s_adpf_api = {};
        return;
    }
    s_adpf_mgr = s_adpf_api.getManager();
    if (!s_adpf_mgr) {
        dlclose(s_adpf_lib); s_adpf_lib = nullptr; s_adpf_api = {};
        return;
    }
    s_adpf_pref_rate_ns = s_adpf_api.getPreferredUpdateRateNanos(s_adpf_mgr);
}

}  // namespace

extern "C" void ps3_android_adpf_register_thread(int32_t tid)
{
    if (tid <= 0) return;
    std::lock_guard<std::mutex> lk(s_adpf_mu);
    if (s_adpf_shutdown) return;
    for (int i = 0; i < s_adpf_num_tids; i++)
        if (s_adpf_tids[i] == tid) return;
    if (s_adpf_num_tids >= kAdpfMaxTids) {
        adpf_prune_dead_locked();
        if (s_adpf_num_tids >= kAdpfMaxTids) return;
    }
    s_adpf_tids[s_adpf_num_tids++] = tid;
    if (s_adpf_sess && s_adpf_api.setThreads)
        adpf_set_threads_locked();
}

extern "C" void ps3_android_adpf_frame(int64_t target_ns, int64_t actual_ns)
{
    std::lock_guard<std::mutex> lk(s_adpf_mu);
    if (s_adpf_shutdown) return;
    if (!s_adpf_init_tried) adpf_init_locked();
    if (!s_adpf_mgr) return;
    if (target_ns <= 0) target_ns = 28000000LL;
    if (!s_adpf_sess) {
        adpf_prune_dead_locked();
        if (s_adpf_num_tids <= 0) return;
        s_adpf_sess = s_adpf_api.createSession(s_adpf_mgr, s_adpf_tids, (size_t)s_adpf_num_tids, target_ns);
        if (!s_adpf_sess) {
            adpf_prune_dead_locked();
            if (s_adpf_num_tids <= 0) return;
            s_adpf_sess = s_adpf_api.createSession(s_adpf_mgr, s_adpf_tids, (size_t)s_adpf_num_tids, target_ns);
        }
        if (!s_adpf_sess) {
            fprintf(stderr, "[adpf] createSession failed for %d threads\n", s_adpf_num_tids);
            s_adpf_mgr = nullptr;
            dlclose(s_adpf_lib); s_adpf_lib = nullptr; s_adpf_api = {};
            return;
        }
        s_adpf_last_target_ns = target_ns;
        s_adpf_last_report_ns = 0;
        s_adpf_pending_max_ns = 0;
        fprintf(stderr, "[adpf] session started (%d threads, target %.2f ms, setThreads %s, rate %lld ns)\n",
                s_adpf_num_tids, (double)target_ns / 1e6,
                s_adpf_api.setThreads ? "yes" : "no", (long long)s_adpf_pref_rate_ns);
    }
    if (target_ns != s_adpf_last_target_ns) {
        int rc = s_adpf_api.updateTargetWorkDuration(s_adpf_sess, target_ns);
        if (rc != 0) { adpf_close_stale_locked("updateTargetWorkDuration", rc); return; }
        s_adpf_last_target_ns = target_ns;
    }
    if (actual_ns < kAdpfMinActualNs) actual_ns = kAdpfMinActualNs;
    else if (actual_ns > kAdpfMaxActualNs) actual_ns = kAdpfMaxActualNs;
    const int64_t now_ns = adpf_mono_ns();
    if (s_adpf_pref_rate_ns > 0 && s_adpf_last_report_ns > 0) {
        const int64_t min_interval = (s_adpf_pref_rate_ns * 3) / 4;
        if (now_ns - s_adpf_last_report_ns < min_interval) {
            if (actual_ns > s_adpf_pending_max_ns) s_adpf_pending_max_ns = actual_ns;
            return;
        }
    }
    if (s_adpf_pending_max_ns > actual_ns) actual_ns = s_adpf_pending_max_ns;
    s_adpf_pending_max_ns = 0;
    int rc = s_adpf_api.reportActualWorkDuration(s_adpf_sess, actual_ns);
    if (rc != 0) { adpf_close_stale_locked("reportActualWorkDuration", rc); return; }
    s_adpf_last_report_ns = now_ns;
}

/* CPU time (ns) the busiest registered thread ran since the previous call
 * (-1 when none is known yet), for RES_ADPF_ACTUAL=cpu: ADPF then sees the
 * work of the thread that bounds the frame, not the wall time between frames,
 * which counts every wait as work and below 30 fps reads as late on every
 * frame (the session keeps raising clocks: heat). From inFAMOUS 1's port. */
static int64_t adpf_thread_cpu_ns(int32_t tid)
{
    /* MAKE_THREAD_CPUCLOCK(tid, CPUCLOCK_SCHED), linux/posix-timers.h */
    const clockid_t cid = (clockid_t)((~(unsigned)tid << 3) | 6u);
    struct timespec ts;
    if (clock_gettime(cid, &ts) != 0) return -1;
    return (int64_t)ts.tv_sec * 1000000000LL + (int64_t)ts.tv_nsec;
}

extern "C" int64_t ps3_android_adpf_busiest_cpu_ns(void)
{
    static int32_t tids[kAdpfMaxTids];
    static int64_t last[kAdpfMaxTids];
    int32_t cur[kAdpfMaxTids];
    int n;
    {
        std::lock_guard<std::mutex> lk(s_adpf_mu);
        n = s_adpf_num_tids;
        for (int i = 0; i < n; i++) cur[i] = s_adpf_tids[i];
    }
    int64_t best = -1;
    for (int i = 0; i < n; i++) {
        const int64_t c = adpf_thread_cpu_ns(cur[i]);
        if (c < 0) continue;
        int slot = -1, free_slot = -1;
        for (int j = 0; j < kAdpfMaxTids; j++) {
            if (tids[j] == cur[i]) { slot = j; break; }
            if (!tids[j] && free_slot < 0) free_slot = j;
        }
        if (slot < 0) {
            if (free_slot >= 0) { tids[free_slot] = cur[i]; last[free_slot] = c; }
            continue;
        }
        const int64_t d = c - last[slot];
        last[slot] = c;
        if (d > best) best = d;
    }
    return best;
}

extern "C" void ps3_android_adpf_reset_clock(void)
{
    std::lock_guard<std::mutex> lk(s_adpf_mu);
    s_adpf_last_target_ns = 0;
    s_adpf_last_report_ns = 0;
    s_adpf_pending_max_ns = 0;
}

extern "C" void ps3_android_adpf_shutdown(void)
{
    std::lock_guard<std::mutex> lk(s_adpf_mu);
    if (s_adpf_shutdown) return;
    s_adpf_shutdown = true;
    if (s_adpf_sess && s_adpf_api.closeSession) {
        s_adpf_api.closeSession(s_adpf_sess);
        s_adpf_sess = nullptr;
    }
    s_adpf_mgr = nullptr;
    s_adpf_api = {};
    if (s_adpf_lib) { dlclose(s_adpf_lib); s_adpf_lib = nullptr; }
}

static void android_perf_atexit(void)
{
    res_android_set_turbo(0);
    ps3_android_adpf_shutdown();
}

static int android_lifecycle_watch(void*, SDL_Event* ev)
{
    if (!ev) return 1;
    switch (ev->type) {
    case SDL_APP_WILLENTERBACKGROUND:
    case SDL_APP_TERMINATING:
        res_android_set_turbo(0);
        ps3_android_adpf_reset_clock();
        break;
    case SDL_APP_DIDENTERFOREGROUND:
        res_android_set_turbo(1);
        ps3_android_adpf_reset_clock();
        break;
    default:
        break;
    }
    return 1;
}

static void set_default(const char* name, const std::string& value)
{
    setenv(name, value.c_str(), 0);
}

/* <root>/env.txt: VAR=value per line, # comments; these override the defaults. */
static void read_env_file(void)
{
    FILE* f = fopen((s_root + "/env.txt").c_str(), "r");
    if (!f) return;
    char line[2048];
    while (fgets(line, sizeof line, f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '#' || *p == '\n' || !*p) continue;
        char* eq = strchr(p, '=');
        if (!eq) continue;
        *eq = 0;
        char* v = eq + 1;
        size_t len = strlen(v);
        while (len && (v[len - 1] == '\n' || v[len - 1] == '\r')) v[--len] = 0;
        setenv(p, v, 1);
        printf("[android] env.txt: %s=%s\n", p, v);
    }
    fclose(f);
}

void res_android_setup(int* argc, char*** argv)
{
    const char* internal = SDL_AndroidGetInternalStoragePath();
    s_root = internal ? internal : "/data/local/tmp/resistance";
    if (const char* r = getenv("RES_ROOT"); r && *r) s_root = r;
    mkdirs(s_root);
    log_start();
    printf("[android] role %s, root %s\n", RES_ANDROID_ROLE, s_root.c_str());

    /* The spawn's environment from Java (ResActivity.getArguments). The
     * launcher activity is exported, so any app could send these: only the
     * names exitspawn passes are taken, and the data block only from this
     * app's own <root>/tmp (main.cpp reads it and then deletes it). */
    static const char* const kSpawnVars[] = {
        "PS3_BOOT_PATH", "PS3_ARGV", "RES_SPAWN_DATA", "RES_LEVEL", "RES_GAME_VERSION",
        "RECOMPLAUNCHER", "RL_SESSION",
    };
    for (int i = 1; i + 1 < *argc; i++) {
        if (strcmp((*argv)[i], "--env") != 0) continue;
        std::string kv = (*argv)[++i];
        const size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
        bool allowed = false;
        for (const char* n : kSpawnVars) allowed |= k == n;
        /* Defence in depth behind ResActivity's one-use token: bounded
         * values, a boot path that is one of the two executables exitspawn
         * hands over, short numeric level/version. */
        if (allowed && v.size() > 4096) allowed = false;
        if (allowed && k == "PS3_BOOT_PATH") {
            const std::string leaf = v.substr(v.find_last_of('/') + 1);
            allowed = v.compare(0, 5, "/dev_") == 0 && v.find("..") == std::string::npos &&
                      (leaf == "EBOOT.BIN" || leaf == "game.self");
        }
        if (allowed && (k == "RES_LEVEL" || k == "RES_GAME_VERSION"))
            allowed = !v.empty() && v.size() <= 8 &&
                      v.find_first_not_of("0123456789") == std::string::npos;
        if (allowed && k == "RES_SPAWN_DATA") {
            char real[PATH_MAX], tmpdir[PATH_MAX];
            const std::string t = s_root + "/tmp";
            allowed = realpath(v.c_str(), real) && realpath(t.c_str(), tmpdir) &&
                      strncmp(real, tmpdir, strlen(tmpdir)) == 0 && real[strlen(tmpdir)] == '/';
        }
        if (allowed && k == "RECOMPLAUNCHER") allowed = (v == "1");
        if (allowed && k == "RL_SESSION")
            allowed = v.compare(0, 4, "tcp:") == 0 && v.size() <= 256 &&
                      v.find_first_of("\r\n") == std::string::npos;
        if (!allowed) {
            printf("[android] spawn env ignored: %s\n", k.c_str());
            continue;
        }
        setenv(k.c_str(), v.c_str(), 1);
        printf("[android] spawn env: %s\n", kv.c_str());
    }

    read_env_file();

    const std::string r = s_root;
    mkdirs(r + "/disc");
    mkdirs(r + "/elf");
    mkdirs(r + "/dev_hdd0/home/00000001/savedata");
    mkdirs(r + "/dev_hdd1");
    mkdirs(r + "/tmp");
    mkdirs(r + "/cache/spirv");
    mkdirs(r + "/cache/pipeguard");
    mkdirs(r + "/mods");

    setenv("RES_ROOT", r.c_str(), 1);
    setenv("TMPDIR", (r + "/tmp").c_str(), 1);   /* stubs.cpp writes the spawn block there */
    set_default("PS3_VFS_ROOT", r + "/disc");
    /* The Mac layout (~/Library/Application Support/resistance-recomp). */
    set_default("PS3_HDD0_ROOT", r + "/dev_hdd0");
    set_default("PS3_HDD1_ROOT", r + "/dev_hdd1");
    set_default("PS3_GAMEDATA_ROOT", r);
    set_default("PS3RECOMP_SPIRV_CACHE", r + "/cache/spirv");
    /* Adreno's shader compiler can crash in vkCreateGraphicsPipelines: the
     * pair that killed a run is skipped on the next one (rsx_vulkan_backend.c). */
    set_default("PS3RECOMP_VK_PIPE_GUARD", r + "/cache/pipeguard");
    set_default("PS3RECOMP_VK_PIPELINE_CACHE", r + "/cache/vk_pipelines.bin");
    set_default("PS3_MODS_DIR", r + "/mods");
    /* FFmpeg ships in the APK as libavcodec.so / libavutil.so (android/package_apk.sh). */
    set_default("PS3RECOMP_FFMPEG_AVCODEC", "libavcodec.so");
    set_default("PS3RECOMP_FFMPEG_AVUTIL", "libavutil.so");
    set_default("PS3_TITLE", "Resistance: Fall of Man");
    set_default("PS3_VERBOSE", "0");
    /* The Vulkan backend with a window and the guest's own programs (the shared
     * draw engine), as the PES port runs it on the same tablet. */
    set_default("PS3RECOMP_VK_WINDOW", "1");
    set_default("PS3RECOMP_FULLSCREEN", "1");
    set_default("PS3RECOMP_VK_GUEST_PROGRAMS", "1");
    /* Draws recorded into one command buffer and submitted together. */
    set_default("VK_DRAW_BATCH", "1");
    /* Presents from their own thread; textures that keep rehashing the same
     * contents are checked less often. */
    set_default("PS3RECOMP_RSX_PRESENT_THREAD", "1");
    set_default("PS3RECOMP_ENG_TEXHASH_BACKOFF", "3");
    /* The scene's 2x1 antialiased target at pixel width (1280x720, not the
     * 2560x720 sample grid; rsx_dispatch.c). The Adreno driver's tile binning
     * breaks on the wide target (white trunks, a block mosaic on the right
     * half), and its workaround, one draw per render pass there, cost the
     * RSX thread most of its time: gate view 24.8 -> 29.3 fps, clean in video
     * and shots. The engine reads the narrow target where the game asks for
     * the wide one, so fog and grading are unchanged. PS3RECOMP_NO_2X_AA=0 in
     * env.txt brings the 2x AA back. From the Resistance 2 port. */
    set_default("PS3RECOMP_NO_2X_AA", "1");
    /* With no 2560-wide target left, the Adreno workaround of a separate
     * submission every 32 draws is no longer needed: one per batch. RSX thread
     * 19.6 -> 18.1 ms a frame, the cliff and the tree trunks where the bug
     * showed clean in video and shots. VK_SUB_BATCH_MAX=32 in env.txt brings
     * it back. */
    set_default("VK_SUB_BATCH_MAX", "0");
    /* 120 Hz vblank + real-time timesteps (RES_UNLOCK_FPS=1) paired with our
     * 30.0 FPS frame pacer (RES_FPS_CAP=30) keeps gameplay locked at 30 FPS
     * without halving to 20 FPS when a frame occasionally crosses 33.3 ms.
     * PS3RECOMP_VK_FRAME_RATE defaults to RES_FPS_CAP (when 24..120) so
     * Android 11+ SurfaceFlinger locks 90/120 Hz panels to an exact multiple
     * of the target cadence (ANativeWindow_setFrameRate fixed-source), saving
     * heat/power and eliminating micro-judder; =0 in env.txt turns it off. */
    set_default("RES_UNLOCK_FPS", "1");
    set_default("RES_FPS_CAP", "30");
    if (const char* cap = getenv("RES_FPS_CAP"); cap && *cap) {
        const int hz = atoi(cap);
        if (hz >= 24 && hz <= 120) set_default("PS3RECOMP_VK_FRAME_RATE", cap);
    }
    set_default("PS3_FRAMECLOCK_US", "500");
    /* Adreno clocks held up while in front, and Android's performance hints
     * (ADPF) for the PPU, RSX and SPU threads; 0 turns either off. */
    set_default("RES_ADRENO_TURBO", "1");
    set_default("RES_ADPF", "1");
    /* Carried over from the PES port's defaults; this toolkit does not read it. */
    set_default("SPU_MFC_LOOKUP_CACHE", "1");
    /* The WWS job manager's stale descriptor copy (spu_channels.c) hangs
     * physics within minutes here: 8 cores for 20+ host threads. */
    set_default("SPU_WWS_DESC_REFRESH", "1");
    /* The main thread's WWS job waits sleep in WFE on the job flags instead of
     * spinning through the delay function (flagwait.cpp res_job_wait). */
    set_default("RES_JOB_WAIT", "1");
    /* Resident index lists, and engine draws that rebind only the two dynamic
     * uniform buffers instead of all 34 descriptors (Adreno copies every
     * descriptor of a bound set). 12/26 tablet: l52 29.7/29.0 fps vs 27-28.7,
     * l41 28.0 vs 27.2 at the same clock; level 41 video clean. */
    set_default("VK_INDEX_CACHE", "1");
    set_default("VK_DS_SPLIT", "1");
    /* SPURS: each idle slot sleeps on its own condition variable and the
     * kernel wakes only the slot it hands work to, instead of broadcasting to
     * all of them ~1800 times a second. 12/28 tablet, level 52 at the same
     * clock: 27.95 vs 27.85 fps, SPU threads 33-34% vs 35-36% CPU, lower
     * mean big-core clock. */
    set_default("SPURS_SLOT_WAKE", "1");
    /* The RSX frame loop sleeps until the guest moves put, asks for a flip or
     * writes a parked label (or the vblank tick) instead of waking every
     * 500 us. 12/28: ~910 vs ~1480 loop passes a second, work picked up in
     * 130-175 us instead of 340, level 52 27.9 vs 27.6 fps at the same clock. */
    set_default("PS3_GCM_DOORBELL", "1");
    /* No keyboard on a tablet: SDL controllers only. */
    set_default("PAD_NO_KEYBOARD", "1");
    /* Carried over from the PES port's defaults (its audio buffer); this
     * toolkit does not read it. */
    set_default("AUDIO_ELASTIC", "16");
    /* The raw-SPU freeze (~7% of runs: a stale command block run as code)
     * is gone with the fresh command fetch and the write-back guard
     * (spu_channels.c); every run since 12/23 with both: 0 hangs. */
    set_default("RES_RAWSPU_REFETCH", "1");
    set_default("RES_RAWSPU_WB_GUARD", "1");
    /* Present at most 1200 lines tall (the panel is 1840): the game still
     * renders 720p, only the final upscale is cheaper. */
    set_default("PS3RECOMP_VK_SWAPCHAIN_MAX_H", "1200");
    /* 2x AA on the narrow scene target through
     * VK_EXT_multisampled_render_to_single_sampled is OFF by default: the
     * samples live only inside one render pass, and the scene breaks its pass
     * mid-frame (depth/colour snapshots, copies), so later draws (sky, fog)
     * fill the wrong half of edge pixels: white dotted outlines on spikes,
     * cables and crates against the sky (lossless shots, level 52). AA off is
     * clean. PS3RECOMP_VK_AA_MSRTSS=1 in env.txt brings it back, with the
     * nearer-sample depth resolve below. */
    set_default("PS3RECOMP_VK_AA_MSRTSS", "0");
    set_default("PS3RECOMP_VK_MSRTSS_ZRESOLVE", "min");

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    /* The tablet's accelerometer is not a pad: SDL would list it as joystick 0. */
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");

    prctl(PR_SET_TIMERSLACK, 1000UL, 0, 0, 0);
    ps3_android_adpf_register_thread((int32_t)syscall(SYS_gettid));
    res_android_set_turbo(1);
    std::atexit(android_perf_atexit);
    SDL_AddEventWatch(android_lifecycle_watch, nullptr);

    static std::string elf = r + (strcmp(RES_ANDROID_ROLE, "game") == 0 ? "/elf/game.elf" : "/elf/EBOOT.elf");
    if (const char* e = getenv("RES_ELF"); e && *e) elf = e;
    if (!exists(elf))
        fprintf(stderr, "[android] %s is missing: push the game with android/push_data.sh\n", elf.c_str());
    static char arg0[] = "ResistanceRecomp";
    static char* av[3] = { arg0, (char*)elf.c_str(), nullptr };
    *argc = 2;
    *argv = av;
}

/* sys_game_process_exitspawn: start the other library's Activity with this
 * environment (ResActivity.spawnPeer), then end this process. target is
 * "game" (game.self) or "main" (EBOOT). Does not return. */
extern "C" void res_android_spawn(const char* target, const char* boot_path,
                                  const char* argv_list, const char* data_file)
{
    std::vector<std::string> env;
    if (boot_path && *boot_path) env.push_back(std::string("PS3_BOOT_PATH=") + boot_path);
    if (argv_list && *argv_list) env.push_back(std::string("PS3_ARGV=") + argv_list);
    if (data_file && *data_file) env.push_back(std::string("RES_SPAWN_DATA=") + data_file);
    for (const char* k : { "RES_LEVEL", "RES_GAME_VERSION", "RECOMPLAUNCHER", "RL_SESSION" })
        if (const char* v = getenv(k); v && *v) env.push_back(std::string(k) + "=" + v);

    JNIEnv* jni = (JNIEnv*)SDL_AndroidGetJNIEnv();
    jobject act = (jobject)SDL_AndroidGetActivity();
    bool ok = false;
    if (jni && act) {
        jclass cls = jni->GetObjectClass(act);
        jmethodID m = jni->GetMethodID(cls, "spawnPeer", "(Ljava/lang/String;[Ljava/lang/String;)V");
        if (m) {
            jclass scls = jni->FindClass("java/lang/String");
            jobjectArray arr = jni->NewObjectArray((jsize)env.size(), scls, nullptr);
            for (size_t i = 0; i < env.size(); i++) {
                jstring s = jni->NewStringUTF(env[i].c_str());
                jni->SetObjectArrayElement(arr, (jsize)i, s);
                jni->DeleteLocalRef(s);
            }
            jstring t = jni->NewStringUTF(target);
            jni->CallVoidMethod(act, m, t, arr);
            ok = !jni->ExceptionCheck();
            if (!ok) jni->ExceptionClear();
        } else {
            jni->ExceptionClear();
        }
        jni->DeleteLocalRef(act);
    }
    fprintf(stderr, "[exitspawn] android: %s the %s activity\n", ok ? "started" : "could NOT start", target);
    fflush(stdout); fflush(stderr);
    ps3_android_adpf_shutdown();
    if (!ok) res_android_set_turbo(0);
    /* Let the activity manager take the intent before the process goes. */
    struct timespec ts = { 0, 600 * 1000 * 1000 };
    nanosleep(&ts, nullptr);
    _exit(ok ? 0 : 1);
}

#endif /* __ANDROID__ */
