#!/bin/zsh
# The Android APK (EXPERIMENTAL), built on this Mac from your own disc, the
# way the launcher's Android card does it:
#
#   tools/android_apk.sh deps          the Android toolchain (below), what is missing
#   tools/android_apk.sh build         deps, then the two native libraries and the APK
#                                      -> build/android/resistance.apk
#   tools/android_apk.sh install       the APK onto the device connected over USB
#   tools/android_apk.sh push-game     your decrypted executables and the disc's
#                                      PS3_GAME (about 18 GB) into the app's storage
#   tools/android_apk.sh push-saves    the Mac's dev_hdd0/dev_hdd1 (install data,
#                                      settings, saves) into the app: REPLACES the
#                                      device's saves
#   tools/android_apk.sh status        what is there, one "key value" per line
#
# It needs the Mac install first (tools/install.sh, the launcher's "Install the
# game"): the APK compiles the same lifted C the Mac build compiles, for arm64
# Android. The campaign is the v1.7 game.self when the Mac build has it
# (tools/rebuild.sh v17), else the 01.00 one (not yet tested on Android).
#
# Nothing from the game goes into this repository or any download: the APK is
# made here, from your disc, and stays on this Mac and your device.
#
# The Android toolchain goes into $RES_DEPS/android (RES_DEPS as
# tools/bootstrap_deps.sh), every download pinned and checked against its
# SHA-256, from the vendors' own servers:
#
#   Android NDK r30, build-tools 35.0.1, platform 35, platform-tools 37.0.3
#                  dl.google.com (the Android SDK's own repository); using them
#                  means accepting the Android Software Development Kit License
#                  Agreement (https://developer.android.com/studio/terms):
#                  RES_ANDROID_SDK_LICENSE=accept says you do
#   JDK 17         Eclipse Temurin (Adoptium), for javac, d8 and apksigner
#   SDL2 2.32.10, glslang 15.4.0 with the SPIRV-Tools and SPIRV-Headers
#                  commits its known_good.json names, FFmpeg 9.0.2 (built for
#                  Android: three decoders, shared, LGPL): sources
#
# Environment: RES_DEPS, BUILD_JOBS (parallel compiles, default 4),
# PS3_VFS_ROOT (the mounted disc, for push-game), ANDROID_SERIAL (which
# device, when more than one is connected).
set -e
setopt pipefail
umask 022
here=${0:A:h}
R=${here:h}
say() { print -r -- "==> $*"; }
fail() { print -u2 -r -- ""; print -u2 -r -- "ERROR: $*"; exit 1; }

cmd=${1:-build}
[ "$(uname -s)" = Darwin ] || fail "this is for macOS; this is $(uname -s)."
[ "$(uname -m)" = arm64 ] || fail "this is for Apple-silicon Macs (arm64); this Mac is $(uname -m)."

DEPS=${RES_DEPS:-$HOME/Library/Application Support/resistance-recomp/deps}
DEPS=${DEPS:a}
AD=$DEPS/android
DL=$AD/downloads STAMPS=$AD/.stamps LOGS=$AD/logs
SDK=$AD/sdk
NDK=$SDK/ndk/30.0.16248370
JDK=$AD/jdk/Contents/Home
SRC=$AD/src
FF=$AD/ffmpeg
APK=$R/build/android/resistance.apk
PKG=io.github.resistancerecomp

