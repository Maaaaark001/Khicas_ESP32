#!/usr/bin/env python3
"""Make the vendored Eigenmath C sources platform-neutral.

Run from the repository root:  python tools/patch_core.py
Idempotent: re-running on already-patched sources is a no-op.
"""
import re, sys, pathlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
SRC = ROOT / "firmware" / "components" / "cas_core" / "src"


MAIN_C_TEMPLATE = '''// PORT: the upstream command line front end is replaced by a library-style API.
// The calculator (firmware/main) and the host regression runner (host/) call these.

void
cas_run(char *buf)
{
	run(buf);
}

void
cas_display(void)
{
	fmt();
}

// The engine calls display() and printbuf() through prototypes.h; keep the names.
void
display(void)
{
	cas_display();
}

void
printbuf(char *s, int color)
{
	cas_out_write(s, color);
}

void
eval_draw(struct atom *p1)
{
	(void) p1; // plotting is a UI concern on the calculator
	push_symbol(NIL);
}

void
eval_exit(struct atom *p1)
{
	(void) p1;
	push_symbol(NIL); // the UI decides what "exit" means
}

// The result of the last successful run(), still live in the atom pool. The display
// layer lays it out directly instead of re-parsing the formatted character grid.
struct atom *
cas_last_result(void)
{
	return get_binding(symbol(LAST));
}

// expand(f): upstream keeps expansion in a global mode flag (run() turns it on,
// noexpand() turns it off), so expand(f) used to be an undefined call that printed
// the already-expanded argument inside a wrapper. HP Prime has EXPAND(), so make it
// a real keyword: evaluate the argument with the flag forced on.
void
eval_expand(struct atom *p1)
{
	int t = expanding;
	expanding = 1;
	push(cadr(p1));
	evalf();
	expanding = t;
}
'''

def patch_defs():
    p = SRC / "defs.h"
    s = p.read_text(encoding="utf-8")
    orig = s
    if '#include "cas_port.h"' not in s:
        s = s.replace("#include <stdio.h>", '#include "cas_port.h"\n\n#include <stdio.h>', 1)
    old_sizes = """#define STACKSIZE 100000 // evaluation stack
#define BLOCKSIZE 10000
#define MAXBLOCKS 2000"""
    new_sizes = """// PORT: the three sizes below are runtime values sized from the PSRAM pool.
// cas_runtime_init() in the cas_port component fills them in before the first run().
extern int cas_stacksize;
extern int cas_blocksize;
extern int cas_maxblocks;
extern int cas_gc_threshold;

#define STACKSIZE (cas_stacksize)
#define BLOCKSIZE (cas_blocksize)
#define MAXBLOCKS (cas_maxblocks)"""
    if old_sizes in s:
        s = s.replace(old_sizes, new_sizes, 1)
    s = s.replace("extern struct atom *mem[MAXBLOCKS]; // an array of pointers",
                  "extern struct atom **mem; // an array of pointers, allocated by cas_runtime_init()")
    s = s.replace("extern struct atom *stack[STACKSIZE];",
                  "extern struct atom **stack; // allocated by cas_runtime_init()")
    if s != orig:
        p.write_text(s, encoding="utf-8")
        print("patched defs.h")
    else:
        print("defs.h already patched")

def patch_globals():
    p = SRC / "globals.c"
    s = p.read_text(encoding="utf-8")
    s2 = re.sub(r"^struct atom \*mem\[MAXBLOCKS\];[^\n]*\n", "", s, flags=re.M)
    s2 = re.sub(r"^struct atom \*stack\[STACKSIZE\];[^\n]*\n", "", s2, flags=re.M)
    if s2 != s:
        p.write_text(s2, encoding="utf-8")
        print("patched globals.c")

def patch_heap_calls():
    n = 0
    for f in sorted(SRC.glob("*.c")):
        s = f.read_text(encoding="utf-8")
        t = re.sub(r"\bfree\(", "cas_mem_free(", s)
        t = re.sub(r"\bmalloc\(", "cas_mem_alloc(", t)
        t = re.sub(r"\brealloc\(", "cas_mem_realloc(", t)
        if t != s:
            f.write_text(t, encoding="utf-8")
            n += 1
    print(f"heap calls routed through port in {n} files")

