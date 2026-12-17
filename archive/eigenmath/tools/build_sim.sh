#!/usr/bin/env bash
# Build the PC simulator for the calculator UI.
#   tools/build_sim.sh        -> sim/build/calc_sim.exe
# Reuses the host regression objects (same -O2 flags, same pool sizing) and only
# links the two simulator files on top, so the simulator and the device run the
# very same engine code.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/sim/build"
# SIM_NAME lets a second build run while the user has calc_sim.exe open (Windows
# refuses to overwrite a running exe).
NAME="${SIM_NAME:-calc_sim.exe}"
CC="${CC:-gcc}"
PORT="$ROOT/firmware/components/cas_port"

winpath() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else echo "$1"; fi; }

if [ ! -f "$ROOT/host/build/obj/cas_runtime.o" ]; then
    echo "building host objects first..."
    "$ROOT/tools/build_host.sh" >/dev/null
fi

mkdir -p "$OUT"

# Every host object except the CLI runner (it owns main()).
objs=()
for o in "$ROOT"/host/build/obj/*.o; do
    case "$(basename "$o")" in
        cas_host_main.o) ;;
        *) objs+=("$o") ;;
    esac
done

"$CC" -O2 -std=gnu11 -Wall -Wextra -Wno-unused-parameter \
    -I"$(winpath "$ROOT/sim")" -I"$(winpath "$PORT/include")" \
    -I"$(winpath "$ROOT/firmware/components/cas_core/src")" \
    -o "$OUT/$NAME" \
    "${objs[@]}" \
    "$ROOT/firmware/components/cas_port/cas_render.c" \
    "$ROOT/firmware/components/cas_port/cas_face.c" \
    "$ROOT/sim/calc_ui.c" "$ROOT/sim/ui_apps.c" "$ROOT/sim/ui_plot.c" \
    "$ROOT/sim/sim_win32.c" \
    -lgdi32 -luser32 -lm

echo "built $OUT/calc_sim.exe"
