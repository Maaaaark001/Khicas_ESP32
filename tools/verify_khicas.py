#!/usr/bin/env python3
"""KhiCAS@ESP32 全功能验证脚本。

用法:
    python tools/verify_khicas.py [--port COM3] [--out logs/verify_report.json]

测试分组：
  A. CAS 表达式功能（算术/符号/微积分/矩阵/三角/数论/编程/复数）
  B. 界面与硬件相关功能（PNG 截屏压缩、F1-F5 菜单、2D 编辑器、绘图、
     Setup/Catalog/Vars、会话保存与重启恢复、脚本编辑器）
  M. 数学/多行输入（默认 2D 数学编辑器：分式模板、分式运算、幂、矩阵、
     多行历史与主题化底部栏；不发送 0x1c 线性模式控制字节）
  S. Studio 启动器（主屏、Files/Examples/Settings/Reference、主题、
     参考示例运行、退出回启动器、会话跨重启持久化）
  C. 上位机助手（TI-84 CE 键盘布局自检、虚拟按键串口输入、2nd 第二功能、
     截屏）
  D. AnySearch 联网搜索（可选，需要网络）
默认运行 A,B,M,S,C（纯本地回归）；`--all` 运行 A,B,M,S,C,D；也可用
`--groups A,B` 自选。所有结果写入 JSON 报告，截图保存在 logs/verify/。
"""
import argparse
import json
import os
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from khicas_link import KhiCasLink  # noqa: E402

OUTDIR = os.path.join(os.path.dirname(HERE), "logs", "verify")
os.makedirs(OUTDIR, exist_ok=True)

RESULTS = []


def record(cat, name, ok, detail=""):
    RESULTS.append({"category": cat, "name": name, "ok": bool(ok), "detail": detail})
    print("[%s] %-10s %-34s %s" % ("PASS" if ok else "FAIL", cat, name, detail))


def norm(s):
    return re.sub(r"\s+", " ", (s or "").strip())


def _split_top(s, op):
    parts, cur, depth = [], "", 0
    for ch in s:
        if ch in "([":
            depth += 1
        elif ch in ")]":
            depth -= 1
        if ch == op and depth == 0:
            parts.append(cur)
            cur = ""
        else:
            cur += ch
    parts.append(cur)
    return parts


def norm_comm(s):
    """Canonicalise top-level sums/products order (giac may reorder)."""
    s = (s or "").replace(" ", "")
    terms = _split_top(s, "+")
    out = []
    for t in terms:
        factors = _split_top(t, "*")
        out.append("*".join(sorted(factors)))
    return "+".join(sorted(out))


def diff_pixels(a, b, box=None, threshold=20):
    if box:
        a = a.crop(box)
        b = b.crop(box)
    d = ImageChops.difference(a.convert("RGB"), b.convert("RGB")).convert("L")
    m = d.point(lambda v: 255 if v > threshold else 0)
    return m.histogram()[255]


def near_color(rgb, target, tol=30):
    return all(abs(int(a) - int(b)) <= tol for a, b in zip(rgb, target))


def text_blocks(im, y0=20, y1=204, gap=4, threshold=240):
    """Number of separated dark text bands in the history area."""
    if im is None:
        return 0
    g = im.convert("L").crop((0, y0, im.width, y1))
    g = g.point(lambda v: 255 if v < threshold else 0)
    proj = g.getprojection()[1]
    blocks = 0
    last = None
    for i, hit in enumerate(proj):
        if not hit:
            continue
        y = i + y0
        if last is None or y - last > gap:
            blocks += 1
        last = y
    return blocks


def has_horizontal_dark_run(im, y0, y1, x0, x1, min_run=10, threshold=250):
    """Detect a stacked-fraction bar: a long dark horizontal run."""
    if im is None:
        return False
    rgb = im.convert("RGB")
    for y in range(y0, y1):
        run = 0
        for x in range(x0, x1):
            r, g, b = rgb.getpixel((x, y))
            if r + g + b < threshold:
                run += 1
                if run >= min_run:
                    return True
            else:
                run = 0
    return False


def bottom_bar_ok(im):
    """Check the themed 20 px KhiCAS bottom bar (TI-84 CE theme)."""
    if im is None:
        return False, None
    rgb = im.convert("RGB")
    bg = rgb.getpixel((8, 236))
    accent = rgb.getpixel((160, 220))
    colors = rgb.crop((0, 220, 320, 240)).getcolors(maxcolors=100000) or []
    white = sum(c for c, col in colors if col[0] > 220 and col[1] > 220 and col[2] > 220)
    pink = sum(c for c, col in colors
               if abs(col[0] - 255) < 8 and abs(col[1] - 214) < 8 and abs(col[2] - 255) < 8)
    ok = (sum(bg) < 120 and accent[2] > 180 and accent[0] < 80 and accent[1] < 80
          and white > 100 and pink == 0)
    return ok, "bg=%s accent=%s white=%d pink=%d" % (bg, accent, white, pink)


def eval_parts(link, parts, timeout=15):
    """Type a mix of text and @key tokens, then evaluate (2D-aware)."""
    link.drain(0.08)
    for p in parts:
        if p.startswith("@"):
            link.send_key(p[1:])
        else:
            link.send_text(p)
    return link.eval("", timeout=timeout)