def patch_gc_threshold():
    p = SRC / "eval.c"
    s = p.read_text(encoding="utf-8")
    old = "if (fcount == 0 && alloc_count > MAXBLOCKS * BLOCKSIZE / 10)"
    new = "if (fcount == 0 && alloc_count > cas_gc_threshold)"
    if old in s:
        p.write_text(s.replace(old, new, 1), encoding="utf-8")
        print("patched eval.c (GC threshold)")


def patch_port_hooks():
    """Replace the pieces that assumed a hosted C runtime (POSIX files, stdio, exit)."""
    import re as _re
    # --- readfile.c: use the port file reader
    p = SRC / "readfile.c"
    s = p.read_text(encoding="utf-8")
    new = '''char *
readfile(char *filename)
{
	// PORT: file access goes through the platform layer (littlefs on the calculator).
	return cas_port_read_file(filename);
}
'''
    if "cas_port_read_file" not in s:
        p.write_text(new, encoding="utf-8")
        print("patched readfile.c")

    # --- outbuf.c: growing buffer through the port, abort instead of exit()
    p = SRC / "outbuf.c"
    s = p.read_text(encoding="utf-8")
    t = s.replace("""		outbuf = cas_mem_realloc(outbuf, m);
		if (outbuf == NULL)
			exit(1);""", """		outbuf = cas_mem_realloc(outbuf, m);
		if (outbuf == NULL)
			abortf("out of memory");""")
    if t != s:
        p.write_text(t, encoding="utf-8")
        print("patched outbuf.c")

    # --- alloc.c / stack.c / symbol.c: out-of-memory becomes a recoverable stop
    for name, old, new in [
        ("alloc.c", """	void *p = cas_mem_alloc(n);
	if (p == NULL)
		exit(1);""", """	void *p = cas_mem_alloc(n);
	if (p == NULL)
		abortf("out of memory");"""),
        ("stack.c", """	s = strdup(s);
	if (s == NULL)
		exit(1);""", """	s = cas_strdup(s);
	if (s == NULL)
		abortf("out of memory");"""),
        ("symbol.c", """	s = strdup(s);
	if (s == NULL)
		exit(1);""", """	s = cas_strdup(s);
	if (s == NULL)
		abortf("out of memory");"""),
        ("symbol.c", """	s = strdup(stab[i].str);
		if (s == NULL)
			exit(1);""", """	s = cas_strdup(stab[i].str);
		if (s == NULL)
			abortf("out of memory");"""),
    ]:
        p = SRC / name
        s = p.read_text(encoding="utf-8")
        if old in s:
            p.write_text(s.replace(old, new), encoding="utf-8")
            print(f"patched {name} (oom -> abortf)")

    # --- gc.c: release through the port
    p = SRC / "gc.c"
    s = p.read_text(encoding="utf-8")
    if "cas_mem_free" not in s:
        pass

    # --- main.c: replace the command line front end with a small API
    p = SRC / "main.c"
    p.write_text(MAIN_C_TEMPLATE, encoding="utf-8")
    print("patched main.c (front end -> API)")

def patch_run_hooks():
    """Seed randomness from the port and poll cancellation from the UI task."""
    p = SRC / "run.c"
    s = p.read_text(encoding="utf-8")
    t = s.replace("srand((unsigned) time(NULL));", "srand(cas_port_rand_seed());")
    t = t.replace("	interrupt = 0;", "	interrupt = cas_port_interrupt_pending();")
    if t != s:
        p.write_text(t, encoding="utf-8")
        print("patched run.c (seed + interrupt)")

