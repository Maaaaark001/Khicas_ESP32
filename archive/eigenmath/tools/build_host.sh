#!/usr/bin/env bash
# Build the PC regression binary for the ported CAS.
#   tools/build_host.sh          -> host/build/cas_regress.exe
# Every Eigenmath .c file is compiled separately with defs.h/prototypes.h force-included,
# exactly like the ESP-IDF component does.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
CORE="$ROOT/firmware/components/cas_core/src"
CORE_INC="$ROOT/firmware/components/cas_core/include"
PORT="$ROOT/firmware/components/cas_port"
OUT="$ROOT/host/build"
CC="${CC:-gcc}"

# The Windows-hosted gcc does not understand MSYS paths in -I/-include, so convert them.
winpath() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$1"; else echo "$1"; fi; }

mkdir -p "$OUT/obj"

# Core files share the engine's headers and must NOT see the port's system headers first,
# because defs.h #defines DOUBLE/STR/... which collide with <stdint.h> in <windows.h>.
CORE_CFLAGS="-O2 -w -std=gnu11 -I$(winpath "$PORT/include") -I$(winpath "$CORE") -I$(winpath "$CORE_INC")"
CORE_CFLAGS="$CORE_CFLAGS -include $(winpath "$CORE/defs.h") -include $(winpath "$CORE/prototypes.h")"
PORT_CFLAGS="-O2 -w -std=gnu11 -I$(winpath "$PORT/include")"

objs=()
for f in "$CORE"/*.c; do
    o="$OUT/obj/$(basename "${f%.c}").o"
    if [ ! -f "$o" ] || [ "$f" -nt "$o" ] || [ "$CORE/defs.h" -nt "$o" ]; then
        "$CC" $CORE_CFLAGS -c "$f" -o "$o"
    fi
    objs+=("$o")
done

"$CC" $PORT_CFLAGS -c "$PORT/cas_runtime.c" -o "$OUT/obj/cas_runtime.o"
"$CC" $PORT_CFLAGS -c "$ROOT/host/cas_port_host.c" -o "$OUT/obj/cas_port_host.o"
"$CC" $PORT_CFLAGS -c "$ROOT/host/cas_host_main.c" -o "$OUT/obj/cas_host_main.o"

"$CC" -o "$OUT/cas_regress.exe" "$OUT"/obj/*.o -lm
echo "built $OUT/cas_regress.exe"
