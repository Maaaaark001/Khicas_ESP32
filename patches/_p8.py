"""Patch set 8: keep the host build layout-identical to the ESP32 build.

dispatch.h turns on DOUBLEVAL automatically on any x86-64 host, which puts a
`double` into gen's union and changes every struct that contains a gen. The
xtensa build never sees it, so the two builds were compiling different code:
kusual/kidentificateur failed only on the host. Excluding ESP32_PORT from that
auto-detection makes one set of flags mean one layout on both machines.
"""
import sys

def patch(path, old, new):
    s = open(path, encoding='utf-8', errors='replace').read()
    if new in s:
        print('already', path)
        return
    if old not in s:
        print('MISS', path)
        sys.exit(1)
    open(path, 'w', encoding='utf-8', newline='').write(s.replace(old, new, 1))
    print('patched', path)

patch('giac-port/dispatch.h',
      '#if !defined DOUBLEVAL && (defined __amd64 || defined x86_64) && !defined SMARTPTR64 ',
      '#if !defined DOUBLEVAL && (defined __amd64 || defined x86_64) && !defined SMARTPTR64 && !defined ESP32_PORT')

# The WITH_MYOSTREAM branch of global::global() ends its member-init list with a
# trailing comma and is then closed by #endif before '{': that is a syntax error.
# The branch is never compiled in upstream's own builds, so it went unnoticed.
patch('giac-port/kglobal.cc',
      "\t\t     _total_time_(0),_evaled_table_(0),_extra_ptr_(0),_series_variable_name_('h'),_series_default_order_(5),\n#else",
      "\t\t     _total_time_(0),_evaled_table_(0),_extra_ptr_(0),_series_variable_name_('h'),_series_default_order_(5)\n#else")
