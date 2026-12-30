#!/bin/zsh
# Copies the owner's own game into the Android app's internal storage over adb,
# streamed as tar straight from the mounted ISO (nothing is staged on the Mac's
# disk). Needs the debug APK installed (run-as). From the PES 2013 port.
#
#   android/push_data.sh          elf data disc
#   parts: elf    the decrypted EBOOT.elf and v1.7 game.elf
#          data   the Mac's dev_hdd0/dev_hdd1 and saves (install, settings, saves)
#          disc   PS3_GAME from the ISO (~18 GB)
#
# The EBOOT is the 01.00 one (game/BCUS98107/EBOOT.elf) and the campaign the
# v1.7 game.self (game/BCUS98107/modules_v17/game.elf, tools/v17/regen_v17.sh):
# the same decrypted files the Mac build lifted. RES_GAME, RES_GAME_ELF (the
# campaign's ELF; tools/android_apk.sh passes the 01.00 one when the Mac build
# has no v1.7), RES_ISO and RES_MOUNT (else PS3_VFS_ROOT, the mounted disc the
# launcher found) override where they are read from.
#
# Layout on the device: see port/res_android.cpp.
export PATH=/opt/homebrew/bin:$PATH
here=${0:A:h}; R=${here:h}
PKG=io.github.resistancerecomp
G=${RES_GAME:-$R/game/BCUS98107}
DATA="$HOME/Library/Application Support/resistance-recomp"
ISO=${RES_ISO:-$(print -l $R/*.iso(N) | head -1)}
MNT=${RES_MOUNT:-${PS3_VFS_ROOT:-/Volumes/RESISTANCE_1}}
parts=(${@:-elf data disc})

die() { print -u2 "push: $*"; exit 1; }
adb get-state >/dev/null 2>&1 || die "no device on adb (USB debugging, then Allow)"
adb shell run-as $PKG true 2>/dev/null || die "$PKG is not installed as a debug APK (android/package_apk.sh --install)"

on_dev() { adb shell run-as $PKG sh -c "'$1'"; }
send() {   # tar from a host directory into files/<dest> on the device
    local from=$1 dest=$2; shift 2
    echo "push: $from -> files/$dest ($*)"
    on_dev "mkdir -p files/$dest"
    python3 -I "$here/tar_stream.py" "$from" "$@" \
        | adb exec-in run-as $PKG sh -c "tar -xf - -C files/$dest" || die "copy of $from failed"
}

free_kb=$(adb shell df -k /data | awk 'NR==2{print $4}')
echo "push: device has $((free_kb / 1024 / 1024)) GB free in /data"

for p in $parts; do
    case $p in
    elf)
        tmp=$(mktemp -d); cp "$G/EBOOT.elf" "$tmp/EBOOT.elf"; cp "${RES_GAME_ELF:-$G/modules_v17/game.elf}" "$tmp/game.elf"
        send "$tmp" elf EBOOT.elf game.elf; rm -rf "$tmp" ;;
    data)
        [ -d "$DATA/dev_hdd0" ] && send "$DATA" . dev_hdd0 dev_hdd1
        [ -d "$DATA/gamedata/dev_hdd0" ] && send "$DATA/gamedata" . dev_hdd0
        true ;;
    disc)
        if [ ! -d "$MNT/PS3_GAME" ]; then
            [ -f "$ISO" ] || die "no ISO (RES_ISO=...)"
            hdiutil attach -readonly "$ISO" >/dev/null || die "mount failed"
        fi
        [ -d "$MNT/PS3_GAME" ] || die "the ISO did not mount at $MNT (RES_MOUNT=...)"
        if [ -f "$R/tools/env.sh" ]; then
            PS3_VFS_ROOT=$MNT RES_DISC_IMAGE=${RES_DISC_IMAGE:-$ISO}
            export PS3_VFS_ROOT RES_DISC_IMAGE
            source "$R/tools/env.sh"
            res_ensure_decrypted_disc || die "disc is encrypted and could not be decrypted"
            MNT=$PS3_VFS_ROOT
        fi
        need=$(du -sk "$MNT/PS3_GAME" | cut -f1)
        [ "$free_kb" -gt $((need + 4*1024*1024)) ] || die "not enough space on the device for the disc"
        items=(PS3_GAME); [ -f "$MNT/PS3_DISC.SFB" ] && items+=(PS3_DISC.SFB)
        send "$MNT" disc $items ;;
    *) die "unknown part $p (elf data disc)" ;;
    esac
done
on_dev "du -sh files/* 2>/dev/null"
