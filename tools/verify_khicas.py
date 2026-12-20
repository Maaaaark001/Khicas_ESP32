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


def ink_pixels(im, box=(2, 24, 318, 218), threshold=100):
    """Count dark curve/arrow pixels in the KhiCAS 2D graph viewport."""
    if im is None:
        return 0
    h = im.convert("L").crop(box).histogram()
    return sum(h[:threshold])


def graphest_layout_metrics(im):
    """p49 Graphest layout: default view x/y in [-3,3]x[-2,2].

    Expected plot rect x=34..285, y=34..189, bottom tick-label band
    y=192..204, and the Studio softbar starting at y=214.  Check that the gap
    above the bar is untouched (old tick labels leaked into it), the labels
    are present, and the axis names sit beside the real zero axes rather than
    in the old top corners.
    """
    if im is None or im.size != (320, 240):
        return {"ok": False}
    rgb = im.convert("RGB")
    bg = rgb.getpixel((4, 210))
    gap_bad = sum(1 for y in range(205, 214) for x in range(320)
                  if rgb.getpixel((x, y)) != bg)
    tick_ink = sum(1 for y in range(192, 205) for x in range(320)
                   if rgb.getpixel((x, y)) != bg and sum(rgb.getpixel((x, y))) < 540)

    def muted_count(box):
        n = 0
        for y in range(box[1], box[3]):
            for x in range(box[0], box[2]):
                r, g, b = rgb.getpixel((x, y))
                if abs(r - 115) <= 15 and abs(g - 125) <= 15 and abs(b - 139) <= 15:
                    n += 1
        return n

    x_near = muted_count((270, 95, 285, 112))  # above y=0 near its right end
    x_old = muted_count((300, 34, 320, 55))    # former top-right placement
    y_near = muted_count((162, 34, 174, 50))   # right of x=0 at plot top
    y_old = muted_count((34, 34, 50, 52))      # former top-left placement
    return {
        "ok": (gap_bad == 0 and tick_ink > 20 and x_near > 0 and x_old == 0
               and y_near > 0 and y_old == 0),
        "gap_bad": gap_bad, "tick_ink": tick_ink, "x_near": x_near, "x_old": x_old,
        "y_near": y_near, "y_old": y_old,
    }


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
    ("高精度", "evalf(pi,20)", "evalf(pi,20)", "3.1415926535897932385"),
    ("高精度", "evalf(sqrt(2),20)", "evalf(sqrt(2),20)", "1.4142135623730950488"),
    ("高精度", "evalf(exp(1),20)", "evalf(exp(1),20)", "2.7182818284590452354"),
    ("高精度", "evalf(sin(1),20)", "evalf(sin(1),20)", "0.84147098480789650665"),
    ("高精度", "evalf(ln(2),20)", "evalf(ln(2),20)", "0.69314718055994530942"),
    ("四元数", "构造与打印", "quaternion(1,2,3,4)", "quaternion(1,2,3,4)"),
    ("四元数", "i*j=k", "quaternion(0,1,0,0)*quaternion(0,0,1,0)", "quaternion(0,0,0,1)"),
    ("四元数", "一般乘法", "quaternion(1,2,3,4)*quaternion(1,1,1,1)", "quaternion(-8,2,6,4)"),
    ("四元数", "共轭", "conj(quaternion(1,2,3,4))", "quaternion(1,-2,-3,-4)"),
    ("四元数", "模", "abs(quaternion(3,4,0,0))", "5"),
    ("四元数", "整数幂", "quaternion(1,2,3,4)^2", "quaternion(-28,4,6,8)"),
    ("四元数", "逆", "inv(quaternion(1,2,3,4))", "quaternion(1/30,-1/15,-1/10,-2/15)"),
    ("特殊函数", "igamma(1,2)", "igamma(1,2)", "-1/exp(2)+1"),
    ("特殊函数", "igamma(1,2) 数值", "evalf(igamma(1,2))", "0.864665"),
    ("线性代数", "svl 对角阵", "svl([[3,0],[0,4]])", "[3.0, 4.0]"),
    ("线性代数", "svl 一般 2x2", "svl([[1,2],[3,4]])", "[0.365966, 5.46499]"),
    # giac 2.1.0 / hidden-port upstream functions (see _p40.py)
    ("特殊函数", "lgamma(5) 符号", "lgamma(5)", "ln(24)"),
    ("特殊函数", "lgamma(5) 数值", "evalf(lgamma(5))", "3.17805"),
    ("特殊函数", "ugamma(2,3) 数值", "evalf(ugamma(2,3))", "0.199148"),
    ("特殊函数", "调和数 H3", "harmonic(3)", "11/6"),
    ("特殊函数", "广义调和数", "harmonic(2,3)", "49/36"),
    ("特殊函数", "调和数无穷", "harmonic(2,inf)", "1/6*pi^2"),
    ("线性代数", "is_matrix 矩阵", "is_matrix([[1,2],[3,4]])", "true"),
    ("线性代数", "is_matrix 向量", "is_matrix([1,2])", "false"),
    ("特殊函数", "LambertW(1.0)", "LambertW(1.0)", "0.567143"),
    ("特殊函数", "LambertW 分支 -1", "LambertW(-0.1,-1)", "-3.57715"),
    ("微积分", "LambertW 导数", "diff(LambertW(x),x)", "LambertW(x)/x/(1+LambertW(x))"),
    ("级数", "LambertW 泰勒", "taylor(LambertW(x),x,4,0)", "x-x^2+3/2*x^3-8/3*x^4"),
    ("高精度", "evalf(LambertW(1),20)", "evalf(LambertW(1),20)", "0.567143290409783873"),
    ("高精度", "evalf(LambertW(1),50)", "evalf(LambertW(1),50)", "0.56714329040978387299996866221035554975381578718651"),
    ("高精度", "evalf(LambertW(-1/10),20)", "evalf(LambertW(-1/10),20)", "-0.11183255915896296483"),
    ("高精度", "evalf(LambertW(-1/10,-1),20)", "evalf(LambertW(-1/10,-1),20)", "-3.5771520639572972184"),
    # Cephes-backed real Airy and integer-order Bessel functions (_p41.py)
    ("特殊函数", "Airy_Ai(0)", "Airy_Ai(0)", "0.355028"),
    ("特殊函数", "Airy_Ai(1)", "Airy_Ai(1)", "0.135292"),
    ("特殊函数", "Airy_Ai(-1.0)", "Airy_Ai(-1.0)", "0.535561"),
    ("特殊函数", "Airy_Bi(1)", "Airy_Bi(1)", "1.20742"),
    ("特殊函数", "Airy_Ai(x) 符号", "Airy_Ai(x)", "Airy_Ai(x)"),
    ("特殊函数", "BesselJ(0,1)", "BesselJ(0,1)", "0.765198"),
    ("特殊函数", "BesselJ(1,1)", "BesselJ(1,1)", "0.440051"),
    ("特殊函数", "BesselJ(3,50)", "BesselJ(3,50)", "0.0927348"),
    ("特殊函数", "BesselJ(-1,1)", "BesselJ(-1,1)", "-0.440051"),
    ("特殊函数", "BesselY(0,1)", "BesselY(0,1)", "0.088257"),
    ("特殊函数", "BesselY(2,10)", "BesselY(2,10)", "-0.00586808"),
    ("特殊函数", "BesselI(1,1)", "BesselI(1,1)", "0.565159"),
    ("特殊函数", "BesselI(10,-20)", "BesselI(10,-20)", "3.5402e6"),
    ("特殊函数", "BesselK(0,1)", "BesselK(0,1)", "0.421024"),
    ("特殊函数", "BesselK(1,1)", "BesselK(1,1)", "0.601907"),
    ("特殊函数", "BesselK(10,10)", "BesselK(10,10)", "0.00161426"),
    ("特殊函数", "BesselK(50,50)", "BesselK(50,50)", "4.00601e-13"),
    ("特殊函数", "besselJ 小写", "besselJ([1,0])", "0.765198"),
    ("特殊函数", "besselK 小写", "besselK([1,0])", "0.421024"),
    ("特殊函数", "BesselJ 符号", "BesselJ(2,x)", "BesselJ(2,x)"),
    # Cephes misc: Fresnel, Si/Ci, Shi/Chi, Ei/En, Dawson, polylog (_p42.py)
    ("特殊函数", "FresnelS(1)", "FresnelS(1)", "0.438259"),
    ("特殊函数", "FresnelC(1)", "FresnelC(1)", "0.779893"),
    ("特殊函数", "FresnelS(-1)", "FresnelS(-1)", "-0.438259"),
    ("特殊函数", "Si(1)", "Si(1)", "0.946083"),
    ("特殊函数", "Ci(1)", "Ci(1)", "0.337404"),
    ("特殊函数", "Si(-1)", "Si(-1)", "-0.946083"),
    ("特殊函数", "Shi(1)", "Shi(1)", "1.05725"),
    ("特殊函数", "Chi(1)", "Chi(1)", "0.837867"),
    ("特殊函数", "Dawson(1)", "Dawson(1)", "0.53808"),
    ("特殊函数", "Dawson(-2)", "Dawson(-2)", "-0.30134"),
    ("特殊函数", "Ei(1)", "Ei(1)", "1.89512"),
    ("特殊函数", "Ei(-1)", "Ei(-1)", "-0.219384"),
    ("特殊函数", "expn(1,2)", "expn(1,2)", "0.0489005"),
    ("特殊函数", "expn(3,0)", "expn(3,0)", "0.5"),
    ("特殊函数", "polylog(2,0.5)", "polylog(2,0.5)", "0.582241"),
    ("特殊函数", "polylog(3,0.5)", "polylog(3,0.5)", "0.537213"),
    ("特殊函数", "polylog(2,-1)", "polylog(2,-1)", "-0.822467"),
    ("特殊函数", "polylog(3,1)", "polylog(3,1)", "1.20206"),
    ("特殊函数", "polylog(2,0.9)", "polylog(2,0.9)", "1.29971"),
    ("特殊函数", "Si 符号", "Si(x)", "Si(x)"),
    ("特殊函数", "Ci(0) 留符号", "Ci(0)", "Ci(0)"),
    ("特殊函数", "polylog 实轴 x>1 主分支", "evalf(polylog(2,2))", "2.4674-2.17759*i"),
    # Cephes ellf: complete/incomplete elliptic integrals and Jacobi functions
    ("特殊函数", "EllipticK(0.5)", "EllipticK(0.5)", "1.85407"),
    ("特殊函数", "EllipticK(0.9)", "EllipticK(0.9)", "2.57809"),
    ("特殊函数", "EllipticE(0.5)", "EllipticE(0.5)", "1.35064"),
    ("特殊函数", "EllipticE(1)", "EllipticE(1)", "1.0"),
    ("特殊函数", "EllipticF(pi/3,0.5)", "EllipticF(pi/3,0.5)", "1.14243"),
    ("特殊函数", "EllipticE(pi/3,0.5)", "EllipticE(pi/3,0.5)", "0.964951"),
    ("特殊函数", "EllipticF(pi/2,0.5)", "EllipticF(pi/2,0.5)", "1.85407"),
    ("特殊函数", "JacobiSN(1,0.5)", "JacobiSN(1,0.5)", "0.803002"),
    ("特殊函数", "JacobiCN(1,0.5)", "JacobiCN(1,0.5)", "0.595977"),
    ("特殊函数", "JacobiDN(1,0.5)", "JacobiDN(1,0.5)", "0.823161"),
    ("特殊函数", "JacobiAM(1,0.5)", "JacobiAM(1,0.5)", "0.932315"),
    ("特殊函数", "JacobiSN(2,0.8)", "JacobiSN(2,0.8)", "0.993275"),
    ("特殊函数", "JacobiSN(-1,0.5)", "JacobiSN(-1,0.5)", "-0.803002"),
    ("特殊函数", "JacobiSN(1,0)", "JacobiSN(1,0)", "0.841471"),
    ("特殊函数", "EllipticK 符号", "EllipticK(x)", "EllipticK(x)"),
    # _p44: Li logarithmic integral, spline, lsq nonlinear least squares, complex polylog
    ("特殊函数", "Li(2) 对数积分", "Li(2)", "1.04516"),
    ("特殊函数", "Li(0.5)", "Li(0.5)", "-0.378671"),
    ("特殊函数", "Li 列表映射", "Li([2,3])", "[1.04516, 2.16359]"),
    ("数值计算", "spline 三次样条求值", "spline([0,1,2],[1,3,0],1.5)", "1.96875"),
    ("数值计算", "spline 多点求值", "spline([0,1,2],[1,3,0],[0.5,1.5])", "[2.46875, 1.96875]"),
    ("符号代数", "spline 分段多项式", "spline([0,1,2],[1,3,0],x,3)", "[-5/4*x^3+13/4*x+1, 5/4*(x-1)^3-15/4*(x-1)^2-1/2*(x-1)+3]"),
    ("数值计算", "lsq 线性最小二乘", "lsq([0,1,2],[1,4,7],[1,x])", "[1, 3]"),
    ("数值计算", "LSQ 大写线性最小二乘", "LSQ([0,1,2],[1,4,7],[1,x])", "[1, 3]"),
    ("数值计算", "lsq 线性拟合残差", "lsq([u*0+v-1,u*1+v-4,u*2+v-8],[u,v],[0,0])", "[3.5, 0.833333]"),
    ("数值计算", "lsq 非线性指数拟合", "lsq([u*exp(v*0)-2,u*exp(v*1)-2*exp(1),u*exp(v*2)-2*exp(2)],[u,v],[1,0.5])", "[2.0, 1.0]"),
    ("数值计算", "lsq Rosenbrock 残差", "lsq([1-u,10*(v-u^2)],[u,v],[-3,2])", "[1.0, 1.0]"),
    ("特殊函数", "复数 polylog(2,0.5+0.5i)", "evalf(polylog(2,0.5+0.5*i))", "0.453985+0.643767*i"),
    ("特殊函数", "复数 polylog 3 阶", "evalf(polylog(3,0.5+0.5*i))", "0.48616+0.570077*i"),
    ("特殊函数", "复数 polylog 大参数", "evalf(polylog(2,2.0+1.0*i))", "1.18669+2.40774*i"),
    ("特殊函数", "复数 polylog(2,i)", "polylog(2,i)", "-0.205617+0.915966*i"),
    ("特殊函数", "复数 polylog 负阶", "polylog(-1,0.5+0.5*i)", "-1.0+i"),
    ("特殊函数", "polylog(1,2) 对数分支", "evalf(polylog(1,2))", "-3.14159*i"),
    ("特殊函数", "复数 polylog 五阶", "evalf(polylog(5,-4+2*i))", "-3.69814+1.68641*i"),
    # _p45: complex high-precision evalf (software fixed point on ESP32)
    ("高精度", "复数 pi+i 15位", "evalf(pi+i,15)", "3.14159265358979+i"),
    ("高精度", "复数 exp(i) 15位", "evalf(exp(i),15)", "0.54030230586814+0.841470984807897*i"),
    ("高精度", "复数 ln(-1) 15位", "evalf(ln(-1),15)", "3.14159265358979*i"),
    ("高精度", "复数 ln(1/2+i/3) 15位", "evalf(ln(1/2+i/3),15)", "-0.509284790497287+0.588002603547568*i"),
    ("高精度", "复数 asin(1/2+i/3) 15位", "evalf(asin(1/2+i/3),15)", "0.486837051325295+0.368738850932174*i"),
    ("高精度", "复数 LambertW(-1/2) 15位", "evalf(LambertW(-1/2),15)", "-0.794023632344689+0.770111750510379*i"),
    ("高精度", "复数倒数 15位", "evalf(1/(3+4*i),15)", "0.12-0.16*i"),
    ("高精度", "复数复幂 15位", "evalf((1+i)^(2+i),15)", "-0.309743504928494+0.857658012588736*i"),
    # _p45: spline endpoint inclusion and optional extrapolation
    ("数值计算", "spline 左端点", "spline([0,1,2],[1,3,0],0,3)", "1"),
    ("数值计算", "spline 右端点", "spline([0,1,2],[1,3,0],2,3)", "0"),
    ("数值计算", "spline 区间外 undef", "spline([0,1,2],[1,3,0],-1,3)", "undef"),
    ("数值计算", "spline 外推 flag=1", "spline([0,1,2],[1,3,0],-1,3,1)", "-1"),
    ("数值计算", "spline 外推列表", "spline([0,1,2],[1,3,0],[0,1,2,3],3,1)", "[1, 3, 0, -3]"),
    # _p45: lsq weights, fixed variables and diagnostics
    ("数值计算", "lsq fixed=[2]", "lsq([1-u,10*(v-u^2)],[u,v],[-3,2],fixed=[2])", "[-1.41119, 2.0]"),
    ("数值计算", "lsq weights=[1,1,10]", "lsq([u*0+v-1,u*1+v-4,u*2+v-8],[u,v],[0,0],weights=[1,1,10])", "[3.58824, 0.803922]"),
    ("数值计算", "lsq info 诊断", "lsq([u*0+v-1,u*1+v-4,u*2+v-8],[u,v],[0,0],info=1)[1]", "[1, 7, 0.235702, 0.333333]"),
    # _p45: deterministic TinyMT32 PRNG, state save/restore, randperm/sample
    ("随机数", "srand(12345)", "srand(12345)", "12345"),
    ("随机数", "randstate 保存", "rndst:=randstate()", "[12345, 1195025823, 95432512, 2087333467, -719576929, -1888480786, -59179233, 932445695]"),
    ("随机数", "srand 后 rand(100) #1", "rand(100)", "80"),
    ("随机数", "srand 后 rand(100) #2", "rand(100)", "84"),
    ("随机数", "srand(randstate) 恢复", "srand(rndst)", "[12345, 1195025823, 95432512, 2087333467, -719576929, -1888480786, -59179233, 932445695]"),
    ("随机数", "恢复后 rand(100) #1", "rand(100)", "80"),
    ("随机数", "恢复后 rand(100) #2", "rand(100)", "84"),
    ("随机数", "重置 srand(12345)", "srand(12345)", "12345"),
    ("随机数", "randseed 查询", "randseed()", "12345"),
    ("随机数", "固定种子 rand(100) #1", "rand(100)", "80"),
    ("随机数", "固定种子 rand(100) #2", "rand(100)", "84"),
    ("随机数", "固定种子 rand(100) #3", "rand(100)", "36"),
    ("随机数", "randperm(6)", "randperm(6)", "[1, 4, 3, 5, 0, 2]"),
    ("随机数", "sample 无放回", "sample([1,2,3,4,5],3,false)", "[3, 1, 2]"),
    ("随机数", "sample 加权有放回", "sample([1,2,3],6,[1,2,3],true)", "[3, 2, 3, 3, 3, 1]"),
    ("随机数", "固定种子 rand() 浮点", "rand()", "0.304905"),
    # _p47: Jacobi/Gegenbauer, logistic/lognormal distributions, real-order Bessel, high-precision erf/erfc
    ("正交多项式", "JacobiP P0", "JacobiP(0,0,0,x)", "1"),
    ("正交多项式", "JacobiP P1", "JacobiP(1,0,0,x)", "x"),
    ("正交多项式", "JacobiP P2 Legendre", "JacobiP(2,0,0,x)", "3/2*x^2-1/2"),
    ("正交多项式", "JacobiP 一般参数展开", "JacobiP(3,1,2,x)", "21/2*x^3-7/2*x^2-7/2*x+1/2"),
    ("正交多项式", "JacobiP 数值", "evalf(JacobiP(3,1,2,0.5))", "-0.8125"),
    ("正交多项式", "Gegenbauer C2^1", "Gegenbauer(2,1,x)", "4*x^2-1"),
    ("正交多项式", "Gegenbauer C3^2", "Gegenbauer(3,2,x)", "32*x^3-12*x"),
    ("正交多项式", "Gegenbauer 数值", "evalf(Gegenbauer(3,2,0.5))", "-2.0"),
    ("概率分布", "logisticd 密度", "evalf(logisticd(0))", "0.25"),
    ("概率分布", "logisticd 位置尺度", "evalf(logisticd(0,2,3))", "0.0747191"),
    ("概率分布", "logisticd_cdf", "evalf(logisticd_cdf(0))", "0.5"),
    ("概率分布", "logisticd_icdf", "evalf(logisticd_icdf(0.75))", "1.09861"),
    ("概率分布", "lognormald 密度", "evalf(lognormald(1))", "0.398942"),
    ("概率分布", "lognormald 参数", "evalf(lognormald(2,0.5,0.7))", "0.274315"),
    ("概率分布", "lognormald_cdf", "evalf(lognormald_cdf(2,0.5,0.7))", "0.608697"),
    ("概率分布", "lognormald_icdf", "evalf(lognormald_icdf(0.9))", "3.60222"),
    ("特殊函数", "BesselJ(0.5,1)", "evalf(BesselJ(0.5,1))", "0.671397"),
    ("特殊函数", "BesselJ(1.5,2)", "evalf(BesselJ(1.5,2))", "0.491294"),
    ("特殊函数", "BesselJ(-0.5,1)", "evalf(BesselJ(-0.5,1))", "0.431099"),
    ("特殊函数", "BesselY(0.5,1)", "evalf(BesselY(0.5,1))", "-0.431099"),
    ("特殊函数", "BesselY(1.5,2)", "evalf(BesselY(1.5,2))", "-0.395623"),
    ("特殊函数", "BesselI(0.5,1)", "evalf(BesselI(0.5,1))", "0.937675"),
    ("特殊函数", "BesselI(-0.5,1)", "evalf(BesselI(-0.5,1))", "1.2312"),
    ("特殊函数", "BesselK(0.5,1)", "evalf(BesselK(0.5,1))", "0.461069"),
    ("特殊函数", "BesselK(1.5,1)", "evalf(BesselK(1.5,1))", "0.922137"),
    ("特殊函数", "BesselK(2.5,2)", "evalf(BesselK(2.5,2))", "0.389798"),
    ("高精度", "erf(1) 20位", "evalf(erf(1),20)", "0.84270079294971486934"),
    ("高精度", "erf(2) 20位", "evalf(erf(2),20)", "0.99532226501895273416"),
    ("高精度", "erfc(1) 20位", "evalf(erfc(1),20)", "0.15729920705028513066"),
    ("高精度", "erfc(3) 20位", "evalf(erfc(3),20)", "0.000022090496998585441373"),
    ("高精度", "erfc(-1) 20位", "evalf(erfc(-1),20)", "1.8427007929497148693"),
    ("采样与热图", "sampletable 范围/步长行数", "size(sampletable(x^2,x=0..2,stepsize=0.5))", "5"),
    ("采样与热图", "sampletable 0.1 步长", "size(sampletable(x^2,x=0..2,stepsize=0.1))", "21"),
    ("采样与热图", "sampletable 负范围/步长", "sampletable(x^2,x=-1..1,stepsize=0.5)[1][0]", "-0.5"),
    ("采样与热图", "sampletable 首步值", "sampletable(x^2,x=0..2,stepsize=0.5)[1][1]", "0.25"),
    ("采样与热图", "sampletable 中段值", "sampletable(x^2,x=0..2,stepsize=0.5)[3][1]", "2.25"),
    ("采样与热图", "sampletable 位置步长", "sampletable(x^2,x=0..2,0.5)[1][1]", "0.25"),
    ("采样与热图", "sampletable n=4", "size(sampletable(x^2,x=0..2,n=4))", "5"),
    ("采样与热图", "sampletable sin 采样", "sampletable(sin(x),x=0..pi,n=4)[3][1]", "0.707107"),
    ("采样与热图", "tableplot 单迹 marker", "type(tableplot([[0,0],[1,1],[2,4]]))", "algebraic"),
    ("采样与热图", "tableplot 多列 marker", "type(tableplot([[0,0,1],[1,1,2],[2,4,3]]))", "algebraic"),
    ("采样与热图", "heatmap 矩阵 marker", "type(heatmap([[1,2],[3,4]],cmap=plasma))", "algebraic"),
    ("采样与热图", "heatmap 函数 marker", "type(heatmap(x+y,x=0..1,y=0..1,nx=5,ny=4,cmap=turbo))", "algebraic"),
    ("采样与热图", "plotheatmap 别名", "type(plotheatmap([[1,2],[3,4]],cmap=gray))", "algebraic"),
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
        # Exclude the top status bar: its clock can tick to the next minute while the menu is open.
        closed = diff_pixels(base, after, box=(0, 20, 320, 240)) < 20 if after else False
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

    # ---- 3b. 3D 曲面绘图（自定义高度场渲染器 + 主题底栏） ----
    fresh_session(link, "VTEST")
    base3, _ = link.screenshot()
    r3 = link.eval("plot3d(sin(x)*cos(y),x=-3..3,y=-3..3,grid=17)", timeout=25)
    time.sleep(0.9)
    shots3 = {}
    shot3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot3d_initial.png"))
    shots3["initial"] = shot3

    def _surface_pixels(im3):
        if im3 is None:
            return 0
        cols = im3.convert("RGB").crop((0, 20, 320, 220)).getcolors(1000000) or []
        return sum(n for n, col in cols if max(col) - min(col) > 30)

    def _bar_theme_ok(im3):
        if im3 is None:
            return False
        rgb = im3.convert("RGB")
        return (all(rgb.getpixel((x, 220)) == (0, 0, 255) for x in range(0, 320, 17))
                and all(rgb.getpixel((x, 239)) == (16, 24, 32) for x in range(0, 320, 17)))

    d3 = diff_pixels(base3, shot3) if (base3 is not None and shot3 is not None) else 0
    surf3 = _surface_pixels(shot3)
    bar_theme = _bar_theme_ok(shot3)
    bar_changed = (base3 is not None and shot3 is not None
                   and diff_pixels(base3, shot3, box=(0, 220, 320, 240)) > 100)
    ok3a = (r3.get("result") is not None and d3 > 2000 and surf3 > 3000
            and bar_theme and bar_changed)
    record("界面", "3D 曲面绘图 plot3d(主题底栏)", ok3a,
           "diff_px=%d, 彩色曲面px=%d, 底栏主题=%s, 底栏标签更新=%s, 颜色数=%d" %
           (d3, surf3, bar_theme, bar_changed,
            len(shot3.convert("RGB").crop((0, 20, 320, 220)).getcolors(1000000) or [])
            if shot3 is not None else 0))

    for key3, name3, wait3 in (("right", "rotated", 0.6), ("f1", "wire", 0.6),
                               ("f2", "zoom_in", 0.6), ("f3", "zoom_out", 0.6),
                               ("f4", "axes_off", 0.6), ("f5", "reset", 0.8)):
        link.send_key(key3)
        time.sleep(wait3)
        im3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot3d_%s.png" % name3))
        shots3[name3] = im3
    rot3, wire3, zin3, zout3, axes3, reset3 = [shots3.get(k) for k in
        ("rotated", "wire", "zoom_in", "zoom_out", "axes_off", "reset")]
    d_rot = diff_pixels(shot3, rot3) if (shot3 is not None and rot3 is not None) else 0
    d_wire = diff_pixels(rot3, wire3) if (rot3 is not None and wire3 is not None) else 0
    d_zin = diff_pixels(wire3, zin3) if (wire3 is not None and zin3 is not None) else 0
    d_zout = diff_pixels(zin3, zout3) if (zin3 is not None and zout3 is not None) else 0
    d_axes = diff_pixels(zout3, axes3) if (zout3 is not None and axes3 is not None) else 0
    d_reset = diff_pixels(shot3, reset3) if (shot3 is not None and reset3 is not None) else 99999
    bars_ok = all(_bar_theme_ok(shots3.get(k)) for k in
                  ("rotated", "wire", "zoom_in", "axes_off"))
    surf_zoom = _surface_pixels(zin3)
    link.send_key("exit")
    time.sleep(0.8)
    link.drain(0.3)
    exit3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot3d_exit.png"))
    after3 = link.eval("2+2", timeout=10)
    ok3b = (d_rot > 5000 and d_wire > 1000 and d_zin > 2000 and d_zout > 1000
            and d_axes > 500 and d_reset == 0 and bars_ok
            and surf_zoom > surf3 and exit3 is not None
            and after3.get("result") == "4")
    record("界面", "3D 旋转/线框/缩放/重置/退出", ok3b,
           "rot=%d wire=%d zoom+=%d zoom-=%d axes=%d reset=%d, 放大曲面px=%d, 底栏保持=%s, 退出2+2=%s" %
           (d_rot, d_wire, d_zin, d_zout, d_axes, d_reset, surf_zoom, bars_ok,
            after3.get("result")))


    # ---- 3c. p46：参数曲面 / 隐式曲面 / 等高线 / PNG 导出 ----
    fresh_session(link, "VTEST")
    rp = link.eval("plotparam3d([cos(u)*cos(v),sin(u)*cos(v),sin(v)],u=-pi..pi,v=-pi/2..pi/2,grid=15)", timeout=35)
    time.sleep(1.0)
    p0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam3d_initial.png"))
    ppix = _surface_pixels(p0)
    pbar = _bar_theme_ok(p0)
    link.send_key("right"); time.sleep(0.6)
    p1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam3d_rotated.png"))
    link.send_key("f1"); time.sleep(0.6)
    p2, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam3d_wire.png"))
    link.send_key("f5"); time.sleep(0.8)
    p3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam3d_reset.png"))
    dprot = diff_pixels(p0, p1) if (p0 is not None and p1 is not None) else 0
    dpwire = diff_pixels(p1, p2) if (p1 is not None and p2 is not None) else 0
    dpreset = diff_pixels(p0, p3) if (p0 is not None and p3 is not None) else 99999
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    ap = link.eval("2+2", timeout=10)
    record("界面", "3D 参数曲面 plotparam3d(旋转/线框/重置)",
           rp.get("result") is not None and ppix > 2000 and pbar and dprot > 2000
           and dpwire > 400 and dpreset == 0 and ap.get("result") == "4",
           "彩色px=%d 底栏=%s 旋转diff=%d 线框diff=%d 重置diff=%d 退出2+2=%s" %
           (ppix, pbar, dprot, dpwire, dpreset, ap.get("result")))

    fresh_session(link, "VTEST")
    ri = link.eval("implicitplot3d(x^2+y^2+z^2-1,x=-1.5..1.5,y=-1.5..1.5,z=-1.5..1.5,grid=11)", timeout=45)
    time.sleep(1.0)
    i0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotimplicit3d_initial.png"))
    ipix = _surface_pixels(i0)
    ibar = _bar_theme_ok(i0)
    link.send_key("right"); time.sleep(0.6)
    i1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotimplicit3d_rotated.png"))
    link.send_key("f1"); time.sleep(0.6)
    i2, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotimplicit3d_wire.png"))
    link.send_key("f5"); time.sleep(0.8)
    i3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotimplicit3d_reset.png"))
    dirot = diff_pixels(i0, i1) if (i0 is not None and i1 is not None) else 0
    diwire = diff_pixels(i1, i2) if (i1 is not None and i2 is not None) else 0
    direset = diff_pixels(i0, i3) if (i0 is not None and i3 is not None) else 99999
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    ai = link.eval("2+2", timeout=10)
    record("界面", "3D 隐式曲面 implicitplot3d(旋转/线框/重置)",
           ri.get("result") is not None and ipix > 1500 and ibar and dirot > 1000
           and diwire > 400 and direset == 0 and ai.get("result") == "4",
           "彩色px=%d 底栏=%s 旋转diff=%d 线框diff=%d 重置diff=%d 退出2+2=%s" %
           (ipix, ibar, dirot, diwire, direset, ai.get("result")))

    fresh_session(link, "VTEST")
    rc = link.eval("plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=8)", timeout=35)
    time.sleep(1.0)
    c0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_initial.png"))
    cpix = _surface_pixels(c0)
    cbar = _bar_theme_ok(c0)
    link.send_key("right"); time.sleep(0.6)
    c1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_rotated.png"))
    link.send_key("f1"); time.sleep(0.6)
    c2, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_thin.png"))
    link.send_key("f5"); time.sleep(0.8)
    c3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_reset.png"))
    dcrot = diff_pixels(c0, c1) if (c0 is not None and c1 is not None) else 0
    dcthin = diff_pixels(c1, c2) if (c1 is not None and c2 is not None) else 0
    dcreset = diff_pixels(c0, c3) if (c0 is not None and c3 is not None) else 99999
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    ac = link.eval("2+2", timeout=10)
    record("界面", "3D 等高线 plotcontour3d(旋转/粗细/重置)",
           rc.get("result") is not None and cpix > 1200 and cbar and dcrot > 500
           and dcthin > 200 and dcreset == 0 and ac.get("result") == "4",
           "彩色px=%d 底栏=%s 旋转diff=%d 粗细diff=%d 重置diff=%d 退出2+2=%s" %
           (cpix, cbar, dcrot, dcthin, dcreset, ac.get("result")))

    fresh_session(link, "VTEST")
    rcf = link.eval("plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=8,fill=1,grid=31)", timeout=35)
    time.sleep(1.0)
    cf0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_filled.png"))
    cfpix = _surface_pixels(cf0)
    cbar = _bar_theme_ok(cf0)
    cf_bar_col = cf_box_white = cf_left_dark = cf_bot_dark = 0
    if cf0 is not None:
        barcols = cf0.crop((303, 42, 317, 178)).getcolors(10000) or []
        cf_bar_col = sum(n for n, c in barcols if max(c) - min(c) > 30)
        boxcols = cf0.crop((266, 32, 320, 192)).getcolors(10000) or []
        cf_box_white = sum(n for n, c in boxcols if min(c) > 230)
        cf_left_dark = sum(cf0.crop((0, 30, 110, 220)).convert("L").histogram()[:80])
        cf_bot_dark = sum(cf0.crop((90, 190, 320, 220)).convert("L").histogram()[:80])
    link.send_key("f1"); time.sleep(0.8)
    cf1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_filled_wire.png"))
    cfwire = diff_pixels(cf0, cf1) if (cf0 is not None and cf1 is not None) else 0
    link.send_key("right"); time.sleep(0.8)
    cf2, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_filled_rotated.png"))
    cfrot = diff_pixels(cf1, cf2) if (cf1 is not None and cf2 is not None) else 0
    link.send_key("f5"); time.sleep(0.9)
    cf3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotcontour3d_filled_reset.png"))
    # Exclude the top 20 px status bar: its clock can tick over between two captures.
    cfreset = diff_pixels(cf0, cf3, box=(0, 20, 320, 240)) if (cf0 is not None and cf3 is not None) else 99999
    link.send_key("exit"); time.sleep(0.8); link.drain(0.2)
    acf = link.eval("2+2", timeout=10)
    record("界面", "3D 填色等高线/色标/刻度与线框切换",
           rcf.get("result") is not None and cfpix > 8000 and cbar and cf_bar_col > 600
           and cf_box_white > 3000 and cf_left_dark > 300 and cf_bot_dark > 80
           and cfwire > 500 and cfrot > 1000 and cfreset == 0 and acf.get("result") == "4",
           "彩色px=%d 色标彩色px=%d 色标白框px=%d 左/下刻度墨迹=%d/%d 线框diff=%d 旋转diff=%d 重置diff=%d 退出=%s" %
           (cfpix, cf_bar_col, cf_box_white, cf_left_dark, cf_bot_dark, cfwire, cfrot, cfreset, acf.get("result")))

    fresh_session(link, "VTEST")
    re3 = link.eval("plot3d(sin(x)*cos(y),x=-3..3,y=-3..3,grid=17)", timeout=25)
    time.sleep(0.9)
    e0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot3d_export_before.png"))
    link.send_key("sto"); time.sleep(2.0)
    e1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot3d_export.png"))
    dtoast = diff_pixels(e0, e1, box=(0, 20, 320, 48)) if (e0 is not None and e1 is not None) else 0
    ebar = (_bar_theme_ok(e1) and diff_pixels(e0, e1, box=(0, 220, 320, 240)) == 0) if (e0 is not None and e1 is not None) else False
    link.send_key("right"); time.sleep(0.5)
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    ae = link.eval("2+2", timeout=10)
    link.send_key("quit"); time.sleep(1.5); link.drain(0.2)
    link.send_key("f2"); time.sleep(0.7)
    ef, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot3d_studio_files.png"))
    link.send_key("f5"); time.sleep(0.45)
    link.send_key("enter"); time.sleep(1.4)
    link.set_linear_mode(True); time.sleep(0.2); link.drain(0.2)
    record("界面", "3D 绘图 STO> 导出 PNG",
           re3.get("result") is not None and dtoast > 80 and ebar
           and ae.get("result") == "4" and ef is not None,
           "提示区diff=%d 底栏保持=%s 退出后2+2=%s Studio列表截图=%s" %
           (dtoast, ebar, ae.get("result"), ef is not None))

    # ---- 3d. p47：2D 参数/极坐标、ODE 方向场/解曲线与 STO> 导出 ----
    fresh_session(link, "VTEST")
    base2d, _ = link.screenshot()
    rpa = link.eval("plotparam([cos(t),sin(t)],t=0..6.283)", timeout=20)
    time.sleep(0.75)
    p2d, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam2d.png"))
    d2d = diff_pixels(base2d, p2d) if (base2d is not None and p2d is not None) else 0
    inkpa = ink_pixels(p2d); barpa = _bar_theme_ok(p2d)
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    rpo = link.eval("plotpolar(sin(3*t),t=0..6.283)", timeout=20)
    time.sleep(0.75)
    po2d, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotpolar2d.png"))
    inkpo = ink_pixels(po2d); barpo = _bar_theme_ok(po2d)
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    record("界面", "2D 参数/极坐标绘图(plotparam/plotpolar)",
           rpa.get("result") is not None and rpo.get("result") is not None and d2d > 800
           and inkpa > 250 and inkpo > 250 and barpa and barpo,
           "参数diff=%d 墨迹=%d 极坐标墨迹=%d 底栏=%s/%s" %
           (d2d, inkpa, inkpo, barpa, barpo))

    fresh_session(link, "VTEST")
    basef, _ = link.screenshot()
    rf = link.eval("plotfield(y-x,[x,y])", timeout=20)
    time.sleep(0.75)
    fld, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotfield.png"))
    inkf = ink_pixels(fld); barf = _bar_theme_ok(fld)
    dfield = diff_pixels(basef, fld) if (basef is not None and fld is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    ro = link.eval("plotode(y-x,[x,y],[0,1])", timeout=20)
    time.sleep(0.75)
    ode, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotode.png"))
    inko = ink_pixels(ode); baro = _bar_theme_ok(ode)
    dode = diff_pixels(fld, ode) if (fld is not None and ode is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    aode = link.eval("2+2", timeout=10)
    record("界面", "2D 方向场与 ODE 曲线(plotfield/plotode)",
           rf.get("result") is not None and ro.get("result") is not None and dfield > 500
           and inkf > 200 and inko > 150 and dode > 150 and barf and baro
           and aode.get("result") == "4",
           "方向场diff=%d 墨迹=%d 解曲线墨迹=%d 两图diff=%d 底栏=%s/%s 退出=%s" %
           (dfield, inkf, inko, dode, barf, baro, aode.get("result")))

    fresh_session(link, "VTEST")
    rex = link.eval("plot(sin(x))", timeout=20)
    time.sleep(0.75)
    ex0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_export_before.png"))
    link.send_key("sto"); time.sleep(1.2)
    ex1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_export.png"))
    dex = diff_pixels(ex0, ex1, box=(0, 220, 320, 240)) if (ex0 is not None and ex1 is not None) else 99999
    link.send_key("right"); time.sleep(0.4)
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    aex = link.eval("2+2", timeout=10)
    link.send_key("quit"); time.sleep(1.5); link.drain(0.2)
    link.send_key("f2"); time.sleep(0.7)
    exf, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_studio_files.png"))
    link.send_key("f5"); time.sleep(0.5)
    record("界面", "2D 绘图 STO> 导出 PNG",
           rex.get("result") is not None and dex == 0 and aex.get("result") == "4" and exf is not None,
           "STO后底栏保持=%s 退出2+2=%s Studio列表截图=%s" % (dex == 0, aex.get("result"), exf is not None))


    # ---- 3e. p48：2D 多迹分色、轴标签/刻度、游标 HUD、采样表绘图与热图 ----
    fresh_session(link, "VTEST")
    bm0, _ = link.screenshot()
    rm = link.eval("plot([sin(x),cos(x),x/3,-x/3],x=-6..6)", timeout=20)
    time.sleep(0.95)
    m0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_multi.png"))
    def _color_n(im, target, tol=8):
        if im is None:
            return 0
        return sum(n for n, c in (im.convert("RGB").getcolors(1000000) or [])
                   if all(abs(int(a) - int(b)) <= tol for a, b in zip(c, target)))
    dm0 = diff_pixels(bm0, m0) if (bm0 is not None and m0 is not None) else 0
    blue_m = _color_n(m0, (0, 0, 255))
    magenta_m = _color_n(m0, (255, 0, 255))
    ylbl_m = xlbl_m = ticks_m = hud_m = hud_m1 = 0
    if m0 is not None:
        rgbm = m0.convert("RGB")
        # p48b: for symmetric x=-6..6, x=0 is at screen column 160; y must sit
        # beside the top of that vertical axis, not in an unrelated corner.
        axis_x = 160
        ylbl_m = sum(n for n, c in (rgbm.crop((axis_x + 4, 20, axis_x + 11, 32)).getcolors(10000) or []) if max(c) < 100)
        best_g = -1
        for yy in range(50, 190):
            gc = sum(1 for xx in range(4, 316) if rgbm.getpixel((xx, yy)) == (0, 255, 0))
            if gc > best_g:
                best_g, axis_y = gc, yy
        if best_g > 100:
            ticks_m = sum(1 for xx in range(4, 316) if max(rgbm.getpixel((xx, axis_y))) < 80)
            xlbl_m = sum(n for n, c in (rgbm.crop((279, axis_y + 4, 286, axis_y + 13)).getcolors(10000) or []) if max(c) < 100)
        hud_m = sum(n for n, c in (rgbm.crop((0, 198, 320, 217)).getcolors(10000) or []) if max(c) < 100)
    link.send_key("right"); time.sleep(0.5)
    m1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_multi_cursor.png"))
    hud_m1 = diff_pixels(m0, m1, box=(0, 198, 320, 217)) if (m0 is not None and m1 is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    am = link.eval("2+2", timeout=10)
    record("界面", "2D 多曲线分色/轴标签/刻度/游标读数",
           rm.get("result") is not None and dm0 > 1000 and blue_m > 100 and magenta_m > 100
           and ylbl_m > 2 and xlbl_m > 2 and ticks_m > 5 and hud_m > 30 and hud_m1 > 30
           and am.get("result") == "4",
           "diff=%d 蓝=%d 品红=%d y/x标签px=%d/%d 零轴刻度px=%d HUD墨迹=%d 游标HUDdiff=%d 退出2+2=%s" %
           (dm0, blue_m, magenta_m, ylbl_m, xlbl_m, ticks_m, hud_m, hud_m1, am.get("result")))

    fresh_session(link, "VTEST")
    rz = link.eval("plot(sin(30*x),x=-1..1)", timeout=20)
    time.sleep(0.9)
    zz0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_zoom_before.png"))
    for _ in range(3):
        link.write(b"+"); time.sleep(0.82)
    zz3, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_zoom_in.png"))
    dzoom = diff_pixels(zz0, zz3) if (zz0 is not None and zz3 is not None) else 0
    inkzoom = ink_pixels(zz3)
    # F5 View/Trace menu: Down selects Right (pan); this is a real window move.
    link.send_key("f5"); time.sleep(0.4); link.send_key("down"); time.sleep(0.1)
    link.send_key("enter"); time.sleep(0.9)
    zzp, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_zoom_pan.png"))
    dzoompan = diff_pixels(zz3, zzp) if (zz3 is not None and zzp is not None) else 0
    link.write(b"*"); time.sleep(0.9)
    zzr, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_zoom_reset.png"))
    dzoomreset = (diff_pixels(zz0, zzr, box=(0, 20, 320, 240))
                  if (zz0 is not None and zzr is not None) else 99999)
    link.write(b"-"); time.sleep(0.85)
    zzo, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plot2d_zoom_out.png"))
    dzoomout = diff_pixels(zz0, zzo) if (zz0 is not None and zzo is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    az = link.eval("2+2", timeout=10)
    record("界面", "2D 缩放/平移后按新边界重采样",
           rz.get("result") is not None and dzoom > 800 and inkzoom > 150
           and dzoompan > 300 and dzoomout > 800 and dzoomreset < 500 and az.get("result") == "4",
           "放大3步diff=%d 墨迹=%d F5平移diff=%d 缩小diff=%d 自动复位diff=%d(轨迹读数条差异) 退出2+2=%s" %
           (dzoom, inkzoom, dzoompan, dzoomout, dzoomreset, az.get("result")))

    fresh_session(link, "VTEST")
    rpc = link.eval("plotparam([cos(t),sin(t)],t=0..6.283)", timeout=20)
    time.sleep(0.95)
    pc0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam2d_cursor0.png"))
    link.send_key("right"); time.sleep(0.5)
    pc1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_plotparam2d_cursor1.png"))
    pch0 = pch1 = 0
    if pc0 is not None:
        pch0 = sum(n for n, c in (pc0.convert("RGB").crop((0, 198, 320, 217)).getcolors(10000) or []) if max(c) < 100)
    pch1 = diff_pixels(pc0, pc1, box=(0, 198, 320, 217)) if (pc0 is not None and pc1 is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    apc = link.eval("2+2", timeout=10)
    record("界面", "2D 参数曲线游标 t 读数",
           rpc.get("result") is not None and pch0 > 30 and pch1 > 30 and apc.get("result") == "4",
           "HUD墨迹=%d 游标HUDdiff=%d 退出2+2=%s" % (pch0, pch1, apc.get("result")))

    fresh_session(link, "VTEST")
    bt0, _ = link.screenshot()
    rt = link.eval("tableplot(sampletable(sin(x),x=0..2*pi,n=25))", timeout=25)
    time.sleep(1.2)
    tp0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_tableplot.png"))
    dtp = diff_pixels(bt0, tp0) if (bt0 is not None and tp0 is not None) else 0
    tblue = _color_n(tp0, (0, 0, 255))
    tbar = _bar_theme_ok(tp0)
    tink = ink_pixels(tp0)
    link.send_key("f1"); time.sleep(0.6)
    tp1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_tableplot_points.png"))
    dtptoggle = diff_pixels(tp0, tp1) if (tp0 is not None and tp1 is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    atp = link.eval("2+2", timeout=10)
    record("界面", "采样表绘图 tableplot(sampletable)",
           rt.get("result") is not None and dtp > 1500 and tblue > 600 and tbar and tink > 200
           and dtptoggle > 20 and atp.get("result") == "4",
           "diff=%d 曲线蓝px=%d 底栏主题=%s 墨迹=%d F1点切换diff=%d 退出2+2=%s" %
           (dtp, tblue, tbar, tink, dtptoggle, atp.get("result")))

    fresh_session(link, "VTEST")
    bh0, _ = link.screenshot()
    rhm = link.eval("heatmap(sin(x)*cos(y),x=-3..3,y=-3..3,nx=25,ny=21,cmap=plasma)", timeout=35)
    time.sleep(2.2)
    hm0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_heatmap_plasma.png"))
    dhm = diff_pixels(bh0, hm0) if (bh0 is not None and hm0 is not None) else 0
    hm_color = hm_bar = hm_ticks = 0
    if hm0 is not None:
        rg = hm0.convert("RGB")
        hm_color = sum(n for n, c in (rg.crop((32, 36, 265, 204)).getcolors(1000000) or []) if max(c) - min(c) > 30)
        hm_bar = sum(n for n, c in (rg.crop((300, 44, 310, 177)).getcolors(10000) or []) if max(c) - min(c) > 30)
        hm_ticks = sum(n for n, c in (rg.crop((264, 36, 300, 204)).getcolors(10000) or []) if max(c) < 100)
    hmbar = _bar_theme_ok(hm0)
    link.send_key("f1"); time.sleep(1.1)
    hm1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_heatmap_inferno.png"))
    dhmp = diff_pixels(hm0, hm1) if (hm0 is not None and hm1 is not None) else 0
    link.send_key("exit"); time.sleep(0.7); link.drain(0.2)
    ahm = link.eval("2+2", timeout=10)
    record("界面", "2D 热图 heatmap 色标/调色板/刻度",
           rhm.get("result") is not None and dhm > 5000 and hm_color > 8000 and hm_bar > 700
           and hm_ticks > 100 and hmbar and dhmp > 3000 and ahm.get("result") == "4",
           "diff=%d 热区彩色px=%d 色标彩色px=%d 色标刻度墨迹=%d 底栏主题=%s F1换色diff=%d 退出2+2=%s" %
           (dhm, hm_color, hm_bar, hm_ticks, hmbar, dhmp, ahm.get("result")))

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
    # p48: all nine apps are on one page (no PgDn page switch); Themes moved into Settings.
    if home is not None:
        link.send_key("pgdn"); time.sleep(0.45)
        home_pg, _ = link.screenshot()
        single_page = bool(home_pg is not None and diff_pixels(home, home_pg, box=(0, 20, 320, 240)) < 30)
    else:
        single_page = False
    record("Studio", "启动器主屏",
           home is not None and home.size == (320, 240) and blue_card and colors > 8 and single_page,
           "selected_blue=%s, colors=%d, single_page=%s" % (blue_card, colors, single_page))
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

    # ---- 7b. p50：Graphest 菜单/精度/光标编辑/窗口/导出/示例 ----
    # Calculator/Graphest/Data are the first row; one Right selects Graphest.
    link.send_key("right"); time.sleep(0.12)
    link.send_key("enter"); time.sleep(1.8)
    gp0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_initial.png"))
    def _gp_colors(im):
        if im is None:
            return 0, 0, 0
        cs = im.getcolors(maxcolors=100000) or []
        green = sum(n for n, c in cs if c[1] > c[0] + 25 and c[1] > c[2] + 25)
        orange = sum(n for n, c in cs if c[0] > c[2] + 80 and 60 < c[1] < 180)
        white = sum(n for n, c in cs if min(c) > 245)
        return green, orange, white
    gp_green0, gp_orange0, gp_white0 = _gp_colors(gp0)
    gpl = graphest_layout_metrics(gp0)
    dgp_home = diff_pixels(launcher, gp0) if (launcher is not None and gp0 is not None) else 0
    # p50: Display (F3) owns the minimum classified/drawn pixel region.
    link.send_key("f3"); time.sleep(0.4)
    gpm_prec, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_precision_menu.png"))
    dgp_precmenu = diff_pixels(gp0, gpm_prec) if (gp0 is not None and gpm_prec is not None) else 0
    link.send_key("down"); time.sleep(0.08); link.send_key("enter"); time.sleep(1.1)
    gp2, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_precision2.png"))
    gp_green2, gp_orange2, gp_white2 = _gp_colors(gp2)
    link.send_key("f3"); time.sleep(0.4); link.send_key("enter"); time.sleep(1.1)
    gp1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_precision1.png"))
    gp_green1, gp_orange1, gp_white1 = _gp_colors(gp1)
    dgp_prec_restore = (diff_pixels(gp0, gp1, box=(0, 20, 320, 240))
                        if (gp0 is not None and gp1 is not None) else 99999)
    record("Studio", "Graphest 精度设置 1px默认/2px粗化",
           gp0 is not None and gp_orange0 > 250 and gp_white0 > 30000 and dgp_home > 1500
           and gpl["ok"] and dgp_precmenu > 1000 and gp_orange2 > gp_orange0 * 1.4
           and dgp_prec_restore == 0,
           "初始绿/橙/白=%d/%d/%d diff_home=%d 精度菜单diff=%d P1橙=%d P2橙=%d 恢复diff=%d 轴旁x/y=%s 底栏间隙=%s" %
           (gp_green0, gp_orange0, gp_white0, dgp_home, dgp_precmenu, gp_orange0, gp_orange2,
            dgp_prec_restore, "%s/%s" % (gpl.get("x_near"), gpl.get("y_near")), gpl.get("gap_bad")))
    # Formula editor: AC, type x^2+y^2=1, Left to just before the 1, insert 4*.
    # With a working cursor this becomes x^2+y^2=4*1 (radius 2); the old
    # append-only editor would produce invalid x^2+y^2=14*.
    link.send_key("f1"); time.sleep(0.45)
    gpe, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_editor.png"))
    dgp_edit = diff_pixels(gp0, gpe) if (gp0 is not None and gpe is not None) else 0
    link.send_key("ac"); time.sleep(0.15)
    link.send_text("x^2+y^2=1"); time.sleep(0.2); link.send_key("left"); time.sleep(0.12)
    link.send_text("4*"); time.sleep(0.45)
    gpec, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_editor_cursor.png"))
    dgp_editcur = diff_pixels(gpe, gpec) if (gpe is not None and gpec is not None) else 0
    link.send_key("enter"); time.sleep(1.4)
    gpc, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_cursor_circle.png"))
    gp_greenc, gp_orangec, gp_whitec = _gp_colors(gpc)
    dgp_cursor = diff_pixels(gp0, gpc) if (gp0 is not None and gpc is not None) else 0
    link.send_key("f1"); time.sleep(0.4); link.send_key("ac"); time.sleep(0.15)
    link.send_text("x^2+y^2<=1"); time.sleep(0.25); link.send_key("enter"); time.sleep(1.4)
    gpi, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_inequality.png"))
    gp_green, gp_orange, gp_white = _gp_colors(gpi)
    dgp_ineq = diff_pixels(gp0, gpi) if (gp0 is not None and gpi is not None) else 0
    gp_bar_same = bool(gp0 is not None and gpi is not None
                       and diff_pixels(gp0, gpi, box=(0, 214, 320, 240)) == 0)
    record("Studio", "Graphest 公式光标插入与不等式绘图",
           gp0 is not None and gpe is not None and dgp_edit > 1000 and dgp_editcur > 0
           and gpc is not None and gp_greenc + gp_orangec > 300 and dgp_cursor > 300
           and gpi is not None and dgp_ineq > 2500 and gp_green > 3000 and gp_orange > 80
           and gp_bar_same,
           "编辑diff=%d 光标处输入diff=%d 圆绿/橙=%d/%d 圆diff=%d 不等式绿/橙=%d/%d 不等式diff=%d 底栏保持=%s" %
           (dgp_edit, dgp_editcur, gp_greenc, gp_orangec, dgp_cursor,
            gp_green, gp_orange, dgp_ineq, gp_bar_same))
    # F2 Window: numeric xmin edit, reset; + zoom; F4 Export; F5 View -> pan; QUIT.
    link.send_key("f2"); time.sleep(0.4)
    gpwm, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_window_menu.png"))
    link.send_key("enter"); time.sleep(0.35)
    gpne, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_number_edit.png"))
    link.send_text("-2"); time.sleep(0.15); link.send_key("enter"); time.sleep(1.0)
    gpwx, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_window_xmin.png"))
    dgp_win = diff_pixels(gpi, gpwx) if (gpi is not None and gpwx is not None) else 0
    link.write(b"*"); time.sleep(0.9)
    gpwr, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_window_reset.png"))
    dgp_reset = (diff_pixels(gpi, gpwr, box=(0, 20, 320, 240))
                 if (gpi is not None and gpwr is not None) else 99999)
    link.write(b"+"); time.sleep(0.9)
    gpz, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_zoom.png"))
    dgp_zoom = diff_pixels(gpwr, gpz) if (gpwr is not None and gpz is not None) else 0
    link.write(b"*"); time.sleep(0.85)
    link.send_key("f4"); time.sleep(0.4)
    gpexp, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_export_menu.png"))
    link.send_key("enter"); time.sleep(0.4)
    gpt, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_export_toast.png"))
    dgp_toast = (diff_pixels(gpexp, gpt, box=(40, 100, 280, 150))
                 if (gpexp is not None and gpt is not None) else 0)
    time.sleep(1.25)
    link.send_key("f5"); time.sleep(0.4)
    gpvm, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_view_menu.png"))
    link.send_key("down"); time.sleep(0.08); link.send_key("enter"); time.sleep(0.9)
    gppan, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_pan.png"))
    dgp_pan = diff_pixels(gpwr, gppan) if (gpwr is not None and gppan is not None) else 0
    link.write(b"*"); time.sleep(0.85)
    link.send_key("quit"); time.sleep(0.9)
    gph, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_home.png"))
    gp_home_selected = bool(gph is not None and near_color(gph.getpixel((160, 80)), (37, 99, 235)))
    link.send_key("f2"); time.sleep(0.65)
    gpf, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_studio_files.png"))
    link.send_key("f5"); time.sleep(0.55)
    record("Studio", "Graphest 窗口/缩放/平移/导出/QUIT",
           dgp_win > 500 and dgp_reset == 0 and dgp_zoom > 500 and dgp_toast > 200
           and dgp_pan > 300 and gp_home_selected and gpf is not None,
           "xmin diff=%d 复位diff=%d +缩放diff=%d 导出提示diff=%d F5平移diff=%d 返回主屏选中Graphest=%s 文件列表=%s" %
           (dgp_win, dgp_reset, dgp_zoom, dgp_toast, dgp_pan, gp_home_selected, gpf is not None))
    # F1 editor -> F2 Examples; from row 0 press Up twice to the 3-trace preset.
    link.send_key("enter"); time.sleep(1.2)
    link.send_key("f1"); time.sleep(0.4); link.send_key("f2"); time.sleep(0.45)
    gpexm, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_examples.png"))
    link.send_key("up"); time.sleep(0.1); link.send_key("up"); time.sleep(0.12)
    link.send_key("enter"); time.sleep(0.4)
    gpexl, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_examples_loaded.png"))
    dgp_exload = diff_pixels(gpexm, gpexl) if (gpexm is not None and gpexl is not None) else 0
    link.send_key("enter"); time.sleep(1.6)
    gpm, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_multi.png"))
    gp_multi_colors = gp_multi_px = 0
    if gpm is not None:
        for n, c in (gpm.convert("RGB").crop((34, 34, 286, 190)).getcolors(1000000) or []):
            if max(c) - min(c) > 40 and n > 100:
                gp_multi_colors += 1; gp_multi_px += n
    dgpm = diff_pixels(gpi, gpm) if (gpi is not None and gpm is not None) else 0
    gp_multi_ink = ink_pixels(gpm)
    link.send_key("quit"); time.sleep(0.8)
    gpmh, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_graphest_multi_home.png"))
    gp_multi_home = bool(gpmh is not None and near_color(gpmh.getpixel((160, 80)), (37, 99, 235)))
    record("Studio", "Graphest 示例在F1内/多关系分色/退出",
           diff_pixels(gpi, gpexm) > 1000 and dgp_exload > 200 and gp_multi_colors >= 3
           and gp_multi_px > 1200 and dgpm > 500 and gp_multi_ink > 200 and gp_multi_home,
           "示例菜单diff=%d 载入编辑框diff=%d 非背景颜色数=%d 彩色px=%d 多关系diff=%d 墨迹=%d 返回选中Graphest=%s" %
           (diff_pixels(gpi, gpexm), dgp_exload, gp_multi_colors, gp_multi_px, dgpm, gp_multi_ink, gp_multi_home))

    # ---- 7c. p48：Data is first-row right card; interactive table + CSV save/clear/reload ----
    link.send_key("right"); time.sleep(0.5)
    dhp, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_studio_data_page.png"))
    data_selected = bool(dhp is not None and near_color(dhp.getpixel((220, 70)), (37, 99, 235)))
    link.send_key("enter"); time.sleep(0.7)
    dt0, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_data_initial.png"))
    dd0 = diff_pixels(dhp, dt0) if (dhp is not None and dt0 is not None) else 0
    link.send_text("7"); time.sleep(0.2)
    link.send_key("enter"); time.sleep(0.5)
    dt1, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_data_edited.png"))
    dded = diff_pixels(dt0, dt1) if (dt0 is not None and dt1 is not None) else 0
    record("Studio", "Data 数值表格编辑/统计",
           data_selected and dt0 is not None and dd0 > 1500 and dded > 80,
           "首行右侧选中Data=%s 进入diff=%d 编辑diff=%d" % (data_selected, dd0, dded))

    link.send_key("f2"); time.sleep(0.55)
    dtsv, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_data_saved.png"))
    dsaved = diff_pixels(dt1, dtsv) if (dt1 is not None and dtsv is not None) else 0
    link.send_key("f3"); time.sleep(0.55)
    dtcl, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_data_cleared.png"))
    dclear = diff_pixels(dtsv, dtcl) if (dtsv is not None and dtcl is not None) else 0
    link.send_key("f4"); time.sleep(0.6)
    dtld, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_data_loaded.png"))
    dload = diff_pixels(dtcl, dtld) if (dtcl is not None and dtld is not None) else 0
    link.send_key("f5"); time.sleep(0.7)
    dth, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_data_exit.png"))
    data_back = bool(dth is not None and near_color(dth.getpixel((220, 70)), (37, 99, 235)))
    dph, _ = link.save_screenshot(os.path.join(OUTDIR, "ui_studio_home_after.png"))
    hp_back = bool(dph is not None and near_color(dph.getpixel((220, 70)), (37, 99, 235)))
    record("Studio", "Data CSV 保存/清空/重载/退出",
           dtsv is not None and dsaved > 40 and dtcl is not None and dclear > 500
           and dtld is not None and dload > 500 and data_back and hp_back,
           "保存提示diff=%d 清空diff=%d 重载diff=%d 退出仍选中Data=%s 首页恢复=%s" %
           (dsaved, dclear, dload, data_back, hp_back))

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