# ---- the pins ---------------------------------------------------------------
G=https://dl.google.com/android/repository
KG=https://github.com/KhronosGroup
typeset -A URL SHA
URL[ndk]=$G/android-ndk-r30-darwin.zip
SHA[ndk]=d125634de97b26deb1e1bb1a562f9d839aa5803d1784a1e414485f5ccbe6739f
URL[build-tools]=$G/build-tools_r35.0.1_macosx.zip
SHA[build-tools]=c01e4b763da96ae5ef67e8bdf2abc94fb6cb3e73a42209581feb6a7019a51b9c
URL[platform]=$G/platform-35_r02.zip
SHA[platform]=0988cacad01b38a18a47bac14a0695f246bc76c1b06c0eeb8eb0dc825ab0c8e0
URL[platform-tools]=$G/platform-tools_r37.0.3-darwin.zip
SHA[platform-tools]=df21339b9371fef9b19264404338dc686f59a88a1dce634b963da344909001d6
URL[jdk]=https://github.com/adoptium/temurin17-binaries/releases/download/jdk-17.0.21.1%2B2/OpenJDK17U-jdk_aarch64_mac_hotspot_17.0.21.1_2.tar.gz
SHA[jdk]=2a88ccb044a8fb00957be93245da6357c11b55717511509d147cbcc5d93b2109
URL[sdl2]=https://github.com/libsdl-org/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
SHA[sdl2]=5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165
URL[glslang]=$KG/glslang/archive/refs/tags/15.4.0.tar.gz
SHA[glslang]=b16c78e7604b9be9f546ee35ad8b6db6f39bbbbfb19e8d038b6fe2ea5bba4ff4
URL[spirv-tools]=$KG/SPIRV-Tools/archive/33e02568181e3312f49a3cf33df470bf96ef293a.tar.gz
SHA[spirv-tools]=44d1005880c583fc00a0fb41c839214c68214b000ea8dcb54d352732fee600ff
URL[spirv-headers]=$KG/SPIRV-Headers/archive/2a611a970fdbc41ac2e3e328802aed9985352dca.tar.gz
SHA[spirv-headers]=c2225a49c3d7efa5c4f4ce4a6b42081e6ea3daca376f3353d9d7c2722d77a28a
URL[ffmpeg]=https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz
SHA[ffmpeg]=8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e

# A component, its version (a changed pin installs it again) and the file that
# shows it is there.
COMPONENTS=(jdk ndk build-tools platform platform-tools sources ffmpeg)
typeset -A VER MARK
VER[jdk]=17.0.21.1+2;          MARK[jdk]=$JDK/bin/javac
VER[ndk]=30.0.16248370;        MARK[ndk]=$NDK/build/cmake/android.toolchain.cmake
VER[build-tools]=35.0.1;       MARK[build-tools]=$SDK/build-tools/35.0.1/apksigner
VER[platform]=35r2;            MARK[platform]=$SDK/platforms/android-35/android.jar
VER[platform-tools]=37.0.3;    MARK[platform-tools]=$SDK/platform-tools/adb
VER[sources]=sdl2-2.32.10+glslang-15.4.0; MARK[sources]=$SRC/glslang-15.4.0/External/spirv-tools/external/spirv-headers/include
VER[ffmpeg]=9.0.2-ndk30;       MARK[ffmpeg]=$FF/lib/libavcodec.so

installed() { [ "$(cat "$STAMPS/$1" 2>/dev/null)" = "$VER[$1]" ] && [ -e "$MARK[$1]" ]; }
deps_ready() { local c; for c in $COMPONENTS; do installed $c || return 1; done; }

# The campaign the APK runs: v1.7 when the Mac build lifted it, else 01.00.
RC=$R/recompiled/BCUS98107
if [ -f "$RC/game_module_v17/ppu_recomp.h" ] && [ -f "$R/port/spu_v17/spu_workloads.c" ] &&
   [ -f "$R/game/BCUS98107/modules_v17/game.elf" ]; then
    CAMPAIGN=v17 GAME_ELF=$R/game/BCUS98107/modules_v17/game.elf
else
    CAMPAIGN=100 GAME_ELF=$R/game/BCUS98107/modules/game.elf
fi

device() {   # the one connected device in "device" state, else fail
    local adb=$SDK/platform-tools/adb
    [ -x "$adb" ] || fail "no adb yet: build the APK first (it installs the Android tools)"
    local st; st=$("$adb" get-state 2>&1) || true
    case $st in
        device) ;;
        *unauthorized*) fail "the device has not allowed this Mac yet: unlock it and tap Allow on the USB debugging prompt, then try again" ;;
        *more\ than\ one*) fail "more than one Android device is connected: leave only one (or set ANDROID_SERIAL)" ;;
        *) fail "no Android device found over USB. Turn on Developer options > USB debugging on the device, connect it with a USB cable, allow this Mac, and try again" ;;
    esac
}