# --------------------------------------------------------------------------
# A. CAS 表达式
# --------------------------------------------------------------------------
CAS_CASES = [
    ("基础算术", "加减乘除", "2+2", "4"),
    ("基础算术", "有理数运算", "1/3+1/6", "1/2"),
    ("基础算术", "大整数幂 2^100", "2^100", "1267650600228229401496703205376"),
    ("基础算术", "阶乘 20!", "20!", "2432902008176640000"),
    ("基础算术", "小数显示", "0.75", "0.75"),
    ("基础算术", "最大公约数", "gcd(12,18)", "6"),
    ("基础算术", "最小公倍数", "lcm(4,6)", "12"),
    ("基础算术", "整数商", "iquo(17,5)", "3"),
    ("基础算术", "整数余数", "irem(17,5)", "2"),
    ("基础算术", "组合数", "binomial(5,2)", "10"),
    ("基础算术", "组合数 comb", "comb(6,2)", "15"),
    ("数值计算", "浮点 pi", "evalf(pi)", "3.14159"),
    ("数值计算", "浮点 sqrt(2)", "evalf(sqrt(2))", "1.41421"),
    ("数值计算", "浮点 sin(1)", "evalf(sin(1))", "0.841471"),
    ("数值计算", "浮点 cos(1)", "evalf(cos(1))", "0.540302"),
    ("数值计算", "浮点 ln(2)", "evalf(ln(2))", "0.693147"),
    ("复数", "复数幂 (1+i)^2", "(1+i)^2", "2*i"),
    ("复数", "复数模", "abs(3+4*i)", "5"),
    ("复数", "实部", "re(2+3*i)", "2"),
    ("复数", "虚部", "im(2+3*i)", "3"),
    ("复数", "共轭", "conj(2+3*i)", "2-3*i"),
    ("符号代数", "多项式展开", "expand((x+1)^10)",
     "x^10+10*x^9+45*x^8+120*x^7+210*x^6+252*x^5+210*x^4+120*x^3+45*x^2+10*x+1"),
    ("符号代数", "因式分解", "factor(x^8-1)", "(x-1)*(x+1)*(x^2+1)*(x^4+1)"),
    ("符号代数", "化简", "simplify((x^2-1)/(x-1))", "x+1"),
    ("符号代数", "部分分式", "partfrac(1/(x^2-1),x)", "1/2/(x-1)-1/2/(x+1)"),
    ("符号代数", "通分整理", "normal((x+1)^2-1)", "x^2+2*x"),
    ("符号代数", "代入求值", "subst(x^2+1,x,2)", "5"),
    ("符号代数", "三角展开", "texpand(sin(x+y))", "sin(x)*cos(y)+cos(x)*sin(y)"),
    ("方程求解", "一元二次方程", "solve(x^2-4=0,x)", "list[-2, 2]"),
    ("方程求解", "线性方程组", "solve([x+y=3,x-y=1],[x,y])", "list[[2, 1]]"),
    ("极限", "sin(x)/x @0", "limit(sin(x)/x,x,0)", "1"),
    ("极限", "1/x @inf", "limit(1/x,x,inf)", "0"),
    ("求和求积", "平方和 1..10", "sum(k^2,k,1,10)", "385"),
    ("求和求积", "自然数和 1..100", "sum(k,k,1,100)", "5050"),
    ("求和求积", "阶乘积 1..5", "product(k,k,1,5)", "120"),
    ("级数", "泰勒展开 sin(x)", "series(sin(x),x,0,5)",
     "x-1/6*x^3+1/120*x^5+x^6*order_size(x)"),
    ("级数", "taylor sin(x)", "taylor(sin(x),x,5,0)",
     "x-1/6*x^3+1/120*x^5+x^6*order_size(x)"),
    ("微积分", "导数", "diff(x^2*sin(x),x)", "2*x*sin(x)+x^2*cos(x)"),
    ("微积分", "不定积分 x^2", "integrate(x^2,x)", "1/3*x^3"),
    ("微积分", "不定积分 1/(1+x^2)", "integrate(1/(1+x^2),x)", "atan(x)"),
    ("微积分", "不定积分 x*exp(x)", "integrate(x*exp(x),x)", "exp(x)*(x-1)"),
    ("微积分", "不定积分 ln(x)", "integrate(ln(x),x)", "x*ln(x)-x"),
    ("微积分", "不定积分 sqrt(1-x^2)", "integrate(sqrt(1-x^2),x)",
     "1/2*asin(x)+1/2*x*sqrt(-x^2+1)"),
    ("微积分", "定积分 sqrt(1-x^2) [-1,1]", "integrate(sqrt(1-x^2),x,-1,1)", "1/2*pi"),
    ("微积分", "定积分 sqrt(1-x^2) [0,1]", "integrate(sqrt(1-x^2),x,0,1)", "1/4*pi"),
    ("微积分", "定积分 sin(x) [0,pi]", "integrate(sin(x),x,0,pi)", "2"),
    ("微积分", "定积分 1/x [1,e]", "integrate(1/x,x,1,exp(1))", "1"),
    ("微积分", "定积分浮点求值", "evalf(integrate(sqrt(1-x^2),x,0,1))", "0.785398"),
    ("线性代数", "2x2 行列式", "det([[1,2],[3,4]])", "-2"),
    ("线性代数", "3x3 行列式", "det([[1,2,3],[0,1,4],[5,6,0]])", "1"),
    ("线性代数", "2x2 逆矩阵", "inv([[1,2],[3,4]])", "[[-2, 1], [3/2, -1/2]]"),
    ("线性代数", "矩阵秩", "rank([[1,2],[2,4]])", "1"),
    ("线性代数", "矩阵转置", "tran([[1,2],[3,4]])", "[[1, 3], [2, 4]]"),
    ("线性代数", "矩阵乘法", "[[1,2],[3,4]]*[[1,0],[0,1]]", "[[1, 2], [3, 4]]"),
    ("三角/对数", "sin(pi/6)", "sin(pi/6)", "1/2"),
    ("三角/对数", "cos(pi/3)", "cos(pi/3)", "1/2"),
    ("三角/对数", "tan(pi/4)", "tan(pi/4)", "1"),
    ("三角/对数", "asin(1/2)", "asin(1/2)", "1/6*pi"),
    ("三角/对数", "acos(1/2)", "acos(1/2)", "1/3*pi"),
    ("三角/对数", "atan(1)", "atan(1)", "1/4*pi"),
    ("三角/对数", "exp(0)", "exp(0)", "1"),
    ("三角/对数", "ln(exp(2))", "ln(exp(2))", "2"),
    ("三角/对数", "sqrt(2)^2", "sqrt(2)^2", "2"),
    ("三角/对数", "sqrt(16)", "sqrt(16)", "4"),
    ("数论", "素性判定", "isprime(97)", "true"),
    ("数论", "素因数分解", "ifactors(60)", "[2, 2, 3, 1, 5, 1]"),
    ("数论", "下一个素数", "nextprime(10)", "11"),
    ("变量与函数", "赋值 a:=5", "a:=5", "5"),
    ("变量与函数", "引用变量 a+1", "a+1", "6"),
    ("变量与函数", "函数定义 f(x)", "f(x):=x^2+1", "(x)->x^2+1"),
    ("变量与函数", "函数调用 f(3)", "f(3)", "10"),
]


