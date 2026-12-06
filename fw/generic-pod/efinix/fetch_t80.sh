#!/usr/bin/env bash
# Fetch the T80pa Z80 core (MiSTer, VHDL, BSD-style licence) into efinix/_ext/T80, pinned to a
# known commit. The sources are not committed to this repo; _ext/ is git-ignored.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=https://github.com/MiSTer-devel/ColecoVision_MiSTer.git
rev=af4d36f3440a2b77f75944ad931f8f58622d12a6   # T80pa "Version 350", Sorgelig 2018
dst=$here/_ext/T80
if [ -f "$dst/T80pa.vhd" ]; then exit 0; fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git -C "$tmp" init -q
git -C "$tmp" remote add origin "$repo"
git -C "$tmp" sparse-checkout set --no-cone /rtl/T80/
git -C "$tmp" fetch -q --depth 1 --filter=blob:none origin "$rev"
git -C "$tmp" checkout -q FETCH_HEAD
mkdir -p "$dst"
cp "$tmp"/rtl/T80/{T80_ALU,T80_MCode,T80_Reg,T80,T80pa}.vhd "$dst/"
# Direct instantiation needs the 'entity' keyword in standard VHDL ("u : entity work.X");
# T80 writes "u : work.X", which Quartus accepts and Efinity rejects (VHDL-1235).
sed -i -E 's/^([[:space:]]*[A-Za-z0-9_]+[[:space:]]*:[[:space:]]*)work\./\1entity work./' "$dst"/*.vhd
# T80.vhd ANDs the 9-bit ioq with the 4-bit x"7" (I/O block flag P; keep bits 2:0). Quartus
# tolerates the length mismatch, Efinity does not (VHDL-1282): use a 9-bit mask.
sed -i 's/(ioq and x"7")/(ioq and "000000111")/' "$dst/T80.vhd"
echo "T80 sources in $dst"
