#!/usr/bin/env bash
# Efinity trial compile of the pod (top_efx + T80pa) for a Trion T13F169 (efinix/README.md).
# Needs Efinity installed and its setup sourced (EFINITY_HOME set, efx_run.py on PATH):
#   source <efinity>/bin/setup.sh
# Extra arguments go to make_project.py, e.g.  ./run.sh --device T20F169 --name pod_t20
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
make -C "$here/.." version >/dev/null
"$here/fetch_t80.sh"
name=pod_t13
for ((i = 1; i <= $#; i++)); do [ "${!i}" = --name ] && { j=$((i + 1)); name=${!j}; }; done
python3 "$here/make_project.py" "$@"
if ! command -v efx_run.py >/dev/null 2>&1; then
    echo "efx_run.py not found: install Efinity and 'source <efinity>/bin/setup.sh'" >&2
    exit 1
fi
cd "$here"
efx_run.py "$name.xml" --flow compile
echo
echo "Reports: $here/outflow/$name.res.csv (resources), $name.timing.rpt (Fmax), $name.place.rpt"