def run_cas_tests(link):
    link.reset(2.5)
    link.dismiss_splash(1.0)
    link.set_linear_mode(True)
    for cat, name, expr, expected in CAS_CASES:
        r = link.eval(expr, timeout=20)
        got = r.get("result")
        ok = got is not None and (norm(got) == norm(expected)
                                  or norm_comm(got) == norm_comm(expected))
        detail = "%s -> %s (%.2fs)" % (expr, got if got is not None else "TIMEOUT",
                                       r.get("elapsed", 0))
        if not ok and got is not None:
            detail += " [expected %s]" % expected
        record(cat, name, ok, detail)


# --------------------------------------------------------------------------
# B. 界面 / 存储 / 绘图
# --------------------------------------------------------------------------
def fresh_session(link, name="VTEST"):
    link.reset(2.2)
    link.dismiss_splash(0.8)
    link.set_linear_mode(True)
    link.send_key("f5"); time.sleep(0.35)
    for _ in range(3):
        link.send_key("down"); time.sleep(0.08)
    link.send_key("enter"); time.sleep(0.35)
    link.send_text(name); link.send_key("enter"); time.sleep(0.45)
    # 当前会话被修改过时，输入名字后会弹出确认框 "Current session will be lost"
    # （F1: cancel, F5: ok）；深色边框像素约 2000，普通 CAS 屏幕为 0。
    im, _ = link.screenshot()
    if im is not None and sum(im.convert("L").crop((10, 40, 310, 110))
                              .histogram()[:80]) > 1500:
        link.send_key("f5"); time.sleep(0.5)
        link.drain(0.15)
    time.sleep(0.4)
    link.drain(0.15)