def patch_eval_poll():
    p = SRC / "eval.c"
    s = p.read_text(encoding="utf-8")
    old = """	if (interrupt)
		stopf("interrupt");"""
    new = """	if (cas_port_interrupt_pending()) {
		interrupt = 1;
		stopf("interrupt");
	}"""
    if old in s and "cas_port_interrupt_pending" not in s:
        p.write_text(s.replace(old, new, 1), encoding="utf-8")
        print("patched eval.c (cancellation poll)")


def patch_gc_hook():
    """Report post-collection live atoms to the platform layer (end of gc())."""
    p = SRC / "gc.c"
    s = p.read_text(encoding="utf-8")
    if "cas_port_gc_done" in s:
        print("gc.c already reports live atoms")
        return
    marker = """\t\t\tfree_list = p;
\t\t\tfree_count++;
\t\t}
}"""
    replacement = """\t\t\tfree_list = p;
\t\t\tfree_count++;
\t\t}

\t// PORT: tell the platform how much of the pool is really in use
\tcas_port_gc_done(block_count * BLOCKSIZE - free_count, block_count, BLOCKSIZE);
}"""
    if marker not in s:
        print("gc.c: marker not found, skipped")
        return
    p.write_text(s.replace(marker, replacement, 1), encoding="utf-8")
    print("patched gc.c (live-atom report)")

