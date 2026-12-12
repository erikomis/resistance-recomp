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
#include <errno.h>
#include <limits.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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
    /* Carried over from the PES port's defaults; this toolkit does not read it. */
    set_default("SPU_MFC_LOOKUP_CACHE", "1");
    /* The WWS job manager's stale descriptor copy (spu_channels.c) hangs
     * physics within minutes here: 8 cores for 20+ host threads. */
    set_default("SPU_WWS_DESC_REFRESH", "1");
    /* No keyboard on a tablet: SDL controllers only. */
    set_default("PAD_NO_KEYBOARD", "1");
    /* Carried over from the PES port's defaults (its audio buffer); this
     * toolkit does not read it. */
    set_default("AUDIO_ELASTIC", "16");

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    /* The tablet's accelerometer is not a pad: SDL would list it as joystick 0. */
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");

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
    for (const char* k : { "RES_LEVEL", "RES_GAME_VERSION" })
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
    /* Let the activity manager take the intent before the process goes. */
    struct timespec ts = { 0, 600 * 1000 * 1000 };
    nanosleep(&ts, nullptr);
    _exit(ok ? 0 : 1);
}

#endif /* __ANDROID__ */