def run_ui_tests(link):
    # ---- 1. 截屏压缩 + 基线 ----
    fresh_session(link, "VTEST")
    base, info = link.screenshot()
    base.save(os.path.join(OUTDIR, "01_main.png")) if base else None
    raw_b64 = 320 * 240 * 3 * 4 // 3
    ok = (base is not None and base.size == (320, 240)
          and info.get("png_bytes", 0) < 20000
          and info.get("seconds", 99) < 3.0)
    ratio = raw_b64 / max(1, info.get("b64_bytes", 1))
    record("界面", "设备端PNG截屏+压缩", ok,
           "PNG %dB, base64 %dB (raw %dB, 1/%.0f), %.2fs" %
           (info.get("png_bytes", 0), info.get("b64_bytes", 0), raw_b64,
            ratio, info.get("seconds", 0)))
    if base is None:
        return

    # ---- 2. F1..F5 菜单与关闭 ----
    for kn, label in (("f1", "F1 algebra菜单"), ("f2", "F2 calculus菜单"),
                      ("f3", "F3 plot菜单"), ("f4", "F4 chartab菜单"),
                      ("f5", "F5 File菜单")):
        link.send_key(kn); time.sleep(0.45)
        im, _ = link.screenshot()
        d = diff_pixels(base, im) if im else 0
        if d <= 500:
            # 偶发按键/刷屏未命中：重发一次再截图
            link.send_key(kn); time.sleep(0.5)
            im2, _ = link.screenshot()
            if im2 is not None:
                im = im2
                d = diff_pixels(base, im)
        if im:
            im.save(os.path.join(OUTDIR, "ui_%s.png" % kn))
        link.send_key("esc"); time.sleep(0.35)
        after, _ = link.screenshot()
        closed = diff_pixels(base, after) < 20 if after else False
        record("界面", label, im is not None and d > 500 and closed,
               "diff_px=%d, ESC复原=%s" % (d, closed))

    # ---- 2b. F5 菜单主题化、滚动且不遮挡底部栏 ----
    link.send_key("f5"); time.sleep(0.45)
    menu, _ = link.screenshot()
    if menu:
        menu.save(os.path.join(OUTDIR, "ui_menu_f5.png"))
    base_rgb = base.convert("RGB")
    hi = menu.convert("RGB").getpixel((260, 30)) if menu else None
    bar_same = (menu is not None
                and diff_pixels(base, menu, box=(0, 220, 320, 240)) == 0)
    for _ in range(11):
        link.send_key("down"); time.sleep(0.05)
    time.sleep(0.4)
    scrolled, _ = link.screenshot()
    if scrolled:
        scrolled.save(os.path.join(OUTDIR, "ui_menu_f5_scrolled.png"))
    rows = []
    if scrolled is not None and hi is not None:
        srgb = scrolled.convert("RGB")
        rows = [y for y in range(20, 220) if srgb.getpixel((260, y)) == hi]
    runs, cur = [], []
    for y in rows:
        if cur and y != cur[-1] + 1:
            runs.append(cur)
            cur = []
        cur.append(y)
    if cur:
        runs.append(cur)
    best = max(runs, key=len) if runs else []
    highlight_ok = (len(best) >= 14 and min(best) >= 20 and max(best) <= 209
                    and hi != base_rgb.getpixel((260, 30)))
    bar_same2 = (scrolled is not None
                 and diff_pixels(base, scrolled, box=(0, 220, 320, 240)) == 0)
    moved = diff_pixels(menu, scrolled) if menu and scrolled else 0
    record("界面", "F5 菜单主题化与滚动(不遮底栏)",
           menu is not None and scrolled is not None and bar_same and bar_same2
           and highlight_ok and moved > 200,
           "highlight_rows=%s bar_same=%s/%s moved=%d" %
           ((str(min(best)) + ".." + str(max(best)) + "(" + str(len(best)) + ")") if best else "none",
           bar_same, bar_same2, moved))
    link.send_key("esc"); time.sleep(0.35)
    link.drain(0.1)

    # ---- 3. 其它屏幕 ----
    for kn, label, fn in (
        ("setup", "Setup/Config 屏幕", "ui_setup.png"),
        ("vars", "VARS 变量菜单", "ui_vars.png"),
        ("symb", "MATH 命令目录", "ui_symb.png"),
        ("catalog", "CATALOG 全部命令", "ui_catalog.png"),
        ("matrix", "矩阵模板", "ui_matrix.png"),
    ):
        link.send_key(kn); time.sleep(0.6)
        im, _ = link.screenshot()
        if im:
            im.save(os.path.join(OUTDIR, fn))
        d = diff_pixels(base, im) if im else 0
        record("界面", label, d > 500, "diff_px=%d" % d)
        link.send_key("esc"); time.sleep(0.3)
        # 某些菜单层级可能只退一层，发 F5 取消任何残留确认框
        link.send_key("f5"); time.sleep(0.25)
        link.drain(0.1)

    # 回到干净会话再测绘图
    fresh_session(link, "VTEST")
    base, _ = link.screenshot()
    r = link.eval("plot(sin(x))", timeout=15)
    time.sleep(0.5)
    imp, pinfo = link.screenshot()
    if imp:
        imp.save(os.path.join(OUTDIR, "ui_plot_sin.png"))
        colors = imp.getcolors(maxcolors=100000) or []
        green = sum(c for c, rgb in colors if rgb == (0, 255, 0))
        d = diff_pixels(base, imp)
        # The graph viewport must end above the 20 px bottom bar: x-axis
        # tick marks/labels (green) appear in rows 205..219, nothing green
        # is drawn in the bar rows, and the bar itself is unchanged.
        rgbp = imp.convert("RGB")
        bottom_green = sum(n for n, col in (rgbp.crop((0, 205, 320, 220))
                                            .getcolors(100000) or [])
                           if col == (0, 255, 0))
        bar_green = sum(n for n, col in (rgbp.crop((0, 220, 320, 240))
                                         .getcolors(100000) or [])
                        if col == (0, 255, 0))
        bar_same = diff_pixels(base, imp, box=(0, 220, 320, 240)) == 0
        ok = (r.get("result") is not None and d > 800 and green > 200
              and bottom_green > 50 and bar_green == 0 and bar_same)
        record("界面", "绘图 plot(sin(x))", ok,
               "diff_px=%d, 绿色像素=%d, 底部标签绿=%d, 底栏绿=%d, 底栏不变=%s, 颜色数=%d" %
               (d, green, bottom_green, bar_green, bar_same, len(colors)))
    else:
        record("界面", "绘图 plot(sin(x))", False, str(pinfo))

    # ---- 4. 2D 数学编辑器（2D history 默认开启） ----
    link.reset(2.2); link.dismiss_splash(0.8)
    b0, _ = link.screenshot()
    link.send_text("1/2"); time.sleep(0.9)
    e1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_2d_editor.png"))
    d = diff_pixels(b0, e1) if (b0 and e1) else 0
    record("界面", "2D 数学编辑器/分式模板", d > 600, "diff_px=%d" % d)
    link.send_key("esc"); time.sleep(0.3)

    # ---- 5. 脚本编辑器 (PRGM) ----
    fresh_session(link, "VTEST")
    base, _ = link.screenshot()
    link.send_key("prgm"); time.sleep(0.8)
    im, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_prgm_editor.png"))
    d = diff_pixels(base, im) if (base and im) else 0
    record("界面", "脚本编辑器 (PRGM)", d > 500, "diff_px=%d" % d)
    # 关闭脚本编辑器回到 CAS 屏幕，避免影响下一项会话测试
    link.send_key("esc"); time.sleep(0.35)
    link.send_key("esc"); time.sleep(0.35)
    link.drain(0.15)

    # ---- 6. 会话保存 + 复位后自动恢复 ----
    fresh_session(link, "VSAVE_SRC")
    r = link.eval("6*7", timeout=5)
    # "=>" is KhiCAS's own save-session command (save_session() writes both
    # session.xw and the named session).  A named session asks for F1/F5
    # confirmation before overwriting.
    link.send_text("=>"); link.send_key("enter"); time.sleep(0.45)
    im, _ = link.screenshot()
    if im is not None and sum(im.convert("L").crop((10, 40, 310, 110))
                              .histogram()[:80]) > 1500:
        link.send_key("f1"); time.sleep(0.8)
    saved, _ = link.screenshot()
    link.reset(2.2); link.dismiss_splash(1.4); link.set_linear_mode(True); time.sleep(0.2)
    loaded, _ = link.screenshot()
    # 只比较首条历史行（6*7 与结果 42）："=>" 会留一行命令，其后
    # Session saved 输出不会被保存进状态文件，故不能整屏比较。
    d_hist = diff_pixels(saved, loaded, box=(0, 20, 320, 35), threshold=30) if (saved and loaded) else 99999
    ok = (r.get("result") == "42" and saved is not None and loaded is not None and d_hist < 30)
    record("界面", "保存会话+复位自动恢复", ok,
           "42=%s, 历史行差异=%d px" % (r.get("result"), d_hist))
    saved.save(os.path.join(OUTDIR, "ui_session_saved.png")) if saved else None
    loaded.save(os.path.join(OUTDIR, "ui_session_loaded.png")) if loaded else None


