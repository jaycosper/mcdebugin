#!/usr/bin/env python3
"""Write (or list) a McDebugin field update package, MCDEBUG.UPD (pod/docs/fw-update.md §4).

    tools/make_update_pkg.py -o MCDEBUG.UPD \
        --console _build/target/console.bin \
        --pod <pod>/fw/efinix/outflow/pod_t20_app.bin
    tools/make_update_pkg.py --list MCDEBUG.UPD

The console entry's version and git id come from the build's generated/mcd_version.h next to the
binary (--console-version-header to give another). The pod entry's come from the manifest the pod
build writes next to its image (<name>_app.json, from make_flash_image.py); its length and CRC are
checked against the image. Either entry may be left out. Copy the file to the root of the microSD.

Layout (little-endian): "MCDUPD01", format 1, entry count n, n 32-byte entries (type, target,
version, git id, offset, length, CRC, 0), payloads, CRC of everything before the last 4 bytes.
CRCs are CRC-32/MPEG-2 over bytes, each byte MSB first (the pod's image CRC).
"""
import argparse
import json
import re
import struct
import sys
from pathlib import Path

MAGIC = b"MCDUPD01"
FORMAT = 1
TYPE_CONSOLE, TYPE_POD = 1, 2
TYPE_NAMES = {TYPE_CONSOLE: "console", TYPE_POD: "pod"}


def _table():
    t = []
    for i in range(256):
        c = i << 24
        for _ in range(8):
            c = ((c << 1) ^ 0x04C11DB7) if c & 0x80000000 else (c << 1)
        t.append(c & 0xFFFFFFFF)
    return t


_T = _table()


def crc32_mpeg2(data, crc=0xFFFFFFFF):
    for b in data:
        crc = ((crc << 8) & 0xFFFFFFFF) ^ _T[(crc >> 24) ^ b]
    return crc


def version_word(text):
    maj, mnr, pat = (int(x) for x in text.split("."))
    return maj << 16 | mnr << 8 | pat


def version_text(w):
    return f"{w >> 16 & 0xFF}.{w >> 8 & 0xFF}.{w & 0xFF}"


def console_entry(path, header):
    hdr = Path(header) if header else Path(path).parent / "generated" / "mcd_version.h"
    text = hdr.read_text()
    get = lambda k: int(re.search(rf"#define {k} (0x[0-9a-fA-F]+|\d+)u", text).group(1), 0)
    ver = get("MCD_FW_VERSION_MAJOR") << 16 | get("MCD_FW_VERSION_MINOR") << 8 | get("MCD_FW_VERSION_PATCH")
    return (TYPE_CONSOLE, 0, ver, get("MCD_GIT_ID"), Path(path).read_bytes())


def pod_entry(path, manifest):
    data = Path(path).read_bytes()
    mpath = Path(manifest) if manifest else Path(path).with_suffix(".json")
    m = json.loads(mpath.read_text())
    if m["length"] != len(data):
        sys.exit(f"{path}: {len(data)} bytes, manifest says {m['length']}")
    if int(m["crc32_mpeg2"], 16) != crc32_mpeg2(data):
        sys.exit(f"{path}: CRC does not match the manifest")
    return (TYPE_POD, int(m["pod_type"]), version_word(m["fw_version"]), int(m["git_id"], 16), data)


def build(entries):
    n = len(entries)
    off = 16 + 32 * n
    table, payload = b"", b""
    for typ, target, ver, git, data in entries:
        table += struct.pack("<8I", typ, target, ver, git, off, len(data), crc32_mpeg2(data), 0)
        payload += data
        off += len(data)
    body = MAGIC + struct.pack("<II", FORMAT, n) + table + payload
    return body + struct.pack("<I", crc32_mpeg2(body))


def list_pkg(path):
    raw = Path(path).read_bytes()
    if raw[:8] != MAGIC:
        sys.exit(f"{path}: not an update package")
    fmt, n = struct.unpack_from("<II", raw, 8)
    ok = struct.unpack_from("<I", raw, len(raw) - 4)[0] == crc32_mpeg2(raw[:-4])
    print(f"{path}: format {fmt}, {n} entries, {len(raw)} bytes, file CRC {'ok' if ok else 'BAD'}")
    for i in range(n):
        typ, target, ver, git, off, length, crc, _ = struct.unpack_from("<8I", raw, 16 + 32 * i)
        good = crc32_mpeg2(raw[off:off + length]) == crc
        state = "-dirty" if git & 0xF else ""
        print(f"  {TYPE_NAMES.get(typ, typ)} target {target}: v{version_text(ver)} "
              f"git {git >> 4:07x}{state}, {length} bytes at {off}, CRC 0x{crc:08X} "
              f"{'ok' if good else 'BAD'}")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("-o", "--output", help="package to write (MCDEBUG.UPD)")
    ap.add_argument("--console", help="console firmware binary (console.bin)")
    ap.add_argument("--console-version-header", help="mcd_version.h of that build")
    ap.add_argument("--pod", action="append", default=[], help="pod application image (*_app.bin)")
    ap.add_argument("--pod-manifest", action="append", default=[], help="its manifest (default: <image>.json)")
    ap.add_argument("--list", metavar="PKG", help="list a package and check its CRCs")
    a = ap.parse_args()
    if a.list:
        sys.exit(0 if list_pkg(a.list) else 1)
    if not a.output or not (a.console or a.pod):
        ap.error("give -o and at least one of --console / --pod")
    entries = []
    if a.console:
        entries.append(console_entry(a.console, a.console_version_header))
    for i, p in enumerate(a.pod):
        entries.append(pod_entry(p, a.pod_manifest[i] if i < len(a.pod_manifest) else None))
    Path(a.output).write_bytes(build(entries))
    list_pkg(a.output)


if __name__ == "__main__":
    main()
