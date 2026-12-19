#!/usr/bin/env python3
"""Restore the full giac lexer table on ESP32.

KhiCAS ships giac-port/static_lexer_full.h + static_lexer_full_.h (the complete
command table) and a deliberately trimmed static_lexer.h/-_.h for the TI-84 CE
(1429 -> 502 commands, plus whole WITH_SHEET/WITH_DESOLVE/WITH_PLOT blocks).
The trimmed table hides functions whose code is already compiled in giac-port:
mean/median/stddev/variance/covariance/correlation/quartiles, erf/erfc/Psi/Zeta,
all probability distributions, laplace/ztrans/rsolve/desolve, fft/ifft, SVD/SVL,
qr/cholesky/hessenberg, groebner/gbasis/eliminate, lll, arclen/split/linspace/
gramschmidt, etc.

This patch rebuilds static_lexer.h/-_.h as the union of:
  * the commands that are currently active in the trim table (keeps KhiCAS
    extras such as expand/log/draw commands),
  * the full-table entries whose at_* pointer resolves (through static.h
    aliases) to a definition in giac-port/*.cc, excluding plotting/turtle,
    file/UI/system and interactive commands,
sorted by ASCII name as required by giac's tri() lookup.

Entries in the full table have one extra reserved field (5 values vs the 4
fields of charptr_gen_unary on TICE); the conversion drops that field.
Idempotent.
"""
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
GIAC = ROOT / "giac-port"

# files whose commands are kept out (plotting/TI-OS UI)
EXCLUDE_FILES = {"kplot.cc", "kdisplay.cc", "kthreaded.cc"}
# individual non-math / IO / system / state commands
EXCLUDE_NAMES = set("""
.
NOP
IFTE
rpn
ggb_ang
binprint
hexprint
octprint
fopen
fclose
fprint
printf
read
write
execute
restart
border
maple_mode
python
python_compat
python_list
xcas
evalm
choice
findhelp
is_included
mksa
nodisp
prog_eval_level
warn_equal_in_prog
current_sheet
debug_infolevel
calc_mode
iquosto
iremsto
rm_a_z
rm_all_vars
set_language
getKey
format
reset_solve_counter
curvature
evolute
frenet
osculating_circle
bar_plot
barplot
boxwhisker
camembert
histogram
ligne_polygonale
moustache
plotarea
plotlist
polygonplot
polygonscatterplot
scatterplot
exponential_regression_plot
linear_regression_plot
logarithmic_regression_plot
polynomial_regression_plot
power_regression_plot
""".split())

BUILD_MACROS = {
    "MP_31BIT", "TICE", "HAVE_CONFIG_H", "IN_GIAC", "XLIGHT",
    "COMPILE_FOR_STABILITY", "ESP32_PORT",
    # also passed by firmware/components/khicas/CMakeLists.txt
    "WITH_DESOLVE", "WITH_EQW", "WITH_LAPLACE", "WITH_PLOT", "WITH_QUAD",
    "WITH_TABVAR", "WITH_UNITS", "WITH_MYOSTREAM",
    # enabled on ESP32 in firmware/components/khicas/CMakeLists.txt
    "RELEASE", "WITH_SHEET",
}


def eval_pp(expr, macros):
    """Evaluate a simple #if expression against macros (unknown -> False)."""
    expr = re.sub(r"//.*", "", expr)
    expr = re.sub(r"/\*.*?\*/", "", expr)
    expr = re.sub(r"defined\s*\(\s*([A-Za-z_]\w*)\s*\)",
                  lambda m: "True" if m.group(1) in macros else "False", expr)
    expr = re.sub(r"defined\s+([A-Za-z_]\w*)",
                  lambda m: "True" if m.group(1) in macros else "False", expr)
    expr = expr.replace("!=", "\x01").replace("==", "\x02")
    expr = re.sub(r"\b([A-Za-z_]\w*)\b",
                  lambda m: "True" if m.group(1) in macros else "False", expr)
    expr = expr.replace("&&", " and ").replace("||", " or ").replace("!", " not ")
    expr = expr.replace("\x01", "!=").replace("\x02", "==")
    try:
        return bool(eval(expr, {"__builtins__": {}}, {}))
    except Exception:
        return False