# --------------------------------------------------------------------------
# M. 数学 / 多行输入（默认 2D 数学编辑器）
# --------------------------------------------------------------------------
def run_math_tests(link):
    # 不复位到线性模式：2D history 是出厂默认，分式/幂/矩阵由 2D 编辑器处理。
    link.reset(2.2); link.dismiss_splash(0.9)
    link.set_linear_mode(False); time.sleep(0.2)
    root, _ = link.screenshot()
    root.save(os.path.join(OUTDIR, "ui_math_root.png")) if root else None
    bar_ok, bar_info = bottom_bar_ok(root)

    # ---- 1. 分式模板绘制 + 主题化底部栏 + 2D 菜单标签 ----
    link.send_text("1/2"); time.sleep(0.9)
    ed, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_math_fraction.png"))
    frac_bar = has_horizontal_dark_run(ed, 150, 203, 100, 220, min_run=10) if ed else False
    d_ed = diff_pixels(root, ed) if (root and ed) else 0
    # 2D 编辑器第五个软键是 eval，普通 CAS 是 File；底部栏文字应动态变化。
    d_slot5 = diff_pixels(root, ed, box=(256, 220, 320, 240)) if (root and ed) else 0
    record("数学输入", "2D 分式模板与主题底部栏",
           ed is not None and d_ed > 600 and frac_bar and bar_ok and d_slot5 > 5,
           "diff=%d fraction_bar=%s bar=[%s] eval_label_diff=%d" %
           (d_ed, frac_bar, bar_info, d_slot5))
    link.send_key("esc"); time.sleep(0.3)

    # ---- 2. 2D 分式运算：+/- 必须离开分母，按标准优先级计算 ----
    # 2D 分式模板是所见即所得：直接键入 1/2+1/3 时 +1/3 落在分母内，
    # 这是正常行为（(1)/(2+(1)/(3))=3/7）；要离开分母必须按右方向键。
    # M1 的 ESC 只撤销最后一次编辑；复位后重新进入干净的 2D 模式。
    link.reset(2.2); link.dismiss_splash(0.9)
    link.set_linear_mode(False); time.sleep(0.2)
    r = link.eval("1/2+1/3", timeout=15)
    ok_nested = norm(r.get("result")) == "3/7"
    rr = eval_parts(link, ["1/2", "@right", "+1/3"], timeout=15)
    ok_sum = norm(rr.get("result")) == "5/6"
    link.save_screenshot(os.path.join(OUTDIR, "ui_math_fraction_sum.png"))
    record("数学输入", "2D 分式输入(分母内 3/7, right 后 5/6)",
           ok_nested and ok_sum,
           "1/2+1/3 -> %s; 1/2→right +1/3 -> %s" %
           (r.get("result"), rr.get("result")))

    # ---- 2b. 右方向键离开分母后的乘除：1/2→right *3 与 /3 ----
    rm = eval_parts(link, ["1/2", "@right", "*3"], timeout=10)
    rd = eval_parts(link, ["1/2", "@right", "/3"], timeout=10)
    ok_md = norm(rm.get("result")) == "3/2" and norm(rd.get("result")) == "1/6"
    record("数学输入", "2D 乘除(right 离开分母)", ok_md,
           "1/2→right *3 -> %s, 1/2→right /3 -> %s" %
           (rm.get("result"), rd.get("result")))

    # ---- 3. 2D 幂输入与求值 ----
    r = link.eval("2^10", timeout=10)
    ok_pow = norm(r.get("result")) == "1024"
    link.save_screenshot(os.path.join(OUTDIR, "ui_math_power.png"))
    record("数学输入", "2D 幂输入 2^10", ok_pow,
           "2^10 -> %s (%.2fs)" % (r.get("result"), r.get("elapsed", 0)))

    # ---- 4. 矩阵输入 + 结果占多行，验证 2D 历史不覆盖前一条 ----
    r1 = link.eval("[[1,2],[3,4]]", timeout=15)
    r2 = link.eval("det([[1,2],[3,4]])", timeout=15)
    hist, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_math_history.png"))
    blocks = text_blocks(hist) if hist else 0
    d_hist = diff_pixels(root, hist) if (root and hist) else 0
    ok_mat = (norm(r1.get("result")) == "[[1, 2], [3, 4]]"
              and norm(r2.get("result")) == "-2"
              and blocks >= 4 and d_hist > 500)
    record("数学输入", "2D 矩阵输入与多行历史", ok_mat,
           "matrix=%s det=%s text_blocks=%d diff=%d" %
           (r1.get("result"), r2.get("result"), blocks, d_hist))


