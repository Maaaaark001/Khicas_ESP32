"""Patch set 12 (continued): the third eZ80 stack switch at the end of main()."""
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

patch('ti-ce-main/src/main.cc',
      '  python_free();\n  sdk_end();\n#if KHICAS_STACK\n  asm(',
      '  python_free();\n  sdk_end();\n#if KHICAS_STACK && !defined ESP32_PORT\n  asm(')