def patch_angle_mode():
    """Add a DEG/RAD angle mode to the trig evaluation paths (idempotent).

    sin/cos/tan: in DEG the argument is scaled by pi/180 symbolically before the
    usual evaluation, so sin(30) -> sin(pi/6) -> 1/2 exactly. asin/acos/atan: the
    result is scaled by 180/pi, so asin(1/2) -> 30. Hyperbolic functions are not
    angle-based and are left alone. d(sin(x),x) in DEG comes out as pi/180 cos(x)
    because d(sin(u))/dx = cos(u) du/dx with u = pi x/180.
    """
    # --- sin/cos/tan: the conversion lives in the eval wrappers, on the EVALUATED
    # argument (a local, never the sin(x) list itself). dsin/dcos/dtan receive an
    # already-converted function from eval_derivative's evalf and un-convert the
    # argument for the helper, so d(sin(x),x) in DEG reads (pi/180) cos(x).
    for name, func in (("eval_sin.c", "sinfunc"), ("eval_cos.c", "cosfunc"),
                       ("eval_tan.c", "tanfunc")):
        p = SRC / name
        s = p.read_text(encoding="utf-8")
        if "the evaluated argument is in degrees" in s:
            print(f"{name} already has the deg conversion")
            continue
        # restore the upstream wrapper however an older run patched it
        s = re.sub(r"void\n" + name[:-2] + r"\(struct atom \*p1\)\n\{\n.*?\n\t" + func + r"\(\);\n}",
                   "void\n" + name[:-2] + "(struct atom *p1)\n{\n\tpush(cadr(p1));\n\tevalf();\n\t" + func + "();\n}", s, count=1, flags=re.S)
        old = "void\n" + name[:-2] + "(struct atom *p1)\n{\n\tpush(cadr(p1));\n\tevalf();\n\t" + func + "();\n}"
        new = ("void\n" + name[:-2] + "(struct atom *p1)\n{\n"
               "\tstruct atom *arg;\n\n"
               "\tpush(cadr(p1));\n"
               "\tevalf();\n"
               "\targ = pop();\n\n"
               "\t// PORT: DEG mode - the evaluated argument is in degrees; scale\n"
               "\t// it to radians symbolically so exact results survive\n"
               "\t// (sin(30) -> sin(pi/6) -> 1/2). Doubles convert numerically.\n"
               "\tif (cas_angle_mode_get() == CAS_ANGLE_DEG) {\n"
               "\t\tif (isdouble(arg)) {\n"
               "\t\t\tpush_double(arg->u.d * M_PI / 180.0);\n"
               "\t\t} else {\n"
               "\t\t\tpush(arg);\n"
               "\t\t\tpush_rational(1, 180);\n"
               "\t\t\tmultiply();\n"
               "\t\t\tpush_symbol(PI);\n"
               "\t\t\tmultiply();\n"
               "\t\t}\n"
               "\t} else\n"
               "\t\tpush(arg);\n\n"
               "\t" + func + "();\n"
               "}")
        if old in s:
            p.write_text(s.replace(old, new, 1), encoding="utf-8")
            print(f"patched {name} (deg argument conversion)")
        else:
            print(f"{name}: wrapper marker not found, skipped")

    # --- asin/acos/atan: scale the radian result by 180/pi in the wrappers,
    # so tensors, doubles and symbolic results are all covered.
    for name, call in (("eval_arcsin.c", "arcsin"), ("eval_arccos.c", "arccos"),
                       ("eval_arctan.c", "arctan")):
        p = SRC / name
        s = p.read_text(encoding="utf-8")
        if "cas_angle_mode_get" in s:
            # An earlier generator run replaced "evalf(); <call>();" with just
            # "<call>();", which drops the argument evaluation *and* the fcount
            # guard around it (gc may then run mid-evaluation). Put it back.
            if ("push(cadr(p1));\n\t" + call + "();") in s:
                s = s.replace("push(cadr(p1));\n\t" + call + "();",
                              "push(cadr(p1));\n\tevalf();\n\t" + call + "();", 1)
                p.write_text(s, encoding="utf-8")
                print(f"restored evalf() in {name}")
            else:
                print(f"{name} already has the deg conversion")
            continue
        if call == "arctan":
            old = "\tarctan();\n}"
        else:
            old = "\tevalf();\n\t" + call + "();\n}"
        new = ("\tevalf();\n"
               "\t" + call + "();\n"
               "\n"
               "\t// PORT: DEG mode - the result is in radians; scale it to degrees\n"
               "\t// (asin(1/2) -> 1/6 pi -> 30).\n"
               "\tif (cas_angle_mode_get() == CAS_ANGLE_DEG) {\n"
               "\t\tpush_rational(180, 1);\n"
               "\t\tpush_symbol(PI);\n"
               "\t\tdivide();\n"
               "\t\tmultiply();\n"
               "\t}\n"
               "}")
        if old in s:
            p.write_text(s.replace(old, new, 1), encoding="utf-8")
            print(f"patched {name} (deg result conversion)")
        else:
            print(f"{name}: wrapper marker not found, skipped")


    # --- dsin/dcos/dtan: no DEG branch is needed at all. eval_derivative
    # calls evalf() on the sin/cos/tan node before dispatching, so the
    # argument arriving here is ALREADY in radians (the eval wrapper
    # converted it); d(sin(x),x) in DEG therefore comes out as
    # (pi/180) cos(x) with plain upstream code. This rule only restores the
    # upstream bodies in case an older generator run added a branch.
    for name, helper, tail_body in (
            ("dsin", "cosfunc", "\tmultiply();"),
            ("dcos", "sinfunc", "\tmultiply();\n\tnegate();"),
            ("dtan", "cosfunc", "\tpush_integer(-2);\n\tpower();\n\tmultiply();")):
        p = SRC / "eval_derivative.c"
        s = p.read_text(encoding="utf-8")
        old = ("void\n" + name + "(struct atom *p1, struct atom *p2)\n{\n"
               "\tpush(cadr(p1));\n\tpush(p2);\n\tderivative();\n"
               "\tpush(cadr(p1));\n\t" + helper + "();\n" + tail_body + "\n}")
        if old in s:
            continue
        s = re.sub(r"void\n" + name + r"\(struct atom \*p1, struct atom \*p2\)\n\{\n.*?\n\}",
                   old, s, count=1, flags=re.S)
        p.write_text(s, encoding="utf-8")
        print(f"restored {name} (deg branch removed)")