def active_lines(txt, macros):
    """Yield source lines that survive simple #if/#ifdef evaluation."""
    stack = []  # [parent_active, current_cond, any_branch_taken]
    for line in txt.splitlines():
        s = line.strip()
        if s.startswith("#ifdef "):
            name = s.split()[1]
            parent = stack[-1][0] and stack[-1][1] if stack else True
            cond = name in macros
            stack.append([parent, cond, cond]); continue
        if s.startswith("#ifndef "):
            name = s.split()[1]
            parent = stack[-1][0] and stack[-1][1] if stack else True
            cond = name not in macros
            stack.append([parent, cond, cond]); continue
        if s.startswith("#if "):
            parent = stack[-1][0] and stack[-1][1] if stack else True
            cond = eval_pp(s[3:], macros)
            stack.append([parent, cond, cond]); continue
        if s.startswith("#elif "):
            if stack:
                parent, _, taken = stack[-1]
                cond = (not taken) and eval_pp(s[5:], macros)
                stack[-1] = [parent, cond, taken or cond]
            continue
        if s.startswith("#else"):
            if stack:
                parent, cond, taken = stack[-1]
                stack[-1] = [parent, not taken, True]
            continue
        if s.startswith("#endif"):
            if stack:
                stack.pop()
            continue
        if stack:
            if stack[-1][0] and stack[-1][1]:
                yield line
        else:
            yield line


def collect_defs(macros):
    """at_xxx -> defining .cc basename (definitions active under macros)."""
    defs = {}
    for p in sorted(GIAC.glob("*.cc")):
        txt = p.read_text(encoding="utf-8", errors="surrogateescape")
        active = "\n".join(active_lines(txt, macros))
        for m in re.finditer(r"define_unary_function_ptr\d*\s*\(\s*(at_\w+)", active):
            defs.setdefault(m.group(1), p.name)
        for m in re.finditer(r"const\s+unary_function_ptr\s*\*\s*const\s+(at_\w+)\s*=", active):
            defs.setdefault(m.group(1), p.name)
    return defs


def collect_aliases():
    """static.h #define at_A at_B aliases, plus config.h/build macros."""
    aliases = {}
    txt = (GIAC / "static.h").read_text(encoding="utf-8", errors="surrogateescape")
    for m in re.finditer(r"#define\s+(at_\w+)\s+(at_\w+)", txt):
        aliases[m.group(1)] = m.group(2)
    macros = set(BUILD_MACROS)
    conf = (GIAC / "config.h").read_text(encoding="utf-8", errors="surrogateescape")
    for m in re.finditer(r"^\s*#define\s+([A-Z_][A-Z0-9_]*)", conf, re.M):
        macros.add(m.group(1))
    return aliases, macros


def resolve(name, aliases):
    seen = set()
    while name in aliases and name not in seen:
        seen.add(name)
        name = aliases[name]
    return name


