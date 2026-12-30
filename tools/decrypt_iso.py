#!/usr/bin/env python3
"""decrypt_iso.py -- detect and decrypt a Redump-encrypted PS3 .iso using its .dkey.

    python3 decrypt_iso.py --check DISC.iso          # exit 0 decrypted, 2 encrypted, 1 error
    python3 decrypt_iso.py --find-key DISC.iso       # print matching .dkey path if found
    python3 decrypt_iso.py DISC.iso -o OUT.iso [--dkey KEYFILE_OR_32HEX]
    python3 decrypt_iso.py --selftest                # synthetic round trip, no keys

No keys are stored in this repository. A Redump PS3 disc dump encrypts the
disc's data regions sector-by-sector with AES-128-CBC using the disc's 16-byte
key (.dkey) and big-endian sector LBA as IV, leaving region 0 (the ISO 9660
directory table and PARAM.SFO) unencrypted. Because PARAM.SFO is readable,
mounting an encrypted .iso appears to succeed until EBOOT.BIN is read.

This tool verifies the key against EBOOT.BIN's first sector (expecting SCE\\0)
before writing the output image, then streams the decryption in 4 MB chunks.
"""
from __future__ import annotations

import argparse
import os
import struct
import sys
import tempfile

try:
    from Crypto.Cipher import AES
except ImportError:
    AES = None

SECTOR_SIZE = 2048
CHUNK_SECTORS = 2048  # 4 MB per streaming read/write
SCE_MAGICS = (b'SCE\x00', b'\x7fELF')


class IsoError(Exception):
    pass


def _need_aes():
    if AES is None:
        raise IsoError('pycryptodome is not installed (pip install pycryptodome)')


