#!/usr/bin/env python3
"""Patch giac-port/kgen.cc: construct pooled ref_vecteur/ref_symbolic properly.

new_ref_vecteur()/new_ref_symbolic() still carried the uSTL hand-rolled
initialisation from the CE build:
  - new_ref_vecteur wrote four 32-bit words starting at &ptr->v. With libstdc++
    vecteur is 12 bytes (ref_vecteur is 16 bytes, matching the 16-byte pool), so
    the fourth word lands 4 bytes past the slot and zeroes the next pool slot's
    ref_count. That object is then freed while still referenced, and printing a
    product/power reads the 0xFE-poisoned ref_vecteur (LoadProhibited at
    0xfefefefe in gen::ref_count()).
  - both functions assigned to members of unconstructed C++ objects.
Use placement new on the ESP32_PORT (libstdc++) build instead.

Idempotent.
"""
import pathlib
import sys

SRC = pathlib.Path("giac-port/kgen.cc")

OLD_INC = '#include <debug.h>\n'
NEW_INC = '#include <debug.h>\n#ifdef ESP32_PORT\n#include <new>\n#endif\n'

OLD_VECT = """#else
  unsigned ustl_vecteur_prolog=0;
  ref_vecteur * new_ref_vecteur(const vecteur & v){
    ref_vecteur * ptr=(ref_vecteur *) allocfast(sizeof(ref_vecteur));
    ptr->ref_count=1; // create an empty vector
    *(unsigned *)&ptr->v=ustl_vecteur_prolog;
    *((unsigned *)&ptr->v+1)=0;
    *((unsigned *)&ptr->v+2)=0;
    *((unsigned *)&ptr->v+3)=0;
    ptr->v=v;
    return ptr;
  }
#endif"""

NEW_VECT = """#elif defined(ESP32_PORT)
  /* libstdc++ vecteur, placement-new in the 16-byte pool slot. The uSTL
   * initialisation below writes a fourth word past the 16-byte slot and zeroes
   * the next slot's ref_count. main.cc still references this symbol. */
  unsigned ustl_vecteur_prolog=0;
  ref_vecteur * new_ref_vecteur(const vecteur & v){
    ref_vecteur * ptr=(ref_vecteur *) allocfast(sizeof(ref_vecteur));
    if (!ptr){
      ctrl_c=interrupted=true;
      return ptr;
    }
    new (ptr) ref_vecteur(v);
    return ptr;
  }
#else
  unsigned ustl_vecteur_prolog=0;
  ref_vecteur * new_ref_vecteur(const vecteur & v){
    ref_vecteur * ptr=(ref_vecteur *) allocfast(sizeof(ref_vecteur));
    ptr->ref_count=1; // create an empty vector
    *(unsigned *)&ptr->v=ustl_vecteur_prolog;
    *((unsigned *)&ptr->v+1)=0;
    *((unsigned *)&ptr->v+2)=0;
    *((unsigned *)&ptr->v+3)=0;
    ptr->v=v;
    return ptr;
  }
#endif"""

OLD_SYMB = """#else
  ref_symbolic * new_ref_symbolic(const symbolic & s){
    ref_symbolic * ptr=(ref_symbolic *) allocfast(sizeof(ref_symbolic));
    ptr->ref_count=1;
    //* (unsigned *) &ptr->s.sommet = 0;
    //* (unsigned *) &ptr->s.feuille=0;
    //* (((unsigned *) &ptr->s.feuille) +1)=0;
    ptr->s.feuille.type=0;
    ptr->s.feuille=s.feuille;
    memcpy(&ptr->s.sommet,&s.sommet,sizeof(s.sommet));
    return ptr;
  }
#endif"""

NEW_SYMB = """#elif defined(ESP32_PORT)
  ref_symbolic * new_ref_symbolic(const symbolic & s){
    ref_symbolic * ptr=(ref_symbolic *) allocfast(sizeof(ref_symbolic));
    if (!ptr){
      ctrl_c=interrupted=true;
      return ptr;
    }
    new (ptr) ref_symbolic(s);
    return ptr;
  }
#else
  ref_symbolic * new_ref_symbolic(const symbolic & s){
    ref_symbolic * ptr=(ref_symbolic *) allocfast(sizeof(ref_symbolic));
    ptr->ref_count=1;
    //* (unsigned *) &ptr->s.sommet = 0;
    //* (unsigned *) &ptr->s.feuille=0;
    //* (((unsigned *) &ptr->s.feuille) +1)=0;
    ptr->s.feuille.type=0;
    ptr->s.feuille=s.feuille;
    memcpy(&ptr->s.sommet,&s.sommet,sizeof(s.sommet));
    return ptr;
  }
#endif"""


def main() -> int:
    text = SRC.read_text(encoding="utf-8", errors="surrogateescape")
    changed = False

    if "#ifdef ESP32_PORT\n#include <new>" not in text:
        if OLD_INC not in text:
            print("kgen.cc: include anchor not found", file=sys.stderr)
            return 1
        text = text.replace(OLD_INC, NEW_INC, 1)
        changed = True

    if NEW_VECT not in text:
        if OLD_VECT not in text:
            print("kgen.cc: new_ref_vecteur anchor not found", file=sys.stderr)
            return 1
        text = text.replace(OLD_VECT, NEW_VECT, 1)
        changed = True

    if NEW_SYMB not in text:
        if OLD_SYMB not in text:
            print("kgen.cc: new_ref_symbolic anchor not found", file=sys.stderr)
            return 1
        text = text.replace(OLD_SYMB, NEW_SYMB, 1)
        changed = True

    if changed:
        SRC.write_text(text, encoding="utf-8", errors="surrogateescape")
        print("kgen.cc: patched pooled ref_vecteur/ref_symbolic construction")
    else:
        print("kgen.cc: already patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
