#!/bin/zsh
# The Android native build (arm64-v8a): libSDL2.so plus one of the two
# recompiled executables as a shared library. EXPERIMENTAL. From the PES 2013
# port's tools/android/build.sh, with its guards: one build at a time, stop on
# low memory, refuse low disk. Host: macOS (memory_pressure, df -g).
#
#   android/build.sh eboot      build/android-eboot/port/libmain.so  (EBOOT, front end)
#   android/build.sh game       build/android-game/port/libgame.so   (v1.7 game.self, campaign)
#   android/build.sh game100    build/android-game100/port/libgame.so (01.00 game.self, when
#                               the Mac build has no v1.7 one; not yet tested on a device)
#   ... <variant> --configure   configure only
#   BUILD_TARGET=ps3recomp_runtime ...   build just that target
#   BUILD_JOBS=n                parallel compiles (default 4)
#
# It needs the Mac build's lifted code first (tools/install.sh for the EBOOT,
# tools/v17/regen_v17.sh for the v1.7 game.self): the lift is the same C on
# every platform, only the compile is new.
#
#   PS3RECOMP_DIR    the patched toolkit (default: ./ps3recomp, tools/setup_toolkit.sh)
#   ANDROID_NDK      the NDK (default: $ANDROID_NDK_HOME, else the newest
#                    $ANDROID_HOME/ndk/*); tested with r30
#   RES_ANDROID_SRC  SDL2 2.32 and glslang 15 source trees, SPIRV-Tools and
#                    SPIRV-Headers in glslang's External/ (default ~/Android/src)
#   RES_FFMPEG       FFmpeg built for android-arm64 (include/ and lib/ with
#                    libavcodec.so, libavutil.so): the movies
#
# Exit codes: 0 built, 1 failed, 2 refused (nothing started), 99 memory guard.
export PATH=/opt/homebrew/bin:$PATH
here=${0:A:h}
R=${here:h}                           # this repository
TK=${PS3RECOMP_DIR:-$R/ps3recomp}
variant=${1:-eboot}; shift 2>/dev/null
case $variant in
    eboot) RECOMP=$R/recompiled/BCUS98107;                 SPU=$R/port/spu;     LIB=main ;;
    game)  RECOMP=$R/recompiled/BCUS98107/game_module_v17; SPU=$R/port/spu_v17; LIB=game ;;
    game100) RECOMP=$R/recompiled/BCUS98107/game_module;   SPU=$R/port/spu;     LIB=game ;;
    *) print -u2 "usage: $0 eboot|game|game100 [--configure]"; exit 2 ;;
esac
ABUILD=${RES_ANDROID_BUILD:-$R/build/android-$variant}
LOCK=$R/build/android.lock
MIN_DISK_GB=${MIN_DISK_GB:-6} MIN_MEM_PCT=${MIN_MEM_PCT:-12}
JOBS=${BUILD_JOBS:-4}
TARGET=${BUILD_TARGET:-ResistanceRecomp}
SRC=${RES_ANDROID_SRC:-$HOME/Android/src}
PY=${PY:-$(command -v python3.12 || command -v python3)}
# FFmpeg (h264/mpeg2video/ac3 decoders, shared, LGPL), cross-built for
# android-arm64 from an ffmpeg.org release: the title, intro and level movies.
FFMPEG=${RES_FFMPEG:-}

refuse() { print -u2 "android build: REFUSED: $*"; exit 2; }

