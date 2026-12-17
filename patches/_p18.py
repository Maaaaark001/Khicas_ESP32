#!/usr/bin/env python3
"""Patch gen.h / kgen.cc / khicas_stubs.cc for DOUBLEVAL on ESP32-S3.

ESP32_PORT now defines DOUBLEVAL (full 53-bit doubles). On Xtensa,
alignof(double) is 8, so gen becomes 16 bytes (union 8 + subtype + type +
padding) and the aliases used for constant gens must follow the real layout.
Also route the ALLOCSMALL fallback (sizes not covered by the 11/15/16/36
pools) to the PSRAM heap instead of newlib malloc, and construct pooled/
malloc'd ref objects with placement new.

Idempotent.
"""
import pathlib
import sys

GEN_H = pathlib.Path("giac-port/gen.h")
KGEN = pathlib.Path("giac-port/kgen.cc")
STUBS = pathlib.Path("firmware/components/khicas/khicas_stubs.cc")


def patch(path, pairs):
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    changed = False
    for tag, old, new in pairs:
        if new in text:
            continue
        if old not in text:
            print("%s: anchor for %s not found" % (path, tag), file=sys.stderr)
            return False
        text = text.replace(old, new, 1)
        changed = True
    if changed:
        path.write_text(text, encoding="utf-8", errors="surrogateescape")
        print("%s: patched" % path)
    else:
        print("%s: already patched" % path)
    return True


# ---------------------------------------------------------------- gen.h ----
GEN_OLD_ALIAS_GEN = """#if defined(SMARTPTR64)
  typedef ulonglong alias_gen;
#else
  struct alias_gen {
    int value;
    // unsigned short reserved; // not used 
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#endif"""

GEN_NEW_ALIAS_GEN = """#if defined(SMARTPTR64)
  typedef ulonglong alias_gen;
#elif defined(ESP32_PORT)
  /* Must mirror gen's DOUBLEVAL layout: 8-byte union (8-byte aligned on
   * Xtensa), then subtype, then type. */
  struct alias_gen {
    union {
      int value;
      ulonglong value64;
      double dval;
    };
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#else
  struct alias_gen {
    int value;
    // unsigned short reserved; // not used 
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#endif"""

GEN_OLD_REF_SYMB = """#ifdef TICE
  struct alias_ref_symbolic {
    ref_count_t ref_count;
    unary_function_eval * sommet;
    int value ; 
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#else  """

GEN_NEW_REF_SYMB = """#ifdef TICE
#ifdef ESP32_PORT
  /* ref_symbolic layout with DOUBLEVAL on Xtensa (align 8):
   * ref_count 0, pad 4, sommet 8, pad 12, gen feuille 16 (union 16..23,
   * subtype 24, type 25), size 32. */
  struct alias_ref_symbolic {
    ref_count_t ref_count;
    int _pad0;
    unary_function_eval * sommet;
    int _pad1;
    alias_gen value;
  };
#else
  struct alias_ref_symbolic {
    ref_count_t ref_count;
    unary_function_eval * sommet;
    int value ; 
    signed char subtype;
    unsigned char type;  // see dispatch.h
  };
#endif
#else  """

GEN_OLD_MACROS = """#ifdef DOUBLEVAL
#define define_alias_gen(name,type,subtype,ptr) alias_gen name={type,subtype,0,ulonglong(ptr)};
#define define_alias_ref_symbolic(name,sommet,type,subtype,ptr) alias_ref_symbolic name={-1,(unary_function_eval *)sommet,type,subtype,0,ulonglong(ptr)};
#define define_alias_ref_fraction(name,numtype,numsubtype,numptr,dentype,densubtype,denptr) alias_ref_fraction name={-1,{numtype,numsubtype,0,ulonglong(numptr)},{dentype,densubtype,0,ulonglong(denptr)}};
#define define_alias_ref_complex(name,retype,resubtype,reptr,imtype,imsubtype,imptr) alias_ref_complex name={-1,0,{retype,resubtype,0,ulonglong(reptr)},{imtype,imsubtype,0,ulonglong(imptr)}};
#define define_tab2_alias_gen(name,retype,resubtype,reptr,imtype,imsubtype,imptr) alias_gen name[]={{retype,resubtype,0,ulonglong(reptr)},{imtype,imsubtype,0,ulonglong(imptr)}};
#else // DOUBLEVAL"""