# --------------------------------------------------------------------------
# S. Studio 启动器
# --------------------------------------------------------------------------
def run_studio_tests(link):
    # ---- 1. 启动器主屏 ----
    link.reset(2.5)
    home, info = link.screenshot()
    home.save(os.path.join(OUTDIR, "ui_studio_home.png")) if home else None
    blue_card = bool(home and near_color(home.getpixel((16, 70)), (37, 99, 235)))
    colors = len(home.getcolors(maxcolors=100000) or []) if home else 0
    record("Studio", "启动器主屏",
           home is not None and home.size == (320, 240) and blue_card and colors > 8,
           "selected_blue=%s, colors=%d" % (blue_card, colors))
    if home is None:
        return

    # ---- 2. Files 打开与返回 ----
    link.send_key("f2"); time.sleep(0.45)
    files, _ = link.screenshot()
    files.save(os.path.join(OUTDIR, "ui_studio_files.png")) if files else None
    d_files = diff_pixels(home, files, box=(0, 20, 320, 240)) if files else 0
    link.send_key("f5"); time.sleep(0.45)
    back, _ = link.screenshot()
    d_back = diff_pixels(home, back, box=(0, 20, 320, 240)) if back else 99999
    record("Studio", "Files 打开与返回",
           files is not None and d_files > 1000 and d_back < 30,
           "diff_px=%d, back_diff=%d" % (d_files, d_back))

    # ---- 3. Examples 列表与脚本查看 ----
    link.send_key("f3"); time.sleep(0.45)
    ex, _ = link.screenshot()
    ex.save(os.path.join(OUTDIR, "ui_studio_examples.png")) if ex else None
    d_ex = diff_pixels(home, ex, box=(0, 20, 320, 240)) if ex else 0
    link.send_key("f4"); time.sleep(0.45)
    view, _ = link.screenshot()
    view.save(os.path.join(OUTDIR, "ui_studio_example_view.png")) if view else None
    d_view = diff_pixels(ex, view, box=(0, 20, 320, 240)) if (ex and view) else 0
    link.send_key("f5"); time.sleep(0.35)
    link.send_key("f5"); time.sleep(0.45)
    home2, _ = link.screenshot()
    d_home2 = diff_pixels(home, home2, box=(0, 20, 320, 240)) if home2 else 99999
    record("Studio", "Examples 列表与查看",
           ex is not None and view is not None and d_ex > 1000 and d_view > 500 and d_home2 < 30,
           "list_diff=%d, view_diff=%d, back_diff=%d" % (d_ex, d_view, d_home2))

    # ---- 4. Settings 主题切换并还原 ----
    bg0 = home.getpixel((310, 210))
    link.send_key("f5"); time.sleep(0.45)
    st, _ = link.screenshot()
    st.save(os.path.join(OUTDIR, "ui_studio_settings.png")) if st else None
    d_st = diff_pixels(home, st, box=(0, 20, 320, 240)) if st else 0
    link.send_key("enter"); time.sleep(0.45)
    dark, _ = link.screenshot()
    dark.save(os.path.join(OUTDIR, "ui_studio_theme_midnight.png")) if dark else None
    bg_dark = dark.getpixel((310, 210)) if dark else (255, 255, 255)
    link.send_key("enter"); time.sleep(0.45)
    hc, _ = link.screenshot()
    hc.save(os.path.join(OUTDIR, "ui_studio_theme_highcontrast.png")) if hc else None
    bg_hc = hc.getpixel((310, 210)) if hc else (0, 0, 0)
    link.send_key("enter"); time.sleep(0.45)
    backtheme, _ = link.screenshot()
    bg_back = backtheme.getpixel((310, 210)) if backtheme else (0, 0, 0)
    link.send_key("f5"); time.sleep(0.45)
    home3, _ = link.screenshot()
    d_home3 = diff_pixels(home, home3, box=(0, 20, 320, 240)) if home3 else 99999
    dark_ok = sum(bg_dark) < 150
    hc_ok = sum(bg_hc) > 600
    restore_ok = near_color(bg_back, bg0)
    record("Studio", "Settings 主题切换与还原",
           st is not None and d_st > 1000 and dark_ok and hc_ok and restore_ok and d_home3 < 30,
           "settings_diff=%d, dark=%s, highcontrast=%s, restore=%s, back_diff=%d" %
           (d_st, dark_ok, hc_ok, restore_ok, d_home3))

    # ---- 5. Reference 12 项列表滚动（选中第 11 项仍可见） ----
    link.send_key("f4"); time.sleep(0.45)
    ref, _ = link.screenshot()
    ref.save(os.path.join(OUTDIR, "ui_studio_reference.png")) if ref else None
    d_ref = diff_pixels(home, ref, box=(0, 20, 320, 240)) if ref else 0
    link.send_key("enter"); time.sleep(0.45)
    consts, _ = link.screenshot()
    consts.save(os.path.join(OUTDIR, "ui_studio_reference_constants.png")) if consts else None
    for _ in range(10):
        link.send_key("down", delay=0.02); time.sleep(0.03)
    time.sleep(0.3)
    scrolled, _ = link.screenshot()
    scrolled.save(os.path.join(OUTDIR, "ui_studio_reference_scroll.png")) if scrolled else None
    sel_visible = bool(scrolled and near_color(scrolled.getpixel((280, 198)), (37, 99, 235)))
    link.send_key("enter"); time.sleep(0.45)
    detail, _ = link.screenshot()
    detail.save(os.path.join(OUTDIR, "ui_studio_reference_detail.png")) if detail else None
    d_detail = diff_pixels(consts, detail, box=(0, 20, 320, 240)) if (consts and detail) else 0
    link.send_key("f5"); time.sleep(0.3)
    link.send_key("f5"); time.sleep(0.3)
    link.send_key("f5"); time.sleep(0.45)
    home4, _ = link.screenshot()
    d_home4 = diff_pixels(home, home4, box=(0, 20, 320, 240)) if home4 else 99999
    record("Studio", "Reference 列表滚动选择",
           ref is not None and d_ref > 1000 and consts is not None and sel_visible
           and d_detail > 500 and d_home4 < 30,
           "ref_diff=%d, selected_visible=%s, detail_diff=%d, back_diff=%d" %
           (d_ref, sel_visible, d_detail, d_home4))

    # ---- 6. Reference F1 运行示例（evalf(pi)） ----
    link.send_key("f4"); time.sleep(0.4)
    link.send_key("enter"); time.sleep(0.35)
    link.send_key("enter"); time.sleep(0.45)
    link.drain(0.15)
    link.send_key("f1")
    buf, marker, _ = link.read_until(b"#KRES", timeout=8.0)
    buf += link.drain(0.6)
    text = buf.replace(b"\r", b"").decode("utf-8", "replace")
    kres = [ln for ln in text.split("\n") if ln.startswith("#KRES\t")]
    ok_run = any("evalf(pi)" in ln and "3.14159" in ln for ln in kres)
    time.sleep(0.5)
    cas_shot, _ = link.screenshot()
    cas_shot.save(os.path.join(OUTDIR, "ui_studio_ref_run.png")) if cas_shot else None
    record("Studio", "Reference F1 运行示例", ok_run,
           (kres[-1][:110] if kres else text[-110:]).replace("\t", " "))

    # ---- 7. 退出 KhiCAS 返回启动器 ----
    link.send_key("quit"); time.sleep(1.5)
    launcher, _ = link.screenshot()
    launcher.save(os.path.join(OUTDIR, "ui_studio_after_quit.png")) if launcher else None
    back_blue = bool(launcher and near_color(launcher.getpixel((16, 70)), (37, 99, 235)))
    d_cas = diff_pixels(cas_shot, launcher, box=(0, 20, 320, 240)) if (cas_shot and launcher) else 0
    record("Studio", "退出 KhiCAS 返回启动器", back_blue and d_cas > 1000,
           "home_blue=%s, diff_px=%d" % (back_blue, d_cas))

    # ---- 8. 会话跨重启持久化（退出后立即复位） ----
    link.reset(2.5)
    link.send_key("enter"); time.sleep(1.4)
    link.set_linear_mode(True)
    time.sleep(0.2)
    restored, _ = link.screenshot()
    restored.save(os.path.join(OUTDIR, "ui_studio_session_restored.png")) if restored else None
    d_hist = (diff_pixels(cas_shot, restored, box=(0, 24, 320, 235), threshold=40)
              if (cas_shot and restored) else 99999)
    record("Studio", "会话跨重启持久化", restored is not None and d_hist < 60,
           "history_diff=%d px" % d_hist)