def parse_current(aliases, macros):
    """Effective entries of the original trimmed KhiCAS table (giac-ref), so
    the patch stays idempotent even after it has rewritten giac-port's copy."""
    ref = ROOT / "giac-ref"
    hl = (ref / "static_lexer.h").read_text(encoding="utf-8", errors="surrogateescape").splitlines()
    pl = (ref / "static_lexer_.h").read_text(encoding="utf-8", errors="surrogateescape").splitlines()
    # align: skip leading comment lines that exist only in one file
    def entries_only(lines, prefix):
        return [l for l in lines if l.strip().startswith(prefix) or l.strip().startswith("#")]
    out = {}
    stack = []  # list of [parent_active, cond]
    for h, p in zip(hl, pl):
        s = h.strip()
        if s.startswith("#ifdef "):
            cond = s.split()[1] in macros
            stack.append([stack[-1][1] if stack else True, cond]); continue
        if s.startswith("#ifndef "):
            cond = s.split()[1] not in macros
            stack.append([stack[-1][1] if stack else True, cond]); continue
        if s.startswith("#if "):
            expr = re.sub(r"defined\s*\(?([A-Z_0-9]+)\)?",
                          lambda m: "True" if m.group(1) in macros else "False",
                          s[4:].strip())
            try:
                cond = bool(eval(expr))
            except Exception:
                cond = False
            stack.append([stack[-1][1] if stack else True, cond]); continue
        if s.startswith("#else"):
            if stack:
                parent, cond = stack[-1]
                stack[-1] = [parent, not cond]
            continue
        if s.startswith("#endif"):
            if stack:
                stack.pop()
            continue
        active = stack[-1][0] and stack[-1][1] if stack else True
        if s.startswith("{") and active:
            m = re.match(r'\{"([^"]+)"', s)
            pt = p.strip()
            if m and pt.startswith("at_"):
                name = m.group(1)
                entry = h.strip()
                if not entry.endswith(","):
                    entry += ","
                if not pt.endswith(","):
                    pt += ","
                out[name] = (entry, pt)
    return out


def parse_full():
    fh = (GIAC / "static_lexer_full.h").read_text(encoding="utf-8", errors="surrogateescape").splitlines()
    fp = (GIAC / "static_lexer_full_.h").read_text(encoding="utf-8", errors="surrogateescape").splitlines()
    out = {}
    # full.h starts with one comment line that full_.h does not have
    for idx, h in enumerate(fh):
        m = re.match(r'\s*\{"([^"]+)",(.*)\}\s*,?\s*$', h)
        if not m:
            continue
        pidx = idx - 1
        if pidx < 0 or pidx >= len(fp):
            continue
        pt = fp[pidx].strip()
        if not pt.startswith("at_"):
            continue
        fields = [f.strip() for f in m.group(2).split(",")]
        if len(fields) != 4:  # quoted, reserved, subtype, type
            continue
        entry = '{"%s",%s,%s,%s},' % (m.group(1), fields[0], fields[2], fields[3])
        if not pt.endswith(","):
            pt += ","
        out[m.group(1)] = (entry, pt)
    return out