def iso_find_file(f, parts):
    """Locate a file inside an ISO 9660 image by path parts (case-insensitive,
    ignoring ';1' version suffixes). Returns (lba, size) or None."""
    f.seek(16 * SECTOR_SIZE)
    pvd = f.read(SECTOR_SIZE)
    if len(pvd) < SECTOR_SIZE or pvd[0:6] != b'\x01CD001':
        return None
    lba = struct.unpack_from('<I', pvd, 158)[0]
    size = struct.unpack_from('<I', pvd, 166)[0]

    for idx, want in enumerate(parts):
        want_u = want.upper()
        f.seek(lba * SECTOR_SIZE)
        data = f.read(size)
        if len(data) < size:
            return None
        off = 0
        found = None
        while off < len(data):
            rl = data[off]
            if rl == 0:
                next_sec = ((off // SECTOR_SIZE) + 1) * SECTOR_SIZE
                if next_sec >= len(data):
                    break
                off = next_sec
                continue
            if off + 33 > len(data):
                break
            flba = struct.unpack_from('<I', data, off + 2)[0]
            fsz = struct.unpack_from('<I', data, off + 10)[0]
            flags = data[off + 25]
            nlen = data[off + 32]
            raw_name = data[off + 33:off + 33 + nlen]
            name = raw_name.decode('latin1').split(';', 1)[0].upper()
            if name == want_u:
                is_dir = (flags & 0x02) != 0
                if idx < len(parts) - 1 and not is_dir:
                    return None
                found = (flba, fsz)
                break
            off += rl
        if found is None:
            return None
        lba, size = found
    return lba, size


def parse_encrypted_spans(sector0, total_sectors):
    """Parse the PS3 sector-0 unencrypted region table and return sorted
    inclusive (start_lba, end_lba) tuples for the ENCRYPTED gaps."""
    if len(sector0) < 16:
        return []
    nreg, zero = struct.unpack_from('>II', sector0, 0)
    if zero != 0 or nreg == 0 or nreg > 250 or 8 + nreg * 8 > len(sector0):
        return []
    unenc = []
    for i in range(nreg):
        a, b = struct.unpack_from('>II', sector0, 8 + i * 8)
        if a > b or b >= total_sectors:
            return []
        if unenc and a <= unenc[-1][1]:
            return []
        unenc.append((a, b))
    enc = []
    for i in range(len(unenc) - 1):
        s = unenc[i][1] + 1
        e = unenc[i + 1][0] - 1
        if s <= e:
            enc.append((s, e))
    if unenc and unenc[-1][1] + 1 < total_sectors:
        enc.append((unenc[-1][1] + 1, total_sectors - 1))
    return enc


def lba_in_spans(lba, spans):
    for a, b in spans:
        if a <= lba <= b:
            return True
    return False


def inspect_iso(path):
    """Return (encrypted: bool, eboot_lba: int, enc_spans: list[(a,b)], total_sectors: int)."""
    if not os.path.isfile(path):
        raise IsoError(f'{path}: no such file')
    sz = os.path.getsize(path)
    total_sectors = sz // SECTOR_SIZE
    if total_sectors < 20:
        raise IsoError(f'{path}: too small to be a PS3 disc image')
    with open(path, 'rb') as f:
        s0 = f.read(SECTOR_SIZE)
        eboot = iso_find_file(f, ['PS3_GAME', 'USRDIR', 'EBOOT.BIN'])
        if eboot is None:
            raise IsoError(f'{path}: PS3_GAME/USRDIR/EBOOT.BIN not found in ISO 9660 tree')
        eboot_lba, _ = eboot
        f.seek(eboot_lba * SECTOR_SIZE)
        magic = f.read(4)
    spans = parse_encrypted_spans(s0, total_sectors)
    if magic in SCE_MAGICS:
        return False, eboot_lba, spans, total_sectors
    if not spans or not lba_in_spans(eboot_lba, spans):
        raise IsoError(f'{path}: EBOOT.BIN has unexpected header {magic.hex()} and no PS3 encryption region table')
    return True, eboot_lba, spans, total_sectors


def find_dkey(iso_path):
    """Find a matching .dkey / .key file beside `iso_path` (or $RES_ISO_DKEY)."""
    env_key = os.environ.get('RES_ISO_DKEY', '').strip()
    if env_key:
        return env_key
    stem, _ = os.path.splitext(iso_path)
    candidates = [
        stem + '.dkey',
        iso_path + '.dkey',
        stem + '.DKEY',
        iso_path + '.DKEY',
        stem + '.key',
        iso_path + '.key',
    ]
    for c in candidates:
        if os.path.isfile(c):
            return c
    folder = os.path.dirname(os.path.abspath(iso_path))
    try:
        dkeys = sorted(
            os.path.join(folder, n) for n in os.listdir(folder)
            if n.lower().endswith('.dkey') and os.path.isfile(os.path.join(folder, n))
        )
    except OSError:
        dkeys = []
    if len(dkeys) == 1:
        return dkeys[0]
    return None


def load_dkey(spec):
    """Load a 16-byte disc key from a .dkey/.key file or a 32-char hex string."""
    if not spec:
        raise IsoError('no .dkey file found beside the .iso')
    if os.path.isfile(spec):
        with open(spec, 'rb') as f:
            raw = f.read(512)
        if len(raw) == 16:
            return raw
        text = raw.decode('utf-8', 'replace').strip()
        for line in text.splitlines():
            line = line.split('#', 1)[0].strip().replace(' ', '').replace('-', '')
            if len(line) == 32:
                try:
                    return bytes.fromhex(line)
                except ValueError:
                    pass
        raise IsoError(f'{spec}: expected 32 hex characters or 16 raw bytes')
    cleaned = spec.strip().replace(' ', '').replace('-', '')
    if len(cleaned) == 32:
        try:
            return bytes.fromhex(cleaned)
        except ValueError:
            pass
    raise IsoError(f'{spec}: not a readable .dkey file or 32-hex-character key')


def decrypt_sector(key, lba, data):
    _need_aes()
    iv = struct.pack('>12xI', lba)
    return AES.new(key, AES.MODE_CBC, iv).decrypt(data)


def decrypt_iso(src_path, dst_path, dkey_spec=None, log=None):
    if log is None:
        log = lambda m: print(m, file=sys.stderr, flush=True)
    encrypted, eboot_lba, spans, total_sectors = inspect_iso(src_path)
    if not encrypted:
        log(f'  {os.path.basename(src_path)} is already decrypted')
        return False

    _need_aes()
    if not dkey_spec:
        dkey_spec = find_dkey(src_path)
    if not dkey_spec:
        raise IsoError(
            f'{os.path.basename(src_path)} is an encrypted PS3 disc image (Redump format), '
            'and no .dkey file was found beside it.\n'
            'Place the matching .dkey file in the same folder as the .iso (or set RES_ISO_DKEY), '
            'or decrypt the .iso first with PS3Dec.'
        )
    key = load_dkey(dkey_spec)

    # Verify the key on EBOOT.BIN's first sector before writing gigabytes.
    with open(src_path, 'rb') as f:
        f.seek(eboot_lba * SECTOR_SIZE)
        sec = f.read(SECTOR_SIZE)
    if len(sec) != SECTOR_SIZE:
        raise IsoError(f'{src_path}: truncated at EBOOT.BIN sector {eboot_lba}')
    probe = decrypt_sector(key, eboot_lba, sec)
    if probe[:4] not in SCE_MAGICS:
        raise IsoError(
            f'the disc key ({os.path.basename(dkey_spec) if os.path.isfile(dkey_spec) else "given key"}) '
            'did not decrypt EBOOT.BIN (wrong .dkey for this ISO?)'
        )

    dst_dir = os.path.dirname(os.path.abspath(dst_path))
    os.makedirs(dst_dir, exist_ok=True)
    tmp_path = dst_path + '.tmp'
    log(f'  decrypting {os.path.basename(src_path)} ({total_sectors * SECTOR_SIZE / (1024**3):.2f} GB) -> {dst_path}')

    # Build contiguous (start, end, is_encrypted) run list covering all sectors.
    runs = []
    cur = 0
    for a, b in spans:
        if cur < a:
            runs.append((cur, a - 1, False))
        runs.append((a, b, True))
        cur = b + 1
    if cur < total_sectors:
        runs.append((cur, total_sectors - 1, False))

    done_sectors = 0
    last_pct = -1
    try:
        with open(src_path, 'rb') as fin, open(tmp_path, 'wb') as fout:
            for r_start, r_end, is_enc in runs:
                lba = r_start
                while lba <= r_end:
                    n = min(CHUNK_SECTORS, r_end - lba + 1)
                    buf = fin.read(n * SECTOR_SIZE)
                    if len(buf) != n * SECTOR_SIZE:
                        raise IsoError(f'{src_path}: unexpected EOF at sector {lba}')
                    if not is_enc:
                        fout.write(buf)
                    else:
                        out = bytearray(len(buf))
                        mv = memoryview(buf)
                        for i in range(n):
                            off = i * SECTOR_SIZE
                            iv = struct.pack('>12xI', lba + i)
                            out[off:off + SECTOR_SIZE] = AES.new(key, AES.MODE_CBC, iv).decrypt(mv[off:off + SECTOR_SIZE])
                        fout.write(out)
                    lba += n
                    done_sectors += n
                    pct = (done_sectors * 100) // total_sectors
                    if pct >= last_pct + 5 or pct == 100:
                        last_pct = pct
                        log(f'  decrypting ISO: {pct}%')
            # Copy any trailing bytes if image size wasn't a multiple of 2048.
            tail = fin.read()
            if tail:
                fout.write(tail)
        os.replace(tmp_path, dst_path)
    except Exception:
        try:
            os.unlink(tmp_path)
        except OSError:
            pass
        raise

    enc_after, _, _, _ = inspect_iso(dst_path)
    if enc_after:
        raise IsoError(f'{dst_path}: output still appears encrypted after decryption')
    log(f'  ISO decrypted and verified: {dst_path}')
    return True


def _dir_rec(name_bytes, lba, size, is_dir):
    nlen = len(name_bytes)
    rlen = 33 + nlen + (1 if (33 + nlen) & 1 else 0)
    rec = bytearray(rlen)
    rec[0] = rlen
    struct.pack_into('<I', rec, 2, lba)
    struct.pack_into('>I', rec, 6, lba)
    struct.pack_into('<I', rec, 10, size)
    struct.pack_into('>I', rec, 14, size)
    rec[25] = 0x02 if is_dir else 0x00
    rec[32] = nlen
    rec[33:33 + nlen] = name_bytes
    return bytes(rec)


def selftest():
    _need_aes()
    total_sectors = 40
    # Unencrypted: 0..19 (ISO9660 + PARAM.SFO) and 32..39; Encrypted: 20..31 (EBOOT.BIN at LBA 20).
    plain = bytearray(total_sectors * SECTOR_SIZE)
    struct.pack_into('>IIIIII', plain, 0, 2, 0, 0, 19, 32, 39)
    # PVD at sector 16: root directory at LBA 17
    pvd_off = 16 * SECTOR_SIZE
    plain[pvd_off:pvd_off + 6] = b'\x01CD001'
    root_dir = _dir_rec(b'PS3_GAME', 18, SECTOR_SIZE, True)
    struct.pack_into('<I', plain, pvd_off + 158, 17)
    struct.pack_into('<I', plain, pvd_off + 166, len(root_dir))
    plain[17 * SECTOR_SIZE:17 * SECTOR_SIZE + len(root_dir)] = root_dir
    ps3_game_dir = _dir_rec(b'USRDIR', 19, SECTOR_SIZE, True)
    plain[18 * SECTOR_SIZE:18 * SECTOR_SIZE + len(ps3_game_dir)] = ps3_game_dir
    usrdir = _dir_rec(b'EBOOT.BIN;1', 20, 4096, False)
    plain[19 * SECTOR_SIZE:19 * SECTOR_SIZE + len(usrdir)] = usrdir
    # Plain EBOOT.BIN starts with SCE\0 at LBA 20..21
    plain[20 * SECTOR_SIZE:20 * SECTOR_SIZE + 8] = b'SCE\x00\x00\x00\x00\x02'
    plain[21 * SECTOR_SIZE:21 * SECTOR_SIZE + 16] = b'TEST_PAYLOAD_123'

    key = bytes.fromhex('00112233445566778899aabbccddeeff')
    enc = bytearray(plain)
    for lba in range(20, 32):
        off = lba * SECTOR_SIZE
        iv = struct.pack('>12xI', lba)
        enc[off:off + SECTOR_SIZE] = AES.new(key, AES.MODE_CBC, iv).encrypt(bytes(plain[off:off + SECTOR_SIZE]))

    with tempfile.TemporaryDirectory() as td:
        iso_in = os.path.join(td, 'disc.iso')
        dkey_f = os.path.join(td, 'disc.dkey')
        iso_out = os.path.join(td, 'disc.decrypted.iso')
        with open(iso_in, 'wb') as f:
            f.write(enc)
        with open(dkey_f, 'w') as f:
            f.write(key.hex() + '\n')

        assert find_dkey(iso_in) == dkey_f
        is_enc, eboot_lba, spans, nsec = inspect_iso(iso_in)
        assert is_enc and eboot_lba == 20 and spans == [(20, 31)] and nsec == total_sectors

        # Wrong key must fail fast before writing output.
        try:
            decrypt_iso(iso_in, iso_out, dkey_spec='ff' * 16, log=lambda _: None)
            raise AssertionError('wrong key should have failed')
        except IsoError:
            assert not os.path.exists(iso_out)

        assert decrypt_iso(iso_in, iso_out, log=lambda _: None) is True
        with open(iso_out, 'rb') as f:
            got = f.read()
        assert got == bytes(plain), 'decrypted ISO mismatch'
        assert inspect_iso(iso_out)[0] is False
    print('decrypt_iso selftest ok')


def main():
    ap = argparse.ArgumentParser(description='Detect and decrypt a Redump-encrypted PS3 .iso.')
    ap.add_argument('iso', nargs='?', help='input PS3 .iso file')
    ap.add_argument('-o', '--out', help='output decrypted .iso path')
    ap.add_argument('--dkey', help='path to .dkey/.key file or 32-hex-char disc key')
    ap.add_argument('--check', action='store_true', help='exit 0 if decrypted, 2 if encrypted, 1 on error')
    ap.add_argument('--find-key', action='store_true', help='print matching .dkey path if found')
    ap.add_argument('--selftest', action='store_true', help='run synthetic round-trip self-test')
    args = ap.parse_args()

    try:
        if args.selftest:
            selftest()
            return 0
        if not args.iso:
            ap.error('iso path is required (or pass --selftest)')
        if args.find_key:
            k = find_dkey(args.iso)
            if k:
                print(k)
                return 0
            return 1
        if args.check:
            enc, _, _, _ = inspect_iso(args.iso)
            return 2 if enc else 0
        if not args.out:
            ap.error('-o/--out is required when decrypting')
        decrypt_iso(args.iso, args.out, dkey_spec=args.dkey)
        return 0
    except IsoError as e:
        print(f'error: {e}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    sys.exit(main())