# --------------------------------------------------------------------------
# C. 上位机助手
# --------------------------------------------------------------------------
def run_helper_tests():
    try:
        import tkinter as tk
        import khicas_helper as kh
    except Exception as e:
        record("上位机助手", "导入助手模块", False, str(e))
        return

    ids = [k["id"] for k in kh.KEYS_DEF]
    ok_layout = (len(ids) == len(set(ids)) == 50
                 and all(0 <= k["x"] and k["x"] + k["w"] <= 162
                         and 0 <= k["y"] and k["y"] + k["h"] <= 238
                         for k in kh.KEYS_DEF))
    record("上位机助手", "TI-84 CE 键盘布局(50键)", ok_layout,
           "keys=%d, 无重叠越界" % len(ids))

    # 动作映射：2nd/alpha
    kd = {k["id"]: k for k in kh.KEYS_DEF}
    ok_map = (kd["sq"]["sec"] == ("t", "sqrt(")
              and kd["sin"]["sec"] == ("t", "asin(")
              and kd["y="]["prim"][0] == "b" and kd["num0"]["id"] == "num0"
              and kd["y="]["alph"][0] == "b" and kd["y="]["sec"] == ("b", b"\x1b[17~"))
    record("上位机助手", "2nd/alpha 二次功能映射", ok_map,
           "2nd+x^2->sqrt(, 2nd+sin->asin(, 顶排 F1-F5/F6-F10/F11-F15")

    root = tk.Tk()
    root.withdraw()
    app = kh.HelperApp(root)
    try:
        app.worker.post("open", link_port)
        t0 = time.time()
        while time.time() - t0 < 10 and not app.connected:
            root.update(); time.sleep(0.03)
        record("上位机助手", "串口连接(不重板)", app.connected, "端口 %s" % link_port)
        if app.connected:
            # 通过虚拟键盘点击 2+3 ENTER，结果应经 #KRES 镜像回来
            for kid in ("num2", "add", "num3", "enter"):
                app.press_key(kid); time.sleep(0.08)
            t0 = time.time()
            while time.time() - t0 < 5:
                root.update(); time.sleep(0.03)
                if "2+3" in app.result_label.cget("text"):
                    break
            txt = app.result_label.cget("text")
            record("上位机助手", "虚拟键盘输入 2+3", "5" in txt, txt.replace("\n", " "))
            # 2nd + x² 应发送 sqrt(；拼成 sqrt(9) 回车 -> 3
            app.press_key("2nd"); app.press_key("sq")
            app.press_key("num9"); app.press_key("rpar"); app.press_key("enter")
            t0 = time.time()
            while time.time() - t0 < 5:
                root.update(); time.sleep(0.03)
                if "3" in app.result_label.cget("text") and "sqrt" in app.result_label.cget("text"):
                    break
            txt = app.result_label.cget("text")
            record("上位机助手", "2nd+x^2 -> sqrt(9)=3", "3" in txt and "sqrt" in txt,
                   txt.replace("\n", " "))
            # 助手截屏
            app.worker.post("screenshot")
            t0 = time.time()
            while time.time() - t0 < 5 and app.screen_img is None:
                root.update(); time.sleep(0.03)
            info = app.last_screen_info or {}
            record("上位机助手", "助手截屏预览", app.screen_img is not None,
                   "PNG %sB %.2fs" % (info.get("png_bytes"), info.get("seconds", 0)))
    finally:
        try:
            app.worker.post("close"); time.sleep(0.15)
        except Exception:
            pass
        root.destroy()

