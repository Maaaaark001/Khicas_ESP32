"""Patch set 10: two link-time collisions found by the full IDF build.

- input_lexer.cc defines its own isatty() for embedded targets; newlib on ESP-IDF
  already provides one, so the link reports a multiple definition.
- (kmisc.cc's _scatterplot is real once WITH_PLOT is on, so the probe stub is gone.)
"""
import sys

def patch(path, old, new):
    s = open(path, encoding='utf-8', errors='replace').read()
    if new in s:
        print('already', path)
        return
    if old not in s:
        print('MISS', path, old[:60])
        sys.exit(1)
    open(path, 'w', encoding='utf-8', newline='').write(s.replace(old, new, 1))
    print('patched', path)

patch('giac-port/input_lexer.cc',
      '#if defined(RTOS_THREADX) || defined(__MINGW_H) || defined NSPIRE || defined FXCG || defined MS_SMART || defined(FREERTOS)',
      '#if !defined ESP32_PORT && (defined(RTOS_THREADX) || defined(__MINGW_H) || defined NSPIRE || defined FXCG || defined MS_SMART || defined(FREERTOS))')