GEN_NEW_MACROS = """#ifdef DOUBLEVAL
#ifdef ESP32_PORT
/* alias_gen is a union + subtype + type in DOUBLEVAL builds, so the pointer
 * goes into the first union member and the type bytes stay last. */
#define define_alias_gen(name,type,subtype,ptr) alias_gen name={{int(ptr)},subtype,type};
#define define_alias_ref_symbolic(name,sommet,type,subtype,ptr) alias_ref_symbolic name={-1,0,(unary_function_eval *)sommet,0,{{int(ptr)},subtype,type}};
#define define_alias_ref_fraction(name,numtype,numsubtype,numptr,dentype,densubtype,denptr) alias_ref_fraction name={-1,{{int(numptr)},numsubtype,numtype},{{int(denptr)},densubtype,dentype}};
#define define_alias_ref_complex(name,retype,resubtype,reptr,imtype,imsubtype,imptr) alias_ref_complex name={-1,0,{{int(reptr)},resubtype,retype},{{int(imptr)},imsubtype,imtype}};
#define define_tab2_alias_gen(name,retype,resubtype,reptr,imtype,imsubtype,imptr) alias_gen name[]={{{int(reptr)},resubtype,retype},{{int(imptr)},imsubtype,imtype}};
#else
#define define_alias_gen(name,type,subtype,ptr) alias_gen name={type,subtype,0,ulonglong(ptr)};
#define define_alias_ref_symbolic(name,sommet,type,subtype,ptr) alias_ref_symbolic name={-1,(unary_function_eval *)sommet,type,subtype,0,ulonglong(ptr)};
#define define_alias_ref_fraction(name,numtype,numsubtype,numptr,dentype,densubtype,denptr) alias_ref_fraction name={-1,{numtype,numsubtype,0,ulonglong(numptr)},{dentype,densubtype,0,ulonglong(denptr)}};
#define define_alias_ref_complex(name,retype,resubtype,reptr,imtype,imsubtype,imptr) alias_ref_complex name={-1,0,{retype,resubtype,0,ulonglong(reptr)},{imtype,imsubtype,0,ulonglong(imptr)}};
#define define_tab2_alias_gen(name,retype,resubtype,reptr,imtype,imsubtype,imptr) alias_gen name[]={{retype,resubtype,0,ulonglong(reptr)},{imtype,imsubtype,0,ulonglong(imptr)}};
#endif
#else // DOUBLEVAL"""

# ---------------------------------------------------------------- kgen.cc ---
KGEN_OLD_DECL = """#ifdef ESP32_PORT
#include <new>
#endif
"""

KGEN_NEW_DECL = """#ifdef ESP32_PORT
#include <new>
extern "C" void *giac_small_alloc(size_t n);
extern "C" void giac_small_free(void *p);
#endif
"""

KGEN_OLD_ALLOC = """    void * p =  malloc(size);
    if (!p)
      ctrl_c=interrupted=true;
    return p;
  }  """

KGEN_NEW_ALLOC = """#ifdef ESP32_PORT
    // PSRAM heap (internal SRAM is reserved for stacks/DMA)
    void * p = giac_small_alloc(size);
#else
    void * p =  malloc(size);
#endif
    if (!p)
      ctrl_c=interrupted=true;
    return p;
  }  """

KGEN_OLD_FREE = """      pool_give(pool36,(unsigned char)((unsigned char)(o>>2)*0x39));
      return;
    }
    free(obj);
  }"""

KGEN_NEW_FREE = """      pool_give(pool36,(unsigned char)((unsigned char)(o>>2)*0x39));
      return;
    }
#ifdef ESP32_PORT
    giac_small_free(obj);
#else
    free(obj);
#endif
  }"""

KGEN_OLD_REFCOMPLEX = """#if defined(SMARTPTR64) || !defined(ALLOCSMALL)
    return new ref_complex(a,b);
#else
    ref_complex * ptr= (ref_complex *) allocfast(sizeof(ref_complex));
    ptr->ref_count=1;
    ptr->display=0;
    ptr->re.type=0;
    ptr->re=a;
    ptr->im.type=0;
    ptr->im=b;
    return ptr;
#endif"""

