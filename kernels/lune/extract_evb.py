#!/usr/bin/env python3
"""Extract files embedded by Enigma Virtual Box (EVB) from a packed exe.

Usage: python3 extract_evb.py <packed.exe> [output_dir]
Default output_dir is <dir-of-exe>/patch (the emulator's patch overlay dir).

This release stores the virtual file table inside the `.enigma1` section:
a UTF-16LE file name is followed by `02 00 00`, a u32 payload size, file
metadata and finally the raw file bytes (the size is repeated right before
the data).  Only entries with a plausible/valid payload are extracted.
"""
import os
import re
import struct
import sys


def sections(data):
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise SystemExit("not a PE file")
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    opt = struct.unpack_from("<H", data, pe + 20)[0]
    off = pe + 24 + opt
    out = {}
    for i in range(nsec):
        s = off + 40 * i
        name = data[s:s + 8].split(b"\0")[0].decode("latin1")
        vsize, va, rsize, rptr = struct.unpack_from("<IIII", data, s + 8)
        out[name] = (rptr, rsize)
    return out


def looks_like_pac(buf):
    if len(buf) < 16:
        return False
    cnt, nl, doff = struct.unpack_from("<HBI", buf, 0)
    if not (0 < cnt < 4096 and 1 <= nl <= 64):
        return False
    if 7 + cnt * (nl + 12) > len(buf) or doff < 7 or doff > len(buf):
        return False
    nm = buf[7:7 + nl].split(b"\0")[0]
    return len(nm) >= 2 and all(0x20 <= c < 0x7F for c in nm)


def extract(exe_path, out_dir):
    data = open(exe_path, "rb").read()
    secs = sections(data)
    written = []
    # File table lives in the Enigma payload sections (.enigma1 / .enigma2)
    regions = []
    for name in (".enigma1", ".enigma2"):
        if name in secs:
            rp, rs = secs[name]
            regions.append((rp, min(len(data), rp + rs)))
    if not regions:
        raise SystemExit("no Enigma sections found")

    pat = re.compile(rb"(?:[\x20-\x7e]\x00){2,}\x00\x00")
    for rstart, rend in regions:
        blob = data[rstart:rend]
        for m in pat.finditer(blob):
            raw_name = m.group()[:-2]
            try:
                fname = raw_name.decode("utf-16le")
            except UnicodeDecodeError:
                continue
            if not fname or len(fname) > 120 or "/" in fname or "\\" in fname:
                continue
            name_start = rstart + m.start()
            e = rstart + m.end()          # just past UTF-16 NUL terminator
            if data[e:e + 3] != b"\x02\x00\x00":
                continue
            size = struct.unpack_from("<I", data, e + 3)[0]
            if size == 0 or size > 512 * 1024 * 1024:
                continue
            size_le = struct.pack("<I", size)
            cand = None
            # metadata is 58 bytes after the name; payload follows directly
            for pos in range(e + 4, min(rend, e + 256)):
                if data[pos:pos + 4] != size_le:
                    continue
                dstart = pos + 8
                if dstart + size > rend:
                    continue
                payload = data[dstart:dstart + size]
                if fname.lower().endswith(".pac") and not looks_like_pac(payload):
                    continue
                cand = (dstart, pos)
            if cand is None:
                continue
            dstart = cand[0]
            payload = data[dstart:dstart + size]
            os.makedirs(out_dir, exist_ok=True)
            dst = os.path.join(out_dir, fname)
            with open(dst, "wb") as f:
                f.write(payload)
            written.append((fname, size, dstart))
            print("[evb] %s -> %s (%d bytes @ 0x%x)" % (fname, dst, size, dstart))
    if not written:
        raise SystemExit("no embedded files extracted")
    return written


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    exe = os.path.abspath(sys.argv[1])
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(exe), "patch")
    extract(exe, out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