[ -z "$ANDROID_NDK" ] && ANDROID_NDK=${ANDROID_NDK_HOME:-$(print -l ${ANDROID_HOME:-$ANDROID_SDK_ROOT}/ndk/*(N/) | tail -1)}
[ -f "$ANDROID_NDK/build/cmake/android.toolchain.cmake" ] || refuse "no NDK at '$ANDROID_NDK' (ANDROID_NDK=...)"
[ -f "$TK/CMakeLists.txt" ] || refuse "no toolkit at $TK (tools/setup_toolkit.sh)"
[ -f "$FFMPEG/include/libavcodec/avcodec.h" ] || refuse "no FFmpeg for Android at '$FFMPEG' (RES_FFMPEG=...)"
[ -f "$RECOMP/ppu_recomp.h" ] || refuse "no lift at $RECOMP"
SDL2=$(print -l $SRC/SDL2-2.*(N/) | tail -1)
GLSLANG=$(print -l $SRC/glslang-*(N/) | tail -1)
[ -n "$SDL2" ] && [ -n "$GLSLANG" ] || refuse "SDL2/glslang sources missing under $SRC"

free_gb=$(df -g "$R" | awk 'NR==2{print $4}')
[ "$free_gb" -lt $MIN_DISK_GB ] && refuse "only ${free_gb} GB free on disk (minimum $MIN_DISK_GB)"
mkdir -p "$R/build"
if ! mkdir "$LOCK" 2>/dev/null; then
    holder=$(cat "$LOCK/pid" 2>/dev/null)
    if [ -n "$holder" ] && kill -0 "$holder" 2>/dev/null; then
        refuse "another Android build holds $LOCK (pid $holder)"
    fi
    rm -rf "$LOCK"; mkdir "$LOCK" || refuse "cannot take $LOCK"
fi
echo $$ > "$LOCK/pid"
trap 'rm -rf "$LOCK"' EXIT

if [ ! -f "$ABUILD/build.ninja" ] || [ "$1" = "--configure" ]; then
    echo "android build: configuring $ABUILD ($variant -> lib$LIB.so)"
    echo "  NDK  $ANDROID_NDK"
    echo "  lift $RECOMP"
    echo "  spu  $SPU"
    mkdir -p "$ABUILD"
    cmake -S "$here" -B "$ABUILD" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-31 \
        -DANDROID_STL=c++_shared \
        -DCMAKE_BUILD_TYPE=Release \
        -DPS3RECOMP_DIR="$TK" -DRECOMP_DIR="$RECOMP" -DSPU_DIR="$SPU" -DRES_ANDROID_LIB=$LIB \
        -DRES_SDL2_SOURCE="$SDL2" -DRES_GLSLANG_SOURCE="$GLSLANG" \
        -DPython3_EXECUTABLE="$PY" \
        -DPS3RECOMP_FFMPEG_RUNTIME=ON -DPS3RECOMP_FFMPEG_INCLUDE_DIR="$FFMPEG/include" \
        > "$ABUILD/configure.log" 2>&1 \
        || { tail -30 "$ABUILD/configure.log"; exit 1; }
    grep -E "SDL2:|Vulkan:|Shaders:|Lifted|HLE NID|iber" "$ABUILD/configure.log"
    [ "$1" = "--configure" ] && exit 0
fi
grep -q '^PS3RECOMP_FFMPEG_RUNTIME:BOOL=ON' "$ABUILD/CMakeCache.txt" || \
    cmake -S "$here" -B "$ABUILD" -DPS3RECOMP_FFMPEG_RUNTIME=ON -DPS3RECOMP_FFMPEG_INCLUDE_DIR="$FFMPEG/include" > /dev/null

cd "$ABUILD" || exit 2
log=$ABUILD/build-last.log
echo "android build: $variant, target $TARGET, -j$JOBS, ${free_gb} GB free, log $log"
ninja -j$JOBS -k ${BUILD_KEEP_GOING:-1} ${=TARGET} > "$log" 2>&1 &
pid=$!
low=100
while kill -0 $pid 2>/dev/null; do
    f=$(memory_pressure 2>/dev/null | awk -F': ' '/free percentage/{print int($2)}')
    [ -n "$f" ] && [ "$f" -lt "$low" ] && low=$f
    if [ -n "$f" ] && [ "$f" -lt $MIN_MEM_PCT ]; then
        print -u2 "android build: GUARD: ${f}% memory free, stopping this build"
        kill $pid; wait $pid; exit 99
    fi
    d=$(df -g "$R" | awk 'NR==2{print $4}')
    if [ "$d" -lt 3 ]; then
        print -u2 "android build: GUARD: ${d} GB free on disk, stopping this build"
        kill $pid; wait $pid; exit 99
    fi
    sleep 5
done
wait $pid; rc=$?
echo "android build: ninja rc=$rc, lowest free memory ${low}%"
[ $rc -eq 0 ] || { grep -E "error:|FAILED" "$log" | cut -c1-260 | head -${BUILD_ERRORS:-40}; exit 1; }
tail -1 "$log" | cut -c1-160
