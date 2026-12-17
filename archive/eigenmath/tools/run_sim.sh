#!/usr/bin/env bash
# Build the PC simulator when it is out of date, then start it.
# Extra arguments are passed straight to the exe, e.g.
#   tools/run_sim.sh --shot out.ppm --keys "1/3+1/6{ENTER}"
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
EXE="$ROOT/sim/build/calc_sim.exe"

newest=""
for f in "$ROOT"/sim/*.c "$ROOT"/sim/*.h "$ROOT/tools/build_sim.sh" \
         "$ROOT/host/cas_port_host.c" \
         "$ROOT/firmware/components/cas_port/cas_runtime.c" \
         "$ROOT/firmware/components/cas_port/cas_render.c" \
         "$ROOT"/firmware/components/cas_port/include/*.h; do
    [ -e "$f" ] || continue
    if [ -z "$newest" ] || [ "$f" -nt "$newest" ]; then
        newest="$f"
    fi
done

if [ ! -f "$EXE" ] || { [ -n "$newest" ] && [ "$newest" -nt "$EXE" ]; }; then
    echo "[sim] rebuilding (simulator or engine sources changed)..."
    "$ROOT/tools/build_sim.sh"
fi

exec "$EXE" "$@"