# PORT: HP Prime spells the inverse functions ASIN/ACOS/ATAN (and the hyperbolic
# ones). Register the short names as real keyword aliases - a free symbol-table slot
# that shares the eval function of the long name - so they parse, evaluate and print
# exactly like it. A user-function alias in the init script does NOT work:
# "asin(x) = arcsin(x)" evaluates to a symbolic arcsin($ arg1) instead of a number.
ALIASES = (
    ("ACOS", "acos", "arccos", 10),
    ("ACOSH", "acosh", "arccosh", 11),
    ("ASIN", "asin", "arcsin", 12),
    ("ASINH", "asinh", "arcsinh", 13),
    ("ATAN", "atan", "arctan", 14),
    ("ATANH", "atanh", "arctanh", 15),
)


def patch_aliases():
    # 1. symbol-table slots: bucket 0 uses 0..9, BUCKETSIZE is 100
    p = SRC / "defs.h"
    s = p.read_text(encoding="utf-8")
    if "#define ASIN" in s:
        print("defs.h already defines the asin/acos/atan slots")
    else:
        anchor = "#define ARG\t\t(0 * BUCKETSIZE + 9)\n"
        add = "".join("#define %s\t\t(0 * BUCKETSIZE + %d)\n" % (tok, slot)
                      for tok, name, long, slot in ALIASES)
        if anchor in s:
            p.write_text(s.replace(anchor, anchor + add, 1), encoding="utf-8")
            print("patched defs.h (asin/acos/atan slots)")
        else:
            print("defs.h: ARG slot marker not found, skipped")

    # 2. keyword rows in the symbol table, kept in alphabetical order
    p = SRC / "symbol.c"
    s = p.read_text(encoding="utf-8")
    if '"asin"' in s:
        print("symbol.c already has the asin/acos/atan aliases")
    else:
        anchor = '{ "arctanh",\t\tARCTANH,\teval_arctanh\t\t},\n'
        add = "".join('{ "%s",\t\t%s,\teval_%s\t\t},\n' % (name, tok, long)
                      for tok, name, long, slot in ALIASES)
        if anchor in s:
            p.write_text(s.replace(anchor, anchor + add, 1), encoding="utf-8")
            print("patched symbol.c (asin/acos/atan aliases)")
        else:
            print("symbol.c: arctanh row marker not found, skipped")

    # 3. drop the old init-script alias lines if an earlier run added them
    p = SRC / "run.c"
    s = p.read_text(encoding="utf-8")
    dropped = 0
    for tok, name, long, slot in ALIASES:
        line = '"%s(x) = %s(x)\\n"\n' % (name, long)
        if line in s:
            s = s.replace(line, "", 1)
            dropped += 1
    if dropped:
        p.write_text(s, encoding="utf-8")
        print("removed %d init-script alias line(s) from run.c" % dropped)


def patch_expand():
    # PORT: upstream has no expand() - "expanding" is a global mode flag (run() turns it
    # on, noexpand() turns it off), so expand() used to be an undefined call that printed
    # the already-expanded argument inside a bogus wrapper. HP Prime has EXPAND(), so make
    # it a real keyword: evaluate the argument with expanding forced on and return it.
    p = SRC / "defs.h"
    s = p.read_text(encoding="utf-8")
    if "#define EXPAND" in s:
        print("defs.h already defines EXPAND")
    else:
        lines = s.split("\n")
        for i, ln in enumerate(lines):
            if ln.startswith("#define EXPTANH"):
                lines.insert(i + 1, "#define EXPAND\t\t(4 * BUCKETSIZE + 13)")
                p.write_text("\n".join(lines), encoding="utf-8")
                print("patched defs.h (EXPAND)")
                break
        else:
            print("defs.h: EXPTANH marker not found, skipped")

    p = SRC / "prototypes.h"
    s = p.read_text(encoding="utf-8")
    if "eval_expand(" in s:
        print("prototypes.h already declares eval_expand")
    else:
        anchor = "void eval_exit(struct atom *p1);\n"
        if anchor in s:
            p.write_text(s.replace(anchor, anchor + "void eval_expand(struct atom *p1);\n", 1), encoding="utf-8")
            print("patched prototypes.h (eval_expand)")
        else:
            print("prototypes.h: eval_exit marker not found, skipped")

    p = SRC / "symbol.c"
    s = p.read_text(encoding="utf-8")
    if '"expand"' in s:
        print("symbol.c already has expand")
    else:
        anchor = '{ "exp",\t\tEXP,\t\teval_exp\t\t},\n'
        add = '{ "expand",\t\tEXPAND,\t\teval_expand\t\t},\n'
        if anchor in s:
            p.write_text(s.replace(anchor, anchor + add, 1), encoding="utf-8")
            print("patched symbol.c (expand)")
        else:
            print("symbol.c: exp row marker not found, skipped")

    # the implementation lives in MAIN_C_TEMPLATE (main.c is regenerated from it)


