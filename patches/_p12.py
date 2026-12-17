"""Patch set 12: main.cc is the CE application loader, not portable code.

Two blocks use eZ80 assembly: KHICAS_STACK swaps the stack pointer into the CE's
own memory region, and the appstart check validates that the program was loaded
where the CE expects. Neither has a meaning on the ESP32-S3, where the stack is
already set up by FreeRTOS and there is no app loader.

Guarding them on ESP32_PORT keeps the file compiling unchanged on the CE.
"""
import sys

def patch(path, old, new):
    s = open(path, encoding='utf-8', errors='replace').read()
    if new in s:
        print('already', path)
        return
    if old not in s:
        print('MISS', path, repr(old[:60]))
        sys.exit(1)
    open(path, 'w', encoding='utf-8', newline='').write(s.replace(old, new, 1))
    print('patched', path)

# 1. stop(): restore the CE stack before exiting - no such stack here.
patch('ti-ce-main/src/main.cc',
      '  python_free();\n#if KHICAS_STACK\n  asm(".assume\\tadl = 1\\n\\t"',
      '  python_free();\n#if KHICAS_STACK && !defined ESP32_PORT\n  asm(".assume\\tadl = 1\\n\\t"')

# 2. main1(): the app-loader sanity check and the CE stack switch.
patch('ti-ce-main/src/main.cc',
      '#if KHICAS_STACK\n  asm(".assume\\tadl = 1\\n\\t"\n      "ld  ($D19888), sp\\n\\t"',
      '#if KHICAS_STACK && !defined ESP32_PORT\n  asm(".assume\\tadl = 1\\n\\t"\n      "ld  ($D19888), sp\\n\\t"')
