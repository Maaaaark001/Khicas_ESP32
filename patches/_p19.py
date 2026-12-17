#!/usr/bin/env python3
"""Patch the remaining ESP32 port fixes found while testing the CAS (2026-12-15).

1. giac-port/gen.h: alias_ref_vecteur must mirror libstdc++ std::vector<gen>
   (3 pointers) instead of the uSTL {ptr,begin,size,capacity} layout.
   Static constants such as plus_sqrt2 use it as a ref_vecteur, so reading
   `(*s.feuille._VECTptr)[1]` in lvar_symbolic crashed at 0x19.
2. giac-port/input_lexer.h: charptr_gen_unary must mirror
   std::pair<const char*,gen> with DOUBLEVAL (gen aligned to 8): the builtin
   lexer table otherwise resolved evalf/+ to `undef` after DOUBLEVAL.
3. giac-port/first.h: keep STATIC_BUILTIN_LEXER_FUNCTIONS when DOUBLEVAL is
   set for ESP32 (the static lexer tables are what we compile with; the
   upstream #undef is for externally generated lexers).
4. giac-port/static_lexer.h + static_lexer_.h: `expand` was missing from this
   KhiCAS snapshot's builtin table, so expand(...) returned unevaluated.
5. firmware/components/khicas/CMakeLists.txt: define DOUBLEVAL (full 53-bit
   doubles).

Idempotent.
"""
import pathlib
import sys

def patch(path, tag, old, new):
    p = pathlib.Path(path)
    t = p.read_text(encoding="utf-8", errors="surrogateescape")
    if new in t:
        return True
    if old not in t:
        print("%s: anchor not found (%s)" % (path, tag), file=sys.stderr)
        return False
    p.write_text(t.replace(old, new, 1), encoding="utf-8", errors="surrogateescape")
    print("%s: patched %s" % (path, tag))
    return True


GEN_OLD = """#else
  struct alias_ref_vecteur { ref_count_t ref_count; void * ptr; const alias_gen * begin; unsigned size; unsigned capacity; };
#define define_alias_ref_vecteur(name,b) alias_ref_vecteur name={-1,0,(const alias_gen *)b,sizeof(gen),sizeof(gen)};
  //#define define_alias_ref_vecteur2(name,b) alias_ref_vecteur name={-1,&b[0],&b[2],&b[2],0};
#define define_alias_ref_vecteur2(name,b) alias_ref_vecteur name={-1,0,&b[0],2*sizeof(gen),2*sizeof(gen)};
#endif"""

GEN_NEW = """#elif defined(ESP32_PORT)
  /* libstdc++ std::vector<gen> is 3 pointers. Must mirror ref_vecteur layout:
   * ref_count 0, _M_start 4, _M_finish 8, _M_end_of_storage 12. */
  struct alias_ref_vecteur {
    ref_count_t ref_count;
    const alias_gen * start;
    const alias_gen * finish;
    const alias_gen * end;
  };
#define define_alias_ref_vecteur(name,b) alias_ref_vecteur name={-1,&b[0],&b[0]+1,&b[0]+1};
#define define_alias_ref_vecteur2(name,b) alias_ref_vecteur name={-1,&b[0],&b[0]+2,&b[0]+2};
#else
  struct alias_ref_vecteur { ref_count_t ref_count; void * ptr; const alias_gen * begin; unsigned size; unsigned capacity; };
#define define_alias_ref_vecteur(name,b) alias_ref_vecteur name={-1,0,(const alias_gen *)b,sizeof(gen),sizeof(gen)};
  //#define define_alias_ref_vecteur2(name,b) alias_ref_vecteur name={-1,&b[0],&b[2],&b[2],0};
#define define_alias_ref_vecteur2(name,b) alias_ref_vecteur name={-1,0,&b[0],2*sizeof(gen),2*sizeof(gen)};
#endif"""

LEX_OLD = """    // gen alias for static initialization on 32 bits processor
  struct charptr_gen_unary {
    const char * s;
    size_t _FUNC_; // unary_function_ptr *
#ifndef TICE
    unsigned short reserved;
#endif
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };"""

LEX_NEW = """    // gen alias for static initialization on 32 bits processor
#if defined(ESP32_PORT)
  /* Must mirror std::pair<const char*, gen> with DOUBLEVAL on Xtensa
   * (gen is 8-byte aligned: s, 4 pad bytes, union at 8, subtype 16, type 17). */
  struct charptr_gen_unary {
    const char * s;
    union {
      size_t _FUNC_; // unary_function_ptr *
      double _align_double;
    };
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#else
  struct charptr_gen_unary {
    const char * s;
    size_t _FUNC_; // unary_function_ptr *
#ifndef TICE
    unsigned short reserved;
#endif
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#endif"""

FIRST_OLD = """#ifdef DOUBLEVAL 
#undef STATIC_BUILTIN_LEXER_FUNCTIONS
// otherwise change the definition of charptr_gen in input_lexer.ll
#endif"""

FIRST_NEW = """#if defined(DOUBLEVAL) && !defined(ESP32_PORT)
#undef STATIC_BUILTIN_LEXER_FUNCTIONS
// otherwise change the definition of charptr_gen in input_lexer.ll
#endif"""

CM_OLD = """  MP_31BIT TICE HAVE_CONFIG_H IN_GIAC XLIGHT COMPILE_FOR_STABILITY ESP32_PORT"""

CM_NEW = """  MP_31BIT TICE HAVE_CONFIG_H IN_GIAC XLIGHT COMPILE_FOR_STABILITY ESP32_PORT
  # Full 53-bit double precision. Without DOUBLEVAL the 8-byte gen layout
  # stores a double directly over the union and puts `type` at byte 5, which
  # clobbers the middle mantissa bits (pi became 3.12548, sin(1)=0.81254).
  # giac supports this on 32-bit CPUs: sizeof(gen) grows 8 -> 12.
  DOUBLEVAL"""


def main():
    ok = True
    ok &= patch("giac-port/gen.h", "alias_ref_vecteur", GEN_OLD, GEN_NEW)
    ok &= patch("giac-port/input_lexer.h", "charptr_gen_unary", LEX_OLD, LEX_NEW)
    ok &= patch("giac-port/first.h", "DOUBLEVAL static lexer guard", FIRST_OLD, FIRST_NEW)
    ok &= patch("giac-port/static_lexer.h", "expand table entry",
                '{"exp2trig",0,9,13},\n{"expexpand",0,9,13},',
                '{"exp2trig",0,9,13},\n{"expand",0,9,13},\n{"expexpand",0,9,13},')
    ok &= patch("giac-port/static_lexer_.h", "expand at_ entry",
                "at_exp2trig,\nat_expexpand,",
                "at_exp2trig,\nat_expand,\nat_expexpand,")
    ok &= patch("firmware/components/khicas/CMakeLists.txt", "DOUBLEVAL", CM_OLD, CM_NEW)
    print("p19 already applied" if ok else "p19 failed")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
