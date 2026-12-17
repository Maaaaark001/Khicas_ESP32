"""Patch set 11: the isatty guard has a second disjunct for TICE.

Patch 10 only excluded ESP32_PORT from the parenthesised list; the trailing
`|| defined TICE` still matched because config.h defines TICE, so the lexer kept
emitting its own isatty() and the link collided with newlib's.
"""
import sys

def patch(path, old, new):
    s = open(path, encoding='utf-8', errors='replace').read()
    if new in s:
        print('already', path)
        return
    if old not in s:
        print('MISS', path, old[:70])
        sys.exit(1)
    open(path, 'w', encoding='utf-8', newline='').write(s.replace(old, new, 1))
    print('patched', path)

patch('giac-port/input_lexer.cc',
      '#if !defined ESP32_PORT && (defined(RTOS_THREADX) || defined(__MINGW_H) || defined NSPIRE || defined FXCG || defined MS_SMART || defined(FREERTOS)) || defined TICE',
      '#if !defined ESP32_PORT && ((defined(RTOS_THREADX) || defined(__MINGW_H) || defined NSPIRE || defined FXCG || defined MS_SMART || defined(FREERTOS)) || defined TICE)')
