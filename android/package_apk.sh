#!/bin/zsh
# Packs build/android-eboot (libmain.so) and build/android-game (libgame.so)
# into a debug-signed APK, without Gradle (from the PES 2013 port). EXPERIMENTAL:
# javac (SDL's Java + this port's) -> d8 -> aapt2 link -> native libraries
# stored uncompressed -> zipalign (16 KB pages) -> apksigner.
#
#   android/package_apk.sh            writes build/android/resistance.apk
#   android/package_apk.sh --install  and installs it on the connected device
#   RES_ANDROID_GAME_BUILD=...  the campaign's build (default build/android-game, the v1.7
#                               one; tools/android_apk.sh passes build/android-game100 for 01.00)
#   RES_APK_PLACEHOLDER=1 ...   Java only, no native libraries: same package and key, so
#                               push_data.sh (run-as) can copy the game while the libraries build
#
# The APK carries no game data and no keys. It is signed with the standard
# Android debug key (~/.android/debug.keystore, made if missing), never a
# release key: never commit a keystore.
#
#   ANDROID_HOME   the Android SDK (build-tools, platforms/android-35 or newer);
#                  ANDROID_NDK as in build.sh; RES_FFMPEG as in build.sh;
#                  JAVA_HOME a JDK 17
export PATH=/opt/homebrew/bin:$PATH
here=${0:A:h}; R=${here:h}
SDK=${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$ANDROID_SDK}}
[ -z "$ANDROID_NDK" ] && ANDROID_NDK=${ANDROID_NDK_HOME:-$(print -l $SDK/ndk/*(N/) | tail -1)}
SRC=${RES_ANDROID_SRC:-$HOME/Android/src}
SDL2=$(print -l $SRC/SDL2-2.*(N/) | tail -1)
JAVA_HOME=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
export JAVA_HOME PATH=$JAVA_HOME/bin:$PATH
BT=$(print -l $SDK/build-tools/*(N/) | tail -1)
JAR=$(print -l $SDK/platforms/android-*/android.jar(N) | tail -1)
LLVM=$ANDROID_NDK/toolchains/llvm/prebuilt/darwin-x86_64
APP=$here/app
EB=$R/build/android-eboot GB=${RES_ANDROID_GAME_BUILD:-$R/build/android-game}
OUTD=$R/build/android

die() { print -u2 "package: $*"; exit 1; }
[ -n "$BT" ] && [ -f "$JAR" ] || die "no build-tools/platform in $SDK"
PH=${RES_APK_PLACEHOLDER:-}
if [ -z "$PH" ]; then
[ -f "$EB/port/libmain.so" ] || die "no $EB/port/libmain.so (android/build.sh eboot)"
[ -f "$EB/sdl2/libSDL2.so" ] || die "no libSDL2.so"
[ -f "$GB/port/libgame.so" ] || print -u2 "package: WARNING: no libgame.so yet (android/build.sh game): the campaign will not start"
fi

out=$OUTD/apk; rm -rf "$out"; mkdir -p "$out/classes" "$out/stage/lib/arm64-v8a"

echo "package: java"
javac -nowarn --release 11 -encoding UTF-8 -cp "$JAR" -d "$out/classes" \
    $SDL2/android-project/app/src/main/java/org/libsdl/app/*.java \
    $APP/java/io/github/resistancerecomp/*.java 2> "$out/javac.log" || { cat "$out/javac.log"; die "javac failed"; }
"$BT/d8" --release --min-api 31 --lib "$JAR" --output "$out/stage" $(find "$out/classes" -name '*.class') \
    || die "d8 failed"

RELEASE_MODE=0
DO_INSTALL=0
for arg in "$@"; do
    case "$arg" in
        --release) RELEASE_MODE=1 ;;
        --install) DO_INSTALL=1 ;;
    esac
done
VER=$(sed -n 's/.*android:versionName="\([^"]*\)".*/\1/p' "$APP/AndroidManifest.xml" | head -n 1)
[ -z "$VER" ] && VER="0.2.0"

echo "package: resources"
"$BT/aapt2" compile --dir "$APP/res" -o "$out/res.zip" || die "aapt2 compile failed"
AAPT_FLAGS=(--min-sdk-version 31 --target-sdk-version 35)
[ "$RELEASE_MODE" = "0" ] && AAPT_FLAGS+=(--debug-mode)
"$BT/aapt2" link -o "$out/base.apk" -I "$JAR" --manifest "$APP/AndroidManifest.xml" \
    "${AAPT_FLAGS[@]}" "$out/res.zip" || die "aapt2 link failed"

S=$out/stage/lib/arm64-v8a
if [ -n "$PH" ]; then
echo "package: PLACEHOLDER (no native libraries; it cannot run the game)"
else
echo "package: native libraries (stripped copies; the unstripped ones stay in the build dirs)"
"$LLVM/bin/llvm-strip" --strip-unneeded -o "$S/libmain.so" "$EB/port/libmain.so" || die "strip libmain.so failed"
[ -f "$GB/port/libgame.so" ] && { "$LLVM/bin/llvm-strip" --strip-unneeded -o "$S/libgame.so" "$GB/port/libgame.so" || die "strip libgame.so failed"; }
"$LLVM/bin/llvm-strip" --strip-unneeded -o "$S/libSDL2.so" "$EB/sdl2/libSDL2.so" || die "strip libSDL2.so failed"
cp "$LLVM/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" "$S/"
# FFmpeg (LGPL, shared): the movies (res_android.cpp points the runtime at these).
FF=${RES_FFMPEG:-}
for l in libavcodec.so libavutil.so; do
    if [ -f "$FF/lib/$l" ]; then "$LLVM/bin/llvm-strip" --strip-unneeded -o "$S/$l" "$FF/lib/$l"
    else print -u2 "package: WARNING: no $FF/lib/$l (RES_FFMPEG): the movies will not play"; fi
done
fi

cp "$out/base.apk" "$out/unaligned.apk"
( cd "$out/stage" && zip -q "$out/unaligned.apk" classes.dex && \
  { [ -n "$(ls lib/arm64-v8a)" ] && zip -q -0 -r "$out/unaligned.apk" lib || true; } ) \
    || die "zip failed"
"$BT/zipalign" -P 16 -f 4 "$out/unaligned.apk" "$out/aligned.apk" || die "zipalign failed"

if [ "$RELEASE_MODE" = "1" ]; then
    ks=${RES_ANDROID_KEYSTORE:-}
    alias=${RES_ANDROID_KEY_ALIAS:-resistance}
    kspass=${RES_ANDROID_KS_PASS:-}
    [ -n "$ks" ] && [ -f "$ks" ] || die "--release requires RES_ANDROID_KEYSTORE pointing to your release keystore"
    [ -n "$kspass" ] || die "--release requires RES_ANDROID_KS_PASS (e.g. env:VAR or file:/path)"
    apk=$OUTD/ResistanceRecomp-v${VER}-android-arm64.apk
    "$BT/apksigner" sign --ks "$ks" --ks-key-alias "$alias" --ks-pass "$kspass" --out "$apk" "$out/aligned.apk" \
        || die "apksigner release sign failed"
else
    ks=$HOME/.android/debug.keystore
    if [ ! -f "$ks" ]; then
        mkdir -p "$HOME/.android"
        keytool -genkeypair -keystore "$ks" -storepass android -keypass android -alias androiddebugkey \
            -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1 \
            || die "keytool failed"
    fi
    apk=$OUTD/resistance.apk
    "$BT/apksigner" sign --ks "$ks" --ks-pass pass:android --key-pass pass:android --out "$apk" "$out/aligned.apk" \
        || die "apksigner failed"
fi
"$BT/zipalign" -c -P 16 4 "$apk" || die "the APK is not 16 KB aligned"
echo "package: $apk ($(du -h "$apk" | cut -f1))"

if [ "$DO_INSTALL" = "1" ]; then
    adb install -r -g "$apk" || die "adb install failed"
    echo "package: installed io.github.resistancerecomp"
fi