KGEN_NEW_REFCOMPLEX = """#if defined(SMARTPTR64) || !defined(ALLOCSMALL)
    return new ref_complex(a,b);
#elif defined(ESP32_PORT)
    ref_complex * ptr=(ref_complex *) allocfast(sizeof(ref_complex));
    if (!ptr){
      ctrl_c=interrupted=true;
      return ptr;
    }
    new (ptr) ref_complex(a,b);
    return ptr;
#else
    ref_complex * ptr= (ref_complex *) allocfast(sizeof(ref_complex));
    ptr->ref_count=1;
    ptr->display=0;
    ptr->re.type=0;
    ptr->re=a;
    ptr->im.type=0;
    ptr->im=b;
    return ptr;
#endif"""

KGEN_OLD_REFEQW = """  ref_eqwdata * new_ref_eqwdata(const eqwdata & e){
    ref_eqwdata * ptr=(ref_eqwdata *) allocfast(sizeof(ref_eqwdata));
    ptr->ref_count=1;
    *(unsigned *)&ptr->e=0;
    *((unsigned *)&ptr->e+1)=0;
    *((unsigned *)&ptr->e+2)=0;
    *((unsigned *)&ptr->e+3)=0;
    *((unsigned *)&ptr->e+4)=0;
    *((unsigned *)&ptr->e+5)=0;
    *((unsigned *)&ptr->e+6)=0;
    *((unsigned *)&ptr->e+7)=0;
    *((unsigned *)&ptr->e+8)=0;
    *((unsigned *)&ptr->e+9)=0;
    ptr->e=e;
    return ptr;
  }"""

KGEN_NEW_REFEQW = """  ref_eqwdata * new_ref_eqwdata(const eqwdata & e){
    ref_eqwdata * ptr=(ref_eqwdata *) allocfast(sizeof(ref_eqwdata));
#ifdef ESP32_PORT
    if (!ptr){
      ctrl_c=interrupted=true;
      return ptr;
    }
    new (ptr) ref_eqwdata(e);
#else
    ptr->ref_count=1;
    *(unsigned *)&ptr->e=0;
    *((unsigned *)&ptr->e+1)=0;
    *((unsigned *)&ptr->e+2)=0;
    *((unsigned *)&ptr->e+3)=0;
    *((unsigned *)&ptr->e+4)=0;
    *((unsigned *)&ptr->e+5)=0;
    *((unsigned *)&ptr->e+6)=0;
    *((unsigned *)&ptr->e+7)=0;
    *((unsigned *)&ptr->e+8)=0;
    *((unsigned *)&ptr->e+9)=0;
    ptr->e=e;
#endif
    return ptr;
  }"""

# ---------------------------------------------------------------- stubs ----
STUB_OLD = """void *operator new[](size_t n) { return operator new(n); }"""

STUB_NEW = """void *operator new[](size_t n) { return operator new(n); }

/* giac's small-object allocator (ALLOCSMALL) falls back to malloc() for
 * sizes the four CE pools don't cover. Route that to PSRAM too. */
extern "C" void *giac_small_alloc(size_t n)
{
	void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (p == NULL)
		p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	return p;
}

extern "C" void giac_small_free(void *p) { heap_caps_free(p); }"""


def main():
    ok = True
    ok &= patch(GEN_H, [
        ("alias_gen", GEN_OLD_ALIAS_GEN, GEN_NEW_ALIAS_GEN),
        ("alias_ref_symbolic", GEN_OLD_REF_SYMB, GEN_NEW_REF_SYMB),
        ("alias macros", GEN_OLD_MACROS, GEN_NEW_MACROS),
    ])
    ok &= patch(KGEN, [
        ("extern alloc", KGEN_OLD_DECL, KGEN_NEW_DECL),
        ("allocfast", KGEN_OLD_ALLOC, KGEN_NEW_ALLOC),
        ("deletefast", KGEN_OLD_FREE, KGEN_NEW_FREE),
        ("new_ref_complex", KGEN_OLD_REFCOMPLEX, KGEN_NEW_REFCOMPLEX),
        ("new_ref_eqwdata", KGEN_OLD_REFEQW, KGEN_NEW_REFEQW),
    ])
    ok &= patch(STUBS, [("small alloc", STUB_OLD, STUB_NEW)])
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
