#!/usr/bin/env bash
# Efinity compile of the pod (top_efx + T80pa) for a Trion T20F169I4 (efinix/README.md).
# Needs Efinity: either source <efinity>/bin/setup.sh first, or set EFINITY_HOME to the release
# directory (the one containing bin/efx_run).
# Extra arguments go to make_project.py and make_peri.py, e.g.  ./run.sh --board t20dk (T20 BGA256
# Development Kit), ./run.sh --device T13F169 --name pod_t13 (the smaller part, same pins) or
# ./run.sh --design golden (the updater image, pod/docs/fw-update.md; then make_flash_image.py)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
make -C "$here/.." version >/dev/null
"$here/../scripts/fetch_t80.sh"
name=pod_t20
for ((i = 1; i <= $#; i++)); do
    j=$((i + 1))
    [ "${!i}" = --board ] && [ "${!j:-}" = t20dk ] && name=pod_t20dk
done
for ((i = 1; i <= $#; i++)); do
    j=$((i + 1))
    [ "${!i}" = --design ] && [ "${!j:-}" = golden ] && name=${name}_golden
done
for ((i = 1; i <= $#; i++)); do [ "${!i}" = --name ] && { j=$((i + 1)); name=${!j}; }; done
python3 "$here/make_project.py" "$@"
if [ -n "${EFINITY_HOME:-}" ] && [ -x "$EFINITY_HOME/bin/efx_run" ]; then
    # Efinity's tools call python3 by name: its setup puts its own Python first on PATH
    # shellcheck disable=SC1091
    set +u
    source "$EFINITY_HOME/bin/setup.sh"
    set -u
    efx_run=$EFINITY_HOME/bin/efx_run
elif command -v efx_run >/dev/null 2>&1; then
    efx_run=efx_run
else
    echo "efx_run not found: set EFINITY_HOME or 'source <efinity>/bin/setup.sh'" >&2
    exit 1
fi
# Interface Designer file (pins, PLL, LVDS, I/O registers): needs Efinity's Python and API
python3 "$here/make_peri.py" "$@"
cd "$here"
"$efx_run" "$name.xml" --flow compile
echo
echo "Reports: $here/outflow/$name.res.csv (resources), $name.timing.rpt (Fmax), $name.place.rpt"
