#!/usr/bin/env python3
"""Build the pod's flash images from the golden and application bitstreams (pod/docs/fw-update.md).

    make_flash_image.py [--board pod|t20dk]

Needs Efinity (EFINITY_HOME) for its image merger, and both builds done first:
    run.sh && run.sh --design golden && make_flash_image.py          (the pod; --board t20dk for the kit)

The Efinity Programmer's "Remote Update Flash Image" combination (multi_image_merger.py
-m selectable_flash_image -t internal) puts the golden image at 0 and the application at the slot
base, and writes the image address table and the remote-update enable into the header of every
image. So the field image is cut from the merged file, not taken from the application build.

Outputs in outflow/:
  <name>_flash.hex   factory image for the whole flash (Efinity hex, one byte per line): golden,
                     application and commit record. Program it with the Efinity Programmer (SPI
                     active, or JTAG bridge) at bring-up.
  <name>_app.bin     field image: the application slot content, written by the console with
                     FW_ERASE / FW_WRITE and committed with FW_COMMIT (length, CRC below).
  <name>_app.json    field image manifest: length, CRC-32/MPEG-2, firmware version and git id,
                     flash slot. The console's update package carries the .bin and these values.
"""
import argparse
import json
import os
import pathlib
import re
import subprocess
import sys

here = pathlib.Path(__file__).resolve().parent
root = here.parent  # pod/fw

ap = argparse.ArgumentParser()
ap.add_argument("--board", choices=("pod", "t20dk"), default="pod")
args = ap.parse_args()
name = {"pod": "pod_t20", "t20dk": "pod_t20dk"}[args.board]
out = here / "outflow"


# Flash map, as in inc/protocol_pkg.sv (pFW_SLOT_BASE, pFW_REC_ADDR, pFW_REC_MAGIC)
def pkg_param(pname):
    m = re.search(rf"parameter logic \[\d+:0\] {pname} = \d+'h([0-9A-Fa-f_]+);",
                  (root / "inc/protocol_pkg.sv").read_text())
    return int(m.group(1).replace("_", ""), 16)


SLOT_BASE = pkg_param("pFW_SLOT_BASE")
REC_ADDR = pkg_param("pFW_REC_ADDR")
REC_MAGIC = pkg_param("pFW_REC_MAGIC")


def crc32_mpeg2(data):
    """CRC-32/MPEG-2 over bytes, each MSB first (the link CRC; fw_updater FW_CRC / FW_COMMIT)."""
    crc = 0xFFFFFFFF
    for b in data:
        crc ^= b << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04C11DB7) if crc & 0x80000000 else (crc << 1)
            crc &= 0xFFFFFFFF
    return crc


def read_hex(p):
    return bytes(int(line, 16) for line in p.read_text().split())


golden_hex = out / f"{name}_golden.hex"
app_hex = out / f"{name}.hex"
for p in (golden_hex, app_hex):
    if not p.exists():
        raise SystemExit(f"missing {p}: run run.sh{' --board t20dk' if args.board == 't20dk' else ''} "
                         "and run.sh --design golden first")
app_len = len(read_hex(app_hex))
golden_len = len(read_hex(golden_hex))
if golden_len > SLOT_BASE or SLOT_BASE + app_len > REC_ADDR:
    raise SystemExit(f"images do not fit: golden {golden_len}, app {app_len} bytes")

# Merge with Efinity's tool (patches every image's header with the address table)
efx = os.environ.get("EFINITY_HOME")
if not efx:
    raise SystemExit("set EFINITY_HOME (the Efinity release directory)")
merged = out / f"{name}_merged.hex"
env = dict(os.environ, EFINITY_HOME=efx)
subprocess.run([sys.executable, f"{efx}/pgm/bin/multi_image_merger.py", "-m", "selectable_flash_image",
                "-t", "internal", "-ifile", str(golden_hex), "-iaddr", "0x0", "-ifile", str(app_hex),
                "-iaddr", hex(SLOT_BASE), "-o", str(merged)], check=True, env=env)
flash = bytearray(read_hex(merged))
if len(flash) < SLOT_BASE + app_len:
    raise SystemExit(f"merged image is {len(flash)} bytes, expected at least {SLOT_BASE + app_len}")
app = bytes(flash[SLOT_BASE:SLOT_BASE + app_len])
crc = crc32_mpeg2(app)

# Commit record in the last sector: magic, length, CRC, ~CRC, each LSB first
flash = flash[:SLOT_BASE + app_len]
flash += b"\xff" * (REC_ADDR - len(flash))
for w in (REC_MAGIC, app_len, crc, crc ^ 0xFFFFFFFF):
    flash += w.to_bytes(4, "little")
(out / f"{name}_flash.hex").write_text("".join(f"{b:02X}\n" for b in flash))
(out / f"{name}_app.bin").write_bytes(app)

ver = (root / "inc/auto_version_pkg.sv").read_text()
vmaj, vmin, vpat = (int(re.search(rf"lpVERSION_{k} = 8'd(\d+)", ver).group(1)) for k in ("MAJOR", "MINOR", "PATCH"))
ghash = re.search(r"lpGIT_HASH = 28'h([0-9a-f]+)", ver).group(1)
gstate = re.search(r"lpGIT_STATE = 4'h([0-9A-F])", ver).group(1)
manifest = {
    "image": f"{name}_app.bin",
    "pod_type": 1,  # GET_STATUS word 0 [7:0]: Z80
    "fw_version": f"{vmaj}.{vmin}.{vpat}",
    "git": ghash + ("-dirty" if gstate == "F" else ""),
    "git_id": f"0x{int(ghash, 16) << 4 | int(gstate, 16):08X}",  # GET_STATUS word 1
    "slot_base": f"0x{SLOT_BASE:06X}",
    "length": app_len,
    "crc32_mpeg2": f"0x{crc:08X}",
}
(out / f"{name}_app.json").write_text(json.dumps(manifest, indent=2) + "\n")
merged.unlink()
print(f"golden {golden_len} bytes at 0, application {app_len} bytes at 0x{SLOT_BASE:06X}, "
      f"CRC 0x{crc:08X}, record at 0x{REC_ADDR:06X}")
print(f"wrote {out / (name + '_flash.hex')}, {out / (name + '_app.bin')}, {out / (name + '_app.json')}")