def main():
    aliases, macros = collect_aliases()
    defs = collect_defs(macros)
    cur = parse_current(aliases, macros)
    # additive entries from earlier patches (patches/_p19.py, _p39.py)
    cur.setdefault("expand", ('{"expand",0,9,13},', "at_expand,"))
    # special functions already/partially implemented in the port but absent from the old full table
    cur.setdefault("igamma", ('{"igamma",0,9,13},', "at_lower_incomplete_gamma,"))
    cur.setdefault("lgamma", ('{"lgamma",0,9,13},', "at_lgamma,"))
    cur.setdefault("ugamma", ('{"ugamma",0,9,13},', "at_upper_incomplete_gamma,"))
    cur.setdefault("harmonic", ('{"harmonic",0,9,13},', "at_harmonic,"))
    cur.setdefault("is_matrix", ('{"is_matrix",0,9,13},', "at_is_matrix,"))
    cur.setdefault("LambertW", ('{"LambertW",0,9,13},', "at_LambertW,"))
    # _p44: Li/spline are defined in kmisc.cc; lsq/LSQ will be registered with the nonlinear/linear implementations.
    cur.setdefault("Li", ('{"Li",0,9,13},', "at_Li,"))
    cur.setdefault("spline", ('{"spline",0,9,13},', "at_spline,"))
    cur.setdefault("lsq", ('{"lsq",0,9,13},', "at_lsq,"))
    cur.setdefault("LSQ", ('{"LSQ",0,9,13},', "at_LSQ,"))
    # _p48: sampling / table plots / heat-map commands (giac-port/kp48.cc).
    cur.setdefault("sampletable", ('{"sampletable",0,9,13},', "at_sampletable,"))
    cur.setdefault("tableplot", ('{"tableplot",0,9,13},', "at_tableplot,"))
    cur.setdefault("heatmap", ('{"heatmap",0,9,13},', "at_heatmap,"))
    cur.setdefault("plotheatmap", ('{"plotheatmap",0,9,13},', "at_plotheatmap,"))
    # PRNG helpers added for reproducible state snapshots and permutations.
    cur.setdefault("randperm", ('{"randperm",0,9,13},', "at_randperm,"))
    # The upstream full table has a stray turtle-token duplicate for sample;
    # the active giac command uses the ordinary function token.
    cur["sample"] = ('{"sample",0,9,13},', "at_sample,")
    cur.setdefault("randseed", ('{"randseed",0,9,13},', "at_randseed,"))
    cur.setdefault("randstate", ('{"randstate",0,9,13},', "at_randstate,"))
    # _p47: paged Studio Data/Graph and additional distributions/polynomials.
    for name in ("JacobiP", "Gegenbauer", "logisticd", "logisticd_cdf", "logisticd_icdf",
                 "lognormald", "lognormald_cdf", "lognormald_icdf"):
        cur.setdefault(name, ('{"%s",0,9,13},' % name, "at_%s," % name))
    # _p46: native 3D plotting additions (implicitplot3d is already in the full table).
    for name in ("plotparam3d", "plotcontour3d"):
        cur.setdefault(name, ('{"%s",0,9,13},' % name, "at_%s," % name))
    # Cephes misc/ellf commands added by _p42 (Si/Ci/Ei already exist in the full table).
    for name in ("FresnelC", "FresnelS", "Shi", "Chi", "Dawson", "expn", "polylog",
                 "EllipticK", "EllipticE", "EllipticF",
                 "JacobiSN", "JacobiCN", "JacobiDN", "JacobiAM"):
        cur.setdefault(name, ('{"%s",0,9,13},' % name, "at_%s," % name))
    full = parse_full()
    if not full:
        print("static_lexer_full.h: no entries parsed", file=sys.stderr)
        return 1

    merged = dict(cur)
    added = []
    for name, (entry, pt) in full.items():
        if name in merged:
            continue
        if name in EXCLUDE_NAMES:
            continue
        real = resolve(pt.rstrip(","), aliases)
        fn = defs.get(real)
        if not fn or fn in EXCLUDE_FILES:
            continue
        merged[name] = (entry, pt)
        added.append(name)

    names = sorted(merged, key=lambda s: s.encode("ascii", "replace"))
    if len(names) != len(set(names)):
        print("duplicate names in merged table", file=sys.stderr)
        return 1
    h_out = ["/* RELEASE_1_4_9: generated by patches/_p25.py (full table filtered for ESP32) */"]
    p_out = []
    for n in names:
        e, pt = merged[n]
        h_out.append(e)
        p_out.append(pt)
    h_text = "\n".join(h_out) + "\n"
    p_text = "\n".join(p_out) + "\n"
    hp = GIAC / "static_lexer.h"
    pp = GIAC / "static_lexer_.h"
    old_h = hp.read_text(encoding="utf-8", errors="surrogateescape")
    old_p = pp.read_text(encoding="utf-8", errors="surrogateescape")
    changed = False
    if old_h != h_text:
        hp.write_text(h_text, encoding="utf-8", errors="surrogateescape")
        changed = True
    if old_p != p_text:
        pp.write_text(p_text, encoding="utf-8", errors="surrogateescape")
        changed = True
    print("lexer table: %d kept + %d added = %d commands%s" %
          (len(cur), len(added), len(names), "" if changed else " (unchanged)"))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