# ---- status -------------------------------------------------------------------
if [ "$cmd" = status ]; then
    deps_ready && print "deps ready" || print "deps missing"
    [ -f "$APK" ] && print "apk $APK" || print "apk none"
    print "campaign $CAMPAIGN"
    [ -f "$RC/ppu_recomp.h" ] && print "lift ready" || print "lift missing"
    if [ -x "$SDK/platform-tools/adb" ]; then
        st=$("$SDK/platform-tools/adb" get-state 2>&1 | tr -d '\r') || true
        case $st in device) print "device ready" ;; *unauthorized*) print "device unauthorized" ;; *) print "device none" ;; esac
        if [ "$st" = device ]; then
            "$SDK/platform-tools/adb" shell pm path $PKG >/dev/null 2>&1 && print "app installed" || print "app none"
        fi
    else
        print "device unknown"
    fi
    exit 0
fi

# ---- the toolchain --------------------------------------------------------------
fetch() {   # <key> -> $REPLY: the verified download
    local key=$1 url=$URL[$1] want=$SHA[$1]
    local f=$DL/$key-${url:t}
    REPLY=$f
    if [ -f "$f" ] && [ "$(shasum -a 256 "$f" | cut -d' ' -f1)" = "$want" ]; then return 0; fi
    print -r -- "    downloading ${url:t}"
    local ok=1
    /usr/bin/curl -fL -sS --retry 4 --retry-delay 3 --connect-timeout 30 -C - -o "$f.part" "$url" || ok=0
    if [ -f "$f.part" ] && [ "$(shasum -a 256 "$f.part" | cut -d' ' -f1)" = "$want" ]; then
        mv "$f.part" "$f"; return 0
    fi
    if (( ok )); then
        rm -f "$f.part"
        fail "the download of $key ($url) is not the expected file (SHA-256 mismatch). It was deleted; run this again. If it keeps happening, report it."
    fi
    fail "could not download $key from $url. Check the internet connection and run this again: it continues where it stopped."
}

unzip_into() {   # <zip> <top folder in the zip> <destination>
    local t=$AD/tmp/unzip
    rm -rf "$t"; mkdir -p "$t"
    /usr/bin/unzip -q -o "$1" -d "$t" || fail "could not unpack ${1:t} (a damaged download? delete it from $DL and run this again)"
    rm -rf "$3"; mkdir -p "${3:h}"
    mv "$t/$2" "$3"
    rm -rf "$t"
}

untar_into() {   # <archive> <destination>: its top folder dropped
    rm -rf "$2"; mkdir -p "$2"
    tar -xf "$1" -C "$2" --strip-components 1 || fail "could not unpack ${1:t} (a damaged download? delete it from $DL and run this again)"
}

