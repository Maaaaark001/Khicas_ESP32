"""Patch set 9: ESP32_PORT fixes found only in the full IDF build.

The bare-metal probe compiled the same sources with -std=c++14 and no libstdc++
math overloads in scope; the IDF build pulls <cmath> in through its own headers,
so the unqualified isnan()/isinf() macros became ambiguous.
"""
import sys

def patch(path, old, new):
    s = open(path, encoding='utf-8', errors='replace').read()
    if new in s:
        print('already', path)
        return
    if old not in s:
        print('MISS', path, old[:50])
        sys.exit(1)
    open(path, 'w', encoding='utf-8', newline='').write(s.replace(old, new, 1))
    print('patched', path)

patch('giac-port/global.h',
      '#ifdef TICE\n  #define my_isnan(d) isnan(d)\n  #define my_isinf(d) isinf(d)\n#else',
      '#if defined ESP32_PORT\n'
      '  // libstdc++ puts isnan/isinf in std and <cmath> may also expose them at global\n'
      '  // scope; qualifying avoids "call of overloaded isnan(double) is ambiguous".\n'
      '  #define my_isnan(d) std::isnan(d)\n'
      '  #define my_isinf(d) std::isinf(d)\n'
      '#elif defined TICE\n  #define my_isnan(d) isnan(d)\n  #define my_isinf(d) isinf(d)\n#else')
