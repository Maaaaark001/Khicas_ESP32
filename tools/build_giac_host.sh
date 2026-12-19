#!/bin/bash
# Host build of the giac port: same sources, same stubs, same flags as the ESP32
# build, so a crash here reproduces a crash there without a flash cycle.
set -uo pipefail
cd "$(dirname "$0")/.."
FEAT='-DWITH_UNITS -DWITH_LAPLACE -DWITH_DESOLVE -DWITH_EQW -DWITH_PLOT -DWITH_TABVAR -DWITH_QUAD -DNO_MODFACTOR -DRELEASE -DWITH_SHEET'
FLAGS="-std=c++14 -fno-rtti -fno-exceptions -fpermissive -O1 -g -Itools/giac-host/shim -Itools/giac-host/stub -Igiac-port -Iti-ce-main/src -Iti-ce-main/src/tommath -DMP_31BIT -DDOUBLEVAL -DHAVE_CONFIG_H -DIN_GIAC -DXLIGHT -DCOMPILE_FOR_STABILITY -DESP32_PORT -DWITH_MYOSTREAM $FEAT -include tools/giac-host/stub/giac_esp32.h -w"
mkdir -p tools/giac-host/build/hobj
ok=0; bad=0; failed=''
for f in giac-port/*.cc ti-ce-main/src/tommath/*.c tools/giac-host/stub/ce_stubs.cc tools/giac-host/giac_host_main.cc; do
  [ -e "$f" ] || continue
  n=$(basename "$f"); n="${n%.*}"
  case "$n" in sizeof|kdisplay) continue;; esac
  if g++ $FLAGS -c "$f" -o "tools/giac-host/build/hobj/$n.o" 2>"tools/giac-host/build/hobj/$n.err"; then
    ok=$((ok+1)); else bad=$((bad+1)); failed="$failed $n"; fi
done
for f in giac-port/cephes/*.c; do
  n=$(basename "$f"); n="${n%.*}"
  if gcc -std=gnu11 -O1 -g -w -Igiac-port/cephes -c "$f" -o "tools/giac-host/build/hobj/$n.o" 2>"tools/giac-host/build/hobj/$n.err"; then
    ok=$((ok+1)); else bad=$((bad+1)); failed="$failed $n"; fi
done
echo "ok=$ok bad=$bad"
echo "FAIL:$failed"
if [ "$bad" = "0" ]; then g++ -o tools/giac-host/build/giac_host.exe tools/giac-host/build/hobj/*.o -lm; echo "linked tools/giac-host/build/giac_host.exe"; fi