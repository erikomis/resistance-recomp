# Shared settings for the run scripts in tools/. Sourced, not run.
# Every value can be overridden from the environment.
#
#   RES_ROOT      this repository (default: the parent of tools/)
#   RES_BUILD     build directories (default: $RES_ROOT/build)
#                 $RES_BUILD/BCUS98107/ResistanceRecomp       the EBOOT build
#                 $RES_BUILD/BCUS98107_game/ResistanceRecomp  the game.self build
#                 $RES_BUILD/BCUS98107_game_v17/ResistanceRecomp  the v1.7 game.self
#                 build (optional, tools/v17/regen_v17.sh)
#                 $RES_BUILD/BCUS98107/Resistance             the window (launcher)
#                 (a build from before the rename, still named MyGameRecomp,
#                 is used when it is the only one there; rebuild to update it)
#   RES_GAME      decrypted executables (default: $RES_ROOT/game/BCUS98107)
#                 $RES_GAME/EBOOT.elf, $RES_GAME/modules/game.elf,
#                 $RES_GAME/modules_v17/game.elf (the v1.7 game.self, optional)
#   RES_GAME_VERSION  100 keeps the 01.00 campaign when the v1.7 build exists
#   RES_OUT       logs, frames, run directories (default: $RES_ROOT/out)
#   PS3_VFS_ROOT  your mounted disc (the folder holding PS3_GAME/); found
#                 under /Volumes by its title ID when unset
#   RES_DEPS      the build tools and libraries tools/bootstrap_deps.sh installs
#                 (default: ~/Library/Application Support/resistance-recomp/deps).
#                 When that folder is there its bin/ comes first on PATH, the
#                 build looks for SDL2, glslang and SPIRV-Cross there and only
#                 there (tools/rebuild.sh), and FFmpeg is taken from it; without
#                 it, Homebrew's are used.
#   PS3RECOMP_FFMPEG_AVCODEC / PS3RECOMP_FFMPEG_AVUTIL
#                 FFmpeg libraries for the video decoder (default: RES_DEPS's,
#                 else Homebrew's)
#   PY            Python 3 (default: the repository's .venv when it is there,
#                 else python3)
#   RES_SELF_KEYS the key file tools/fetch_keys.py writes and res_decrypt reads
#                 (default, macOS: ~/Library/Application Support/
#                 resistance-recomp/keys/self_keys.txt); PS3_KEYS uses your own
#                 scetool key file instead; RPCS3 the fallback decryptor
#
# The layout matters for more than these scripts: when the EBOOT exitspawns
# game.self, port/stubs.cpp execs the sibling build directory
# ($RES_BUILD/BCUS98107_game) with <repo>/game/BCUS98107/modules/game.elf,
# where <repo> is the parent of the build directory; when
# $RES_BUILD/BCUS98107_game_v17 and <repo>/game/BCUS98107/modules_v17/game.elf
# both exist it runs those instead (the v1.7 campaign) unless
# RES_GAME_VERSION=100. RES_SPAWN_BIN and RES_SPAWN_ELF override all of that.

