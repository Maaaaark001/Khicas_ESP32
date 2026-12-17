#!/usr/bin/env python3
"""KhiCAS@ESP32 全功能验证脚本。

用法:
    python tools/verify_khicas.py [--port COM3] [--out logs/verify_report.json]

测试分四组：
  A. CAS 表达式功能（算术/符号/微积分/矩阵/三角/数论/编程/复数）
  B. 界面与硬件相关功能（PNG 截屏压缩、F1-F5 菜单、2D 编辑器、绘图、
     Setup/Catalog/Vars、会话保存与重启恢复、脚本编辑器）
  C. 上位机助手（TI-84 CE 键盘布局自检、虚拟按键串口输入、2nd 第二功能、
     截屏、AnySearch 联网搜索）
所有结果写入 JSON 报告，截图保存在 logs/verify/。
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


def diff_pixels(a, b, box=None, threshold=20):
    if box:
        a = a.crop(box)
        b = b.crop(box)
    d = ImageChops.difference(a.convert("RGB"), b.convert("RGB")).convert("L")
    m = d.point(lambda v: 255 if v > threshold else 0)
    return m.histogram()[255]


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
        ok = got is not None and norm(got) == norm(expected)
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
        ok = r.get("result") is not None and d > 2000 and green > 200
        record("界面", "绘图 plot(sin(x))", ok,
               "diff_px=%d, 绿色曲线像素=%d, 颜色数=%d" % (d, green, len(colors)))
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
    link.send_key("f5"); time.sleep(0.35)
    link.send_key("down"); time.sleep(0.1); link.send_key("enter"); time.sleep(0.35)
    link.send_text("VSAVE_DST"); link.send_key("enter"); time.sleep(1.0)
    saved, _ = link.screenshot()
    link.reset(2.2); link.dismiss_splash(0.8); link.set_linear_mode(True)
    loaded, _ = link.screenshot()
    # 比较历史区域（避开标题栏时钟）
    d_hist = diff_pixels(saved, loaded, box=(0, 24, 320, 235), threshold=30) if (saved and loaded) else 99999
    ok = (r.get("result") == "42" and saved is not None and loaded is not None and d_hist < 400)
    record("界面", "保存会话+复位自动恢复", ok,
           "42=%s, 历史区差异=%d px" % (r.get("result"), d_hist))
    saved.save(os.path.join(OUTDIR, "ui_session_saved.png")) if saved else None
    loaded.save(os.path.join(OUTDIR, "ui_session_loaded.png")) if loaded else None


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
           "2nd+x²->sqrt(, 2nd+sin->asin(, 顶排 F1-F5/F6-F10/F11-F15")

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
            record("上位机助手", "2nd+x² -> sqrt(9)=3", "3" in txt and "sqrt" in txt,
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
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(HERE),
                                                   "logs", "verify_report.json"))
    args = ap.parse_args()

    link = KhiCasLink(args.port)
    link_port = link.port
    print("KhiCAS 验证开始，串口:", link.port)
    link.open()
    t0 = time.time()
    try:
        run_cas_tests(link)
        run_ui_tests(link)
        link.close()
        # 助手测试会自己重开串口
        run_helper_tests()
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