do_jdk() {
    fetch jdk
    untar_into "$REPLY" "$AD/jdk"
    "$JDK/bin/java" -version >/dev/null 2>&1 || fail "the downloaded JDK does not run on this Mac"
}
do_ndk() { fetch ndk; unzip_into "$REPLY" android-ndk-r30 "$NDK"; }
do_build-tools() { fetch build-tools; unzip_into "$REPLY" android-15 "$SDK/build-tools/35.0.1"; }
do_platform() { fetch platform; unzip_into "$REPLY" android-35 "$SDK/platforms/android-35"; }
do_platform-tools() { fetch platform-tools; unzip_into "$REPLY" platform-tools "$SDK/platform-tools"; }
do_sources() {
    fetch sdl2; untar_into "$REPLY" "$SRC/SDL2-2.32.10"
    fetch glslang; untar_into "$REPLY" "$SRC/glslang-15.4.0"
    fetch spirv-tools; untar_into "$REPLY" "$SRC/glslang-15.4.0/External/spirv-tools"
    fetch spirv-headers; untar_into "$REPLY" "$SRC/glslang-15.4.0/External/spirv-tools/external/spirv-headers"
}
do_ffmpeg() {
    fetch ffmpeg
    # FFmpeg's configure breaks on a path with a space ("Application Support"):
    # it is built and installed through links without one.
    local w=${TMPDIR:-/tmp}/resistance-android-ffmpeg-$UID
    case $w in *' '*) w=/tmp/resistance-android-ffmpeg-$UID ;; esac
    rm -rf "$w"; mkdir -p "$w"
    untar_into "$REPLY" "$w/src"
    ln -sfn "$NDK" "$w/ndk"
    ln -sfn "$AD" "$w/ad"
    local T=$w/ndk/toolchains/llvm/prebuilt/darwin-x86_64
    ( cd "$w/src" && ./configure --prefix="$w/ad/ffmpeg" --target-os=android --arch=aarch64 --cpu=armv8-a \
        --enable-cross-compile --cc="$T/bin/aarch64-linux-android31-clang" --cxx="$T/bin/aarch64-linux-android31-clang++" \
        --ar="$T/bin/llvm-ar" --nm="$T/bin/llvm-nm" --ranlib="$T/bin/llvm-ranlib" --strip="$T/bin/llvm-strip" \
        --sysroot="$T/sysroot" --enable-shared --disable-static --enable-pic --disable-programs --disable-doc \
        --disable-everything --disable-network --disable-autodetect --disable-avformat --disable-avdevice \
        --disable-avfilter --disable-swscale --disable-swresample \
        --enable-decoder=h264 --enable-decoder=mpeg2video --enable-decoder=ac3 \
        --enable-parser=h264 --enable-parser=mpegvideo --enable-parser=ac3 \
        --extra-ldflags='-Wl,-z,max-page-size=16384' >"$LOGS/ffmpeg.log" 2>&1 &&
      make -j "${BUILD_JOBS:-4}" >>"$LOGS/ffmpeg.log" 2>&1 && make install >>"$LOGS/ffmpeg.log" 2>&1 ) ||
        { tail -n 30 "$LOGS/ffmpeg.log" >&2; rm -rf "$w"; fail "building FFmpeg for Android failed (the full log is $LOGS/ffmpeg.log)"; }
    rm -rf "$w"
}

ensure_deps() {
    deps_ready && { say "android-deps (the Android toolchain is installed)"; return 0; }
    [ "$RES_ANDROID_SDK_LICENSE" = accept ] ||
        fail "the Android SDK and NDK are used under the Android Software Development Kit License Agreement (https://developer.android.com/studio/terms). Read it, then accept it in the launcher (or run this with RES_ANDROID_SDK_LICENSE=accept)."
    mkdir -p "$DL" "$STAMPS" "$LOGS" "$SDK" "$SRC" || fail "cannot create $AD"
    local free_mb; free_mb=$(df -m "$DEPS" | awk 'NR==2 {print $4}')
    if ! deps_ready && [ -n "$free_mb" ] && (( free_mb < 8192 )); then
        fail "not enough free disk space: $((free_mb / 1024)) GB free, about 8 GB are needed for the Android toolchain (5 GB stay). Free some space and run this again."
    fi
    say "android-deps (the Android toolchain: NDK, SDK, JDK 17, SDL2, glslang, FFmpeg, into $AD)"
    local c
    for c in $COMPONENTS; do
        if installed $c; then print -r -- "    $c $VER[$c] (already installed)"; continue; fi
        print -r -- "    $c $VER[$c]"
        rm -f "$STAMPS/$c"
        do_$c
        [ -e "$MARK[$c]" ] || fail "$c was installed but $MARK[$c] is not there"
        print -r -- "$VER[$c]" >"$STAMPS/$c"
    done
    # the downloads are not needed any more (2 GB)
    rm -rf "$DL" "$AD/tmp"
}

