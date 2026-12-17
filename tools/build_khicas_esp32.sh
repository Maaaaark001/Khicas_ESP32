#!/bin/bash
# KhiCAS shell + the CE OS layer it ships with (k_csdk.c, graphic.c, ascii_font.c).
#
# k_csdk.c is the CE-side implementation of os_draw_string/os_fill_rect/sync_screen
# and graphic.c is the 8bpp text renderer underneath it; both work unchanged
# once lcd_Ram points at a normal buffer, which is what ce_port provides.
set -uo pipefail
cd "$(dirname "$0")/.."
source /c/Espressif/tools/esp-idf-env.sh >/dev/null 2>&1
FEAT='-DWITH_UNITS -DWITH_LAPLACE -DWITH_DESOLVE -DWITH_EQW -DWITH_PLOT -DWITH_TABVAR -DWITH_QUAD -DNO_MODFACTOR'
CXXFLAGS="-std=c++14 -fno-rtti -fno-exceptions -O3 -fomit-frame-pointer -fno-strict-aliasing -Ifirmware/components/khicas/shim -Ifirmware/components/ce_port/include -Igiac-port -Iti-ce-main/src -Iti-ce-main/src/tommath -DMP_31BIT -DDOUBLEVAL -DTICE -DHAVE_CONFIG_H -DIN_GIAC -DXLIGHT -DCOMPILE_FOR_STABILITY -DESP32_PORT -DWITH_MYOSTREAM -DRELEASE -DWITH_SHEET $FEAT -include firmware/components/khicas/shim/ce_shell_prelude.h -w"
CFLAGS="-O3 -Ifirmware/components/ce_port/include -Iti-ce-main/src -DMP_31BIT -DTICE -DESP32_PORT -w"
mkdir -p logs/kobj
ok=0; bad=0; failed=''; total=0
for f in ti-ce-main/src/*.cc; do
  n=$(basename "$f" .cc)
  [ "$n" = "fake" ] && continue
  if xtensa-esp32s3-elf-g++ $CXXFLAGS -c "$f" -o "logs/kobj/$n.o" 2>"logs/kobj/$n.err"; then
    sz=$(xtensa-esp32s3-elf-size "logs/kobj/$n.o" | tail -1 | awk "{print \$1+\$2}")
    total=$((total+sz)); ok=$((ok+1))
    printf "OK   %-16s %7d B\n" "$n" "$sz"
  else
    bad=$((bad+1)); failed="$failed $n"
    printf "FAIL %-16s %s\n" "$n" "$(grep -m1 "error:" "logs/kobj/$n.err" | cut -c1-90)"
  fi
done
# The CE OS layer itself, compiled as C.
for f in k_csdk graphic ascii_font; do
  if xtensa-esp32s3-elf-gcc $CFLAGS -c "ti-ce-main/src/$f.c" -o "logs/kobj/$f.o" 2>"logs/kobj/$f.err"; then
    sz=$(xtensa-esp32s3-elf-size "logs/kobj/$f.o" | tail -1 | awk "{print \$1+\$2}")
    total=$((total+sz)); ok=$((ok+1))
    printf "OK   %-16s %7d B\n" "$f" "$sz"
  else
    bad=$((bad+1)); failed="$failed $f"
    printf "FAIL %-16s %s\n" "$f" "$(grep -m1 "error:" "logs/kobj/$f.err" | cut -c1-90)"
  fi
done
echo "--- ok=$ok bad=$bad  shell text=$total B"
echo "FAILED:$failed"
