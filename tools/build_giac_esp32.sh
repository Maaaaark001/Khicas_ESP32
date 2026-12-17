#!/bin/bash
set -uo pipefail
cd "$(dirname "$0")/.."
source /c/Espressif/tools/esp-idf-env.sh >/dev/null 2>&1
FEAT='-DWITH_UNITS -DWITH_LAPLACE -DWITH_DESOLVE -DWITH_EQW -DWITH_PLOT -DWITH_TABVAR -DWITH_QUAD -DNO_MODFACTOR'
FLAGS="-std=c++14 -fno-rtti -fno-exceptions -O3 -fomit-frame-pointer -fno-strict-aliasing -Itools/giac-host/shim -Itools/giac-host/stub -Igiac-port -Iti-ce-main/src -Iti-ce-main/src/tommath -DMP_31BIT -DDOUBLEVAL -DHAVE_CONFIG_H -DIN_GIAC -DXLIGHT -DCOMPILE_FOR_STABILITY -DESP32_PORT -DWITH_MYOSTREAM -DRELEASE -DWITH_SHEET $FEAT -include tools/giac-host/stub/giac_esp32.h -w"
mkdir -p tools/giac-host/build/obj
ok=0; bad=0; failed=''
for f in giac-port/*.cc; do
  n=$(basename "$f" .cc)
  [ "$n" = "sizeof" ] && continue
  if xtensa-esp32s3-elf-g++ $FLAGS -c "$f" -o "tools/giac-host/build/obj/$n.o" 2>"tools/giac-host/build/obj/$n.err"; then
    ok=$((ok+1)); else bad=$((bad+1)); failed="$failed $n"; fi
done
echo "ok=$ok bad=$bad"
echo "FAIL:$failed"
xtensa-esp32s3-elf-size -t tools/giac-host/build/obj/*.o 2>/dev/null | tail -1