def run_anysearch_tests():
    try:
        import khicas_helper as kh
    except Exception as e:
        record("上位机助手", "AnySearch 联网搜索", False, str(e))
        return
    # AnySearch 联网搜索
    cli = kh.ANYSEARCH_CLI
    if not os.path.exists(cli):
        record("上位机助手", "AnySearch 联网搜索", False, "缺少 " + cli)
    else:
        try:
            p = subprocess.run([sys.executable, cli, "search",
                                "TI-84 Plus CE keyboard layout", "--max_results", "2"],
                               capture_output=True, text=True, timeout=90,
                               encoding="utf-8", errors="replace")
            out = (p.stdout or "").strip()
            ok = p.returncode == 0 and len(out) > 50
            record("上位机助手", "AnySearch 联网搜索", ok,
                   "exit=%d, 返回 %d 字符" % (p.returncode, len(out)))
        except Exception as e:
            record("上位机助手", "AnySearch 联网搜索", False, str(e))


def main():
    global link_port
    try:
        # Redirected stdout on zh-CN Windows uses GBK, which cannot encode
        # every symbol that can appear in test details; never abort a run on it.
        sys.stdout.reconfigure(errors="replace")
    except Exception:
        pass
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(HERE),
                                                   "logs", "verify_report.json"))
    ap.add_argument("--groups", default="A,B,M,S,C",
                    help="逗号分隔的分组，默认 A,B,M,S,C（纯本地）；可选 D 联网")
    ap.add_argument("--all", action="store_true", help="运行全部分组 A,B,M,S,C,D")
    args = ap.parse_args()
    groups = set() if args.all else set(x.strip().upper() for x in args.groups.split(",") if x.strip())
    if args.all:
        groups = {"A", "B", "M", "S", "C", "D"}
    unknown = groups - {"A", "B", "M", "S", "C", "D"}
    if unknown:
        ap.error("未知分组: " + ",".join(sorted(unknown)))

    link = KhiCasLink(args.port)
    link_port = link.port
    print("KhiCAS 验证开始，串口:", link.port, "分组:", ",".join(sorted(groups)))
    t0 = time.time()
    need_serial = bool(groups & {"A", "B", "M", "S", "C"})
    if need_serial:
        link.open()
    try:
        if "A" in groups:
            run_cas_tests(link)
        if "B" in groups:
            run_ui_tests(link)
        if "M" in groups:
            run_math_tests(link)
        if "S" in groups:
            run_studio_tests(link)
        if need_serial:
            link.close()
        # 助手测试会自己重开串口
        if "C" in groups:
            run_helper_tests()
        if "D" in groups:
            run_anysearch_tests()
    finally:
        try:
            link.close()
        except Exception:
            pass
    passed = sum(1 for r in RESULTS if r["ok"])
    total = len(RESULTS)
    by_cat = {}
    for r in RESULTS:
        c = by_cat.setdefault(r["category"], [0, 0])
        c[1] += 1
        if r["ok"]:
            c[0] += 1
    print("\n===== 汇总: %d/%d 通过, 用时 %.1fs =====" % (passed, total, time.time() - t0))
    for cat, (p, n) in by_cat.items():
        print("  %-10s %d/%d" % (cat, p, n))
    report = {"timestamp": time.strftime("%Y-%m-%d %H:%M:%S"),
              "port": link.port, "passed": passed, "total": total,
              "seconds": time.time() - t0, "results": RESULTS}
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump(report, f, ensure_ascii=False, indent=1)
    print("报告:", args.out)
    sys.exit(0 if passed == total else 1)


if __name__ == "__main__":
    main()