RES_ROOT=${RES_ROOT:-${here:h}}
RES_BUILD=${RES_BUILD:-$RES_ROOT/build}
RES_GAME=${RES_GAME:-$RES_ROOT/game/BCUS98107}
RES_OUT=${RES_OUT:-$RES_ROOT/out}
RES_DEPS=${RES_DEPS:-$HOME/Library/Application Support/resistance-recomp/deps}
[ -d "$RES_DEPS/bin" ] && path=("$RES_DEPS/bin" ${path:#$RES_DEPS/bin})
export RES_DEPS
if [ -z "$PY" ]; then
    if [ -x "$RES_ROOT/.venv/bin/python" ]; then PY=$RES_ROOT/.venv/bin/python; else PY=python3; fi
fi
export PY
export RES_OUT; mkdir -p "$RES_OUT"

# res_brew_prefix -> Homebrew's prefix (/opt/homebrew when there is no brew).
# Never fails: nothing here needs Homebrew.
res_brew_prefix() {
    local p=$HOMEBREW_PREFIX
    if [ -z "$p" ] && command -v brew >/dev/null 2>&1; then
        p=$(brew --prefix 2>/dev/null) || p=
    fi
    print -r -- "${p:-/opt/homebrew}"
}

# res_deps_ready -> 0 when tools/bootstrap_deps.sh has installed everything
# (it writes manifest.txt last).
res_deps_ready() {
    [ -f "$RES_DEPS/manifest.txt" ] && [ -f "$RES_DEPS/include/libavcodec/avcodec.h" ]
}

# res_build_args -> $BUILD_ARGS, the CMake arguments for the libraries and the
# FFmpeg headers: tools/bootstrap_deps.sh's folder when it is complete, and
# nothing else (Homebrew's are kept out of the search, and pkg-config looks
# only there); without it, Homebrew's. SDL2 is linked by its absolute install
# name and FFmpeg is loaded at run time (the paths above, the launcher), so
# the game needs no DYLD_* variables either way.
res_build_args() {
    if res_deps_ready; then
        BUILD_ARGS=(-DPS3RECOMP_FFMPEG_INCLUDE_DIR="$RES_DEPS/include"
                    -DCMAKE_PREFIX_PATH="$RES_DEPS"
                    -DCMAKE_IGNORE_PREFIX_PATH="/opt/homebrew;/usr/local;/opt/local"
                    -DCMAKE_MAKE_PROGRAM="$RES_DEPS/bin/ninja")
        # The build's Python scripts need 3.10+. CMake's FindPython3 looks
        # in frameworks before PATH, and on a Mac with only the Command Line
        # Tools that finds their Python3.framework, 3.9: the HLE NID table
        # step then fails on `int | None`. Name the folder's Python instead.
        [ -x "$RES_DEPS/bin/python3.12" ] && BUILD_ARGS+=(-DPython3_EXECUTABLE="$RES_DEPS/bin/python3.12")
        export PKG_CONFIG_LIBDIR=$RES_DEPS/lib/pkgconfig
    else
        BUILD_ARGS=(-DPS3RECOMP_FFMPEG_INCLUDE_DIR="$(res_brew_prefix)/include")
    fi
}

# res_target eboot|game -> $B (binary) and $E (ELF)
res_target() {
    case ${1:-eboot} in
        eboot) B=$RES_BUILD/BCUS98107/ResistanceRecomp;      E=$RES_GAME/EBOOT.elf ;;
        game)  B=$RES_BUILD/BCUS98107_game/ResistanceRecomp; E=$RES_GAME/modules/game.elf ;;
        *) echo "unknown target '$1' (eboot or game)" >&2; return 1 ;;
    esac
    # An old build, from before the executable was renamed.
    [ ! -x "$B" ] && [ -x "${B:h}/MyGameRecomp" ] && B=${B:h}/MyGameRecomp
    [ -x "$B" ] || { echo "no build at $B (tools/rebuild.sh)" >&2; return 1; }
    [ -r "$E" ] || { echo "no $E (decrypt your disc's executables, see README)" >&2; return 1; }
}

# res_v17 -> 0 when the campaign will be the v1.7 game.self: its ELF and
# build are there (the build is made here when the lifted v1.7 code is) and
# RES_GAME_VERSION is not 100. Sets $CAMPAIGN to v1.7 or 01.00.
res_v17() {
    CAMPAIGN=01.00
    [ "$RES_GAME_VERSION" = 100 ] && return 1
    [ -r "$RES_GAME/modules_v17/game.elf" ] || return 1
    if [ ! -x "$RES_BUILD/BCUS98107_game_v17/ResistanceRecomp" ]; then
        [ -f "$RES_ROOT/recompiled/BCUS98107/game_module_v17/ppu_recomp.h" ] || return 1
        local steps=(build)
        [ -f "$RES_ROOT/port/spu_v17/spu_workloads.c" ] || steps=(spu build)
        echo "building the v1.7 campaign (tools/v17/regen_v17.sh ${steps[*]})..."
        "$RES_ROOT/tools/v17/regen_v17.sh" "${steps[@]}" >&2 || {
            echo "could not build the v1.7 campaign: the 01.00 one runs" >&2; return 1; }
    fi
    CAMPAIGN=v1.7
}