# The run environment: the build tools of tools/bootstrap_deps.sh (CMake,
# Ninja, Python), the Android toolchain, and its adb first.
toolenv() {
    source "$here/env.sh"
    export ANDROID_HOME=$SDK ANDROID_NDK=$NDK JAVA_HOME=$JDK
    export RES_ANDROID_SRC=$SRC RES_FFMPEG=$FF PS3RECOMP_DIR=${PS3RECOMP_DIR:-$R/ps3recomp}
    export PATH=$SDK/platform-tools:$JDK/bin:$PATH
}

case $cmd in
deps)
    ensure_deps ;;
build)
    [ -f "$RC/ppu_recomp.h" ] || fail "the game is not installed on this Mac yet: run Install the game first (the APK compiles the same lifted code)"
    [ -f "$GAME_ELF" ] || fail "no $GAME_ELF: run Install the game first"
    [ -f "$R/ps3recomp/CMakeLists.txt" ] || fail "no toolkit in $R/ps3recomp: run Install the game first"
    free_gb=$(( $(df -k "$R" | awk 'NR==2 {print $4}') / 1024 / 1024 ))
    (( free_gb >= 10 )) || fail "not enough free disk space: $free_gb GB free, about 10 GB are needed for the two Android builds. Free some space and run this again."
    ensure_deps
    toolenv
    [ -n "$PY" ] || export PY=$(command -v python3.12 || command -v python3)
    "$here/setup_toolkit.sh" "$PS3RECOMP_DIR" >/dev/null
    say "android-eboot (the menus: libmain.so, the longest step)"
    "$R/android/build.sh" eboot || fail "the Android build of the menus failed (log: $R/build/android-eboot/build-last.log)"
    if [ $CAMPAIGN = v17 ]; then
        say "android-game (the v1.7 campaign: libgame.so)"
        "$R/android/build.sh" game || fail "the Android build of the campaign failed (log: $R/build/android-game/build-last.log)"
        export RES_ANDROID_GAME_BUILD=$R/build/android-game
    else
        say "android-game (the 01.00 campaign: libgame.so; the v1.7 one is not built on this Mac)"
        "$R/android/build.sh" game100 || fail "the Android build of the campaign failed (log: $R/build/android-game100/build-last.log)"
        export RES_ANDROID_GAME_BUILD=$R/build/android-game100
    fi
    say "android-apk (javac, d8, aapt2, zipalign, apksigner)"
    "$R/android/package_apk.sh" || fail "packing the APK failed"
    print -r -- $CAMPAIGN >"$R/build/android/campaign.txt"
    say "done: $APK" ;;
install)
    [ -f "$APK" ] || fail "no APK yet: build it first"
    toolenv; device
    say "android-install (the APK onto the device)"
    out=$(adb install -r -g "$APK" 2>&1) || {
        print -r -- "$out"
        case $out in
            *INSTALL_FAILED_UPDATE_INCOMPATIBLE*|*signatures\ do\ not\ match*)
                fail "the app on the device was signed on another computer. Uninstall Resistance from the device first (that deletes its saves and copied game: copy them again afterwards), then install again" ;;
            *INSUFFICIENT_STORAGE*)
                fail "not enough free space on the device for the app" ;;
            *) fail "adb install failed (on some devices: turn on Install via USB in Developer options)" ;;
        esac
    }
    print -r -- "$out"
    say "done" ;;
push-game)
    toolenv; device
    adb shell run-as $PKG true 2>/dev/null || fail "the app is not installed on the device: install the APK first"
    say "android-push (your decrypted executables and the disc, about 18 GB: this takes a while)"
    RES_GAME_ELF=$GAME_ELF "$R/android/push_data.sh" elf disc || fail "copying the game to the device failed"
    say "done" ;;
push-saves)
    toolenv; device
    adb shell run-as $PKG true 2>/dev/null || fail "the app is not installed on the device: install the APK first"
    say "android-push (the Mac's install data, settings and saves)"
    "$R/android/push_data.sh" data || fail "copying the saves to the device failed"
    say "done" ;;
*)
    fail "unknown command '$cmd' (deps, build, install, push-game, push-saves, status)" ;;
esac
