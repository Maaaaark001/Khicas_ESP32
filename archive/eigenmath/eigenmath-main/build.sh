#!/usr/bin/env bash
# Build eigenmath with the MSYS2 UCRT64 toolchain.
set -e

export PATH=/ucrt64/bin:$PATH

cd "$(dirname "$0")"

echo "== toolchain =="
gcc --version | head -1

echo "== regenerating eigenmath.c from src =="
cat src/LICENSE src/defs.h src/prototypes.h src/*.c > eigenmath.c

echo "== compiling =="
gcc -Wall -O0 -o eigenmath eigenmath.c -lm

echo "== done =="
ls -l eigenmath.exe eigenmath 2>/dev/null || ls -l eigenmath