# res_update_files <play folder> -> 0 when the v1.7 update's patch_NN.bin
# files are in its USRDIR/data. The 01.00 EBOOT cannot run with the update's
# archives mounted (patch_04/06: it crashes loading the menu fonts; the
# others: it hangs at the exitspawn), and it mounts a patch_NN.psarc only
# when patch_NN.bin is beside it, so no .bin may be there.
res_update_files() {
    local f=("$1"/dev_hdd0/game/BCUS98107/USRDIR/data/patch_*.bin(N))
    (( ${#f} ))
}

# res_launcher -> $L, the program that owns the game window (target Resistance
# of the EBOOT build). A build configured before the target existed gets it
# here, in seconds. Run as: "$L" -- "$B" "$E". Without it the game opens its
# own window, which an exitspawn closes and reopens.
res_launcher() {
    L=$RES_BUILD/BCUS98107/Resistance
    [ -x "$L" ] && return 0
    echo "building the game window ($L)..."
    cmake --build "$RES_BUILD/BCUS98107" --target Resistance >&2 && [ -x "$L" ] && return 0
    echo "could not build $L (tools/rebuild.sh build)" >&2
    return 1
}

# The disc: PS3_VFS_ROOT, or the first mounted volume holding BCUS98107.
if [ -z "$PS3_VFS_ROOT" ]; then
    for d in /Volumes/*(N/); do
        if [ -f "$d/PS3_GAME/USRDIR/game.self" ] && grep -q BCUS98107 "$d/PS3_GAME/PARAM.SFO" 2>/dev/null; then
            PS3_VFS_ROOT=$d; break
        fi
    done
fi
res_disc() {
    [ -n "$PS3_VFS_ROOT" ] && [ -d "$PS3_VFS_ROOT/PS3_GAME" ] && return 0
    echo "disc not found: mount your BCUS98107 disc image and set PS3_VFS_ROOT to the folder holding PS3_GAME/" >&2
    return 1
}
export PS3_VFS_ROOT

# res_disc_encrypted -> 0 when the mounted disc's EBOOT.BIN is still
# disc-encrypted (Redump AES-128-CBC ISO: PARAM.SFO in region 0 is readable
# so hdiutil mounts it, but EBOOT.BIN does not begin with SCE\0 or \x7fELF).
res_disc_encrypted() {
    local eb="$PS3_VFS_ROOT/PS3_GAME/USRDIR/EBOOT.BIN"
    [ -r "$eb" ] || return 1
    local magic
    magic=$(LC_ALL=C od -An -tx1 -N4 "$eb" 2>/dev/null | tr -d ' \n')
    [ "$magic" != "53434500" ] && [ "$magic" != "7f454c46" ]
}

# res_iso_for_mount <mount_point> -> prints the backing .iso path via
# hdiutil info on macOS when $RES_DISC_IMAGE is not set.
res_iso_for_mount() {
    local mp=$1
    if [ -n "$RES_DISC_IMAGE" ] && [ -f "$RES_DISC_IMAGE" ]; then
        print -r -- "$RES_DISC_IMAGE"; return 0
    fi
    command -v hdiutil >/dev/null 2>&1 || return 1
    "$PY" -I - "$mp" <<'PY'
import os, plistlib, subprocess, sys
want = os.path.realpath(sys.argv[1])
raw = subprocess.check_output(['/usr/bin/hdiutil', 'info', '-plist'])
info = plistlib.loads(raw)
for img in info.get('images', []):
    ip = img.get('image-path', '')
    for ent in img.get('system-entities', []):
        mp = ent.get('mount-point', '')
        if mp and (mp == want or os.path.realpath(mp) == want):
            if ip: print(ip); sys.exit(0)
sys.exit(1)
PY
}

# res_ensure_decrypted_disc -> if PS3_VFS_ROOT points at a Redump-encrypted
# PS3 .iso, decrypt it automatically with tools/decrypt_iso.py (using the
# matching .dkey beside the .iso or $RES_ISO_DKEY), mount the decrypted image
# on macOS, and update PS3_VFS_ROOT.
res_ensure_decrypted_disc() {
    res_disc || return 1
    res_disc_encrypted || return 0
    local iso dec_dir dec_iso new_mp
    iso=$(res_iso_for_mount "$PS3_VFS_ROOT") || iso=
    if [ -z "$iso" ] || [ ! -f "$iso" ]; then
        echo "ERROR: $PS3_VFS_ROOT/PS3_GAME/USRDIR/EBOOT.BIN is still disc-encrypted (Redump ISO)," >&2
        echo "and the source .iso file could not be located. Decrypt your .iso first (or pass RES_DISC_IMAGE=<path.iso>)." >&2
        return 1
    fi
    dec_dir="${RES_DEC_ISO_DIR:-$HOME/Library/Application Support/resistance-recomp/disc}"
    dec_iso="$dec_dir/${${iso:t}:r}.decrypted.iso"
    if [ ! -f "$dec_iso" ] || ! "$PY" -I "$RES_ROOT/tools/decrypt_iso.py" --check "$dec_iso" >/dev/null 2>&1; then
        echo "==> decrypting PS3 disc image (${iso:t})"
        "$PY" -I "$RES_ROOT/tools/decrypt_iso.py" "$iso" -o "$dec_iso" || return 1
    else
        echo "==> using previously decrypted disc image ($dec_iso)"
    fi
    if command -v hdiutil >/dev/null 2>&1; then
        /usr/bin/hdiutil detach "$PS3_VFS_ROOT" >/dev/null 2>&1 || true
        new_mp=$("$PY" -I - "$dec_iso" <<'PY'
import plistlib, subprocess, sys
raw = subprocess.check_output(['/usr/bin/hdiutil', 'attach', '-readonly', '-plist', sys.argv[1]])
info = plistlib.loads(raw)
for ent in info.get('system-entities', []):
    mp = ent.get('mount-point', '')
    if mp: print(mp); sys.exit(0)
sys.exit(1)
PY
        ) || { echo "ERROR: could not mount decrypted image $dec_iso" >&2; return 1; }
        PS3_VFS_ROOT=$new_mp
        export PS3_VFS_ROOT
        echo "  mounted decrypted disc at $PS3_VFS_ROOT"
    fi
}

# res_rpcs3 -> prints the RPCS3 executable (RPCS3=<path>, ~/Applications,
# /Applications, or rpcs3 on PATH). Only a fallback for res_decrypt now.
res_rpcs3() {
    local c
    for c in "$RPCS3" ~/Applications/RPCS3.app/Contents/MacOS/rpcs3 \
             /Applications/RPCS3.app/Contents/MacOS/rpcs3 "$(command -v rpcs3)"; do
        [ -n "$c" ] && [ -x "$c" ] && { echo "$c"; return 0; }
    done
    return 1
}

# res_decrypt <SELF> <ELF> -> decrypts one of the game's executables.
#
# First with tools/decrypt_self.py, our own decryptor. Its keys are not in
# this repository: tools/fetch_keys.py downloads RPCS3's public key table
# (one source file, at a pinned commit, checked by its SHA-256) the first time
# and keeps the keys in a file of your own, outside the repository (macOS:
# ~/Library/Application Support/resistance-recomp/keys/self_keys.txt;
# RES_SELF_KEYS moves it, PS3_KEYS uses a scetool key file you already have).
# If that fails (no internet the first time, no pycryptodome in $PY) and
# RPCS3 is installed, rpcs3 --decrypt is tried instead, as before.
res_decrypt() {
    local src=$1 elf=$2 keys rp out
    mkdir -p "${elf:h}"
    echo "  decrypting ${src:t} -> $elf"
    keys=$PS3_KEYS
    # (the || keeps a failed download from ending a set -e caller here)
    [ -n "$keys" ] || keys=$("$PY" -I "$RES_ROOT/tools/fetch_keys.py") || keys=
    if [ -n "$keys" ] &&
       "$PY" -I "$RES_ROOT/tools/decrypt_self.py" "$src" -o "$elf" --keys "$keys" >/dev/null; then
        return 0
    fi
    rm -f "$elf"
    if ! rp=$(res_rpcs3); then
        echo "Could not decrypt ${src:t}: see the message above. The first time, this needs an internet" >&2
        echo "connection to download the decryption keys; connect and run the same command again." >&2
        echo "(Or install RPCS3, or put an already decrypted $elf there yourself.)" >&2
        return 1
    fi
    echo "  our decryptor did not work; trying RPCS3 ($rp)"
    # rpcs3 --decrypt writes <name>.elf beside the SELF it is given.
    if [ "${src:h:A}" != "${elf:h:A}" ]; then cp "$src" "${elf:h}/"; fi
    "$rp" --decrypt "${elf:h}/${src:t}" >/dev/null 2>&1 || true
    out=${elf:h}/${src:t:r}.elf
    [ -f "$out" ] && [ "$out" != "$elf" ] && mv "$out" "$elf"
    [ -f "$elf" ] || { echo "RPCS3 could not decrypt ${src:t} either (install the PS3 firmware in RPCS3 and try again)" >&2; return 1; }
}

# FFmpeg for cellVdec and cellAdec (built with -DPS3RECOMP_FFMPEG_RUNTIME=ON):
# RES_DEPS's when it has it, else Homebrew's.
if [ -z "$PS3RECOMP_FFMPEG_AVCODEC" ] || [ -z "$PS3RECOMP_FFMPEG_AVUTIL" ]; then
    if [ -e "$RES_DEPS/lib/libavcodec.dylib" ] && [ -e "$RES_DEPS/lib/libavutil.dylib" ]; then
        ff_lib=$RES_DEPS/lib
    else
        ff_lib=$(res_brew_prefix)/lib
    fi
    PS3RECOMP_FFMPEG_AVCODEC=${PS3RECOMP_FFMPEG_AVCODEC:-$ff_lib/libavcodec.dylib}
    PS3RECOMP_FFMPEG_AVUTIL=${PS3RECOMP_FFMPEG_AVUTIL:-$ff_lib/libavutil.dylib}
fi
export PS3RECOMP_FFMPEG_AVCODEC PS3RECOMP_FFMPEG_AVUTIL
