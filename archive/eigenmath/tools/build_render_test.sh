#!/usr/bin/env bash
# Build the scene rasteriser used to check cas_render output without the GUI.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="$ROOT/tools/build"
mkdir -p "$OUT"

OBJS=$(ls "$ROOT"/host/build/obj/*.o | grep -v cas_host_main.o)

gcc -O2 -g -o "$OUT/render_test" \
	"$ROOT/tools/render_test.c" \
	"$ROOT/firmware/components/cas_port/cas_render.c" \
	$OBJS \
	-I "$ROOT/firmware/components/cas_port/include" \
	-I "$ROOT/firmware/components/cas_core/src" \
	-lm
echo "built $OUT/render_test"