def patch_setq_value():
    """Make an assignment evaluate to the assigned value (idempotent).

    Upstream eval_setq() returns NIL, so run() leaves LAST pointing at the previous
    result. On the calculator that is visibly wrong: the UI typesets cas_last_result(),
    so 'z = 1 - x^2 - y^2' displayed whatever was computed before it. Returning the value
    also matches HP Prime, where an assignment line shows the value it produced.
    """
    p = SRC / "eval_setq.c"
    s = p.read_text(encoding="utf-8")
    if "PORT: an assignment evaluates to the assigned value" in s:
        print("eval_setq.c already returns the assigned value")
    else:
        old = "\tpush(caddr(p1));\n\tevalg();\n\tp2 = pop();\n\n\tset_symbol(cadr(p1), p2, symbol(NIL));\n}"
        new = ("\tpush(caddr(p1));\n\tevalg();\n\tp2 = pop();\n\n"
               "\tset_symbol(cadr(p1), p2, symbol(NIL));\n\n"
               "\t// PORT: an assignment evaluates to the assigned value, so LAST and the\n"
               "\t// calculator display show what was just computed instead of a stale result.\n"
               "\tpop();\n\tpush(p2);\n}")
        if old in s:
            p.write_text(s.replace(old, new, 1), encoding="utf-8")
            print("patched eval_setq.c (assignment value)")
        else:
            print("eval_setq.c: marker not found, skipped")

    p = SRC / "run.c"
    s = p.read_text(encoding="utf-8")
    if "running_init" in s:
        print("run.c already suppresses init-script output")
        return
    old = "void\nrun_init_script(void)\n{\n\trun_buf(init_script);\n}"
    new = ("void\nrun_init_script(void)\n{\n"
           "\trunning_init = 1;\n\trun_buf(init_script);\n\trunning_init = 0;\n}")
    if old in s:
        s = s.replace(old, new, 1)
        s = s.replace("void\nrun(char *buf)",
                      "static int running_init; // PORT: set while the init script runs\n\nvoid\nrun(char *buf)", 1)
        print("patched run.c (init flag)")
    else:
        print("run.c: run_init_script marker not found, skipped")
    old = "\t\tif (p1 != symbol(NIL))\n\t\t\tset_symbol(symbol(LAST), p1, symbol(NIL));\n\n\t\tprint_result();\n\t}"
    new = ("\t\tif (p1 != symbol(NIL) && !running_init)\n\t\t\tset_symbol(symbol(LAST), p1, symbol(NIL));\n\n"
           "\t\tif (running_init) {\n\t\t\tpop(); // result\n\t\t\tpop(); // input\n\t\t} else\n\t\t\tprint_result();\n\t}")
    if old in s:
        p.write_text(s.replace(old, new, 1), encoding="utf-8")
        print("patched run.c (quiet init script)")
    else:
        print("run.c: print_result marker not found, skipped")


def main():
    if not SRC.is_dir():
        sys.exit(f"missing {SRC}")
    patch_defs()
    patch_globals()
    patch_heap_calls()
    patch_gc_threshold()
    patch_port_hooks()
    patch_run_hooks()
    patch_eval_poll()
    patch_gc_hook()
    patch_aliases()
    patch_expand()
    patch_angle_mode()
    patch_setq_value()

if __name__ == "__main__":
    main()