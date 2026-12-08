#!/usr/bin/env bash
# Run a Quartus command-line tool inside a container, as a drop-in for a native install.
#
# Usage: quartus-container.sh [--image IMG] [--engine ENG] [--license LIC] [--mount DIR]... [--] <tool> [args...]
#   e.g. quartus-container.sh --mount /path/to/project -- quartus_sh --flow compile top.qsf -c top
#
# - Runs as the calling user, so files written to the build directory are not root-owned.
# - Bind-mounts each --mount DIR and the current directory at the SAME absolute path, so host
#   paths in generated file lists, .qip files, and Tcl arguments resolve unchanged.
# - Passes /dev/bus/usb through (USB-Blaster for quartus_pgm/jtagconfig); the host needs a udev
#   rule giving the user access to the programmer (see README).
# - The tool is run from PATH, or else found under $QUARTUS_ROOTDIR or /opt/*[/*]/quartus/bin
#   (some images do not put Quartus on PATH); QUARTUS_ROOTDIR is set to match.
# - Host networking keeps the host's NIC/hostid visible, which Quartus licensing relies on.
# - --license is a license file (mounted read-only) or a port@server; it is passed to Quartus
#   as LM_LICENSE_FILE. Lite Edition (the default image) needs none; Standard Edition does,
#   even for MAX 10.
#
# Defaults can also come from the environment: QUARTUS_IMAGE, CONTAINER_ENGINE, QUARTUS_LICENSE
# (falling back to LM_LICENSE_FILE).
set -euo pipefail

image="${QUARTUS_IMAGE:-chriz2600/quartus-lite:23.1.1}"
engine="${CONTAINER_ENGINE:-docker}"
license="${QUARTUS_LICENSE:-${LM_LICENSE_FILE:-}}"
mounts=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --image)  image="$2"; shift 2 ;;
        --engine) engine="$2"; shift 2 ;;
        --license) license="$2"; shift 2 ;;
        --mount)  mounts+=("$(realpath "$2")"); shift 2 ;;
        --)       shift; break ;;
        -*)       echo "quartus-container.sh: unknown option $1" >&2; exit 2 ;;
        *)        break ;;
    esac
done

if [[ $# -eq 0 ]]; then
    echo "Usage: quartus-container.sh [--image IMG] [--engine ENG] [--mount DIR]... [--] <tool> [args...]" >&2
    exit 2
fi

workdir="$(pwd -P)"
mounts+=("$workdir")

# Quartus needs a writable HOME for its settings; keep it in the working (build) directory
quartus_home="${workdir}/.quartus-home"
mkdir -p "$quartus_home"

opts=(--rm --net=host --user "$(id -u):$(id -g)" -e "HOME=${quartus_home}" -w "$workdir")

# Mount each directory once, skipping ones already covered by a parent mount
mapfile -t sorted < <(printf '%s\n' "${mounts[@]}" | sort -u)
mounted=()
for dir in "${sorted[@]}"; do
    covered=0
    for parent in "${mounted[@]+"${mounted[@]}"}"; do
        [[ "$dir" == "$parent" || "$dir" == "$parent"/* ]] && covered=1 && break
    done
    if [[ $covered -eq 0 ]]; then
        opts+=(-v "${dir}:${dir}")
        mounted+=("$dir")
    fi
done

# License: a file is mounted read-only at its own path; anything else (port@server) passes through
if [[ -n "$license" ]]; then
    if [[ -f "$license" ]]; then
        license="$(realpath "$license")"
        opts+=(-v "${license}:${license}:ro")
    fi
    opts+=(-e "LM_LICENSE_FILE=${license}")
fi

# USB programmer access (character major 189 = USB devices)
if [[ -d /dev/bus/usb ]]; then
    opts+=(-v /dev/bus/usb:/dev/bus/usb --device-cgroup-rule "c 189:* rmw")
fi

# Allocate a TTY only when interactive, so build logs stay clean
if [[ -t 0 && -t 1 ]]; then
    opts+=(-it)
fi

# Locate the tool inside the image when it is not on PATH, then run it with the given arguments
# shellcheck disable=SC2016  # expanded inside the container
locate_and_run='
if ! command -v "$1" >/dev/null 2>&1; then
    for d in ${QUARTUS_ROOTDIR:+"$QUARTUS_ROOTDIR/bin"} /opt/*/quartus/bin /opt/*/*/quartus/bin; do
        if [ -x "$d/$1" ]; then
            export PATH="$d:$PATH" QUARTUS_ROOTDIR="${d%/bin}"
            break
        fi
    done
fi
exec "$@"'

exec "$engine" run "${opts[@]}" "$image" bash -c "$locate_and_run" quartus-container "$@"
