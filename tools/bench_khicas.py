"""KhiCAS 设备端性能基准（ESP32-S3）。

在 1-D 线性模式下逐条求值，用 #KRES 的到达时间近似引擎耗时（t0 从回车开始，
轮询 10 ms）。每条表达式跑两遍取较小值（第二遍是热缓存）。结果写入
logs/bench_khicas.json，供 docs/research/esp32-speed-optimization.md 引用。

用法： python tools/bench_khicas.py --port COM3 [--repeat 2]
"""
import argparse
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from khicas_link import KhiCasLink  # noqa: E402

EXPRS = [
    "2+2",
    "evalf(pi)",
    "evalf(sin(1))",
    "evalf(sqrt(2))",
    "2^100",
    "2^1000",
    "20!",
    "gcd(123456789,987654321)",
    "isprime(2147483647)",
    "expand((x+1)^10)",
    "expand((x+1)^30)",
    "expand((x+1)^50)",
    "factor(x^8-1)",
    "factor(x^12-1)",
    "simplify((x^2-1)/(x-1))",
    "partfrac(1/(x^2-1),x)",
    "solve(x^2-4=0,x)",
    "solve([x+y=3,x-y=1],[x,y])",
    "limit(sin(x)/x,x,0)",
    "sum(k^2,k,1,200)",
    "sum(k^2,k,1,100)",
    "diff(x^2*sin(x),x)",
    "integrate(1/(1+x^2),x)",
    "integrate(sqrt(1-x^2),x)",
    "integrate(sqrt(1-x^2),x,-1,1)",
    "integrate(sin(x),x,0,pi)",
    "det([[1,2],[3,4]])",
    "det([[1,2,3],[0,1,4],[5,6,0]])",
    "inv([[1,2],[3,4]])",
    "[[1,2],[3,4]]*[[1,2],[3,4]]",
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    ap.add_argument("--repeat", type=int, default=2)
    ap.add_argument("--timeout", type=float, default=15.0)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(HERE),
                                                   "logs", "bench_khicas.json"))
    args = ap.parse_args()

    link = KhiCasLink(args.port)
    print("基准测试串口:", link.port)
    link.open()
    results = []
    try:
        time.sleep(0.2)
        link.drain(0.2)
        # 等板子启动完成（开机约 1.5 s），再按键离开 splash、切线性输入；
        # 首次求值可能落在 splash 阶段，重试直到拿到结果。
        time.sleep(1.5)
        link.drain(0.2)
        link.dismiss_splash(1.0)
        link.set_linear_mode(True)
        for _ in range(4):
            warm = link.eval("1+1", timeout=4, double_enter=True)
            if warm.get("result") == "2":
                break
            link.dismiss_splash(1.0)
            link.set_linear_mode(True)
        for expr in EXPRS:
            best = None
            last = None
            ok = False
            attempts = max(1, args.repeat)
            tries = 0
            while tries < attempts:
                r = link.eval(expr, timeout=args.timeout, double_enter=True)
                last = r
                if r.get("result") is not None:
                    ok = True
                    tries += 1
                    t = r["elapsed"]
                    best = t if best is None else min(best, t)
                else:
                    # 超时/无结果：复位板子回到干净提示符重试一次
                    if last and last.get("retried"):
                        break
                    link.reset(2.2)
                    link.dismiss_splash(0.8)
                    link.set_linear_mode(True)
                    last = {"result": None, "retried": True}
                    continue
            entry = {"expr": expr, "result": (last.get("result") if isinstance(last, dict) else None),
                     "ms": round(best * 1000, 1) if best is not None else None, "ok": ok}
            results.append(entry)
            print("%7s ms  %-38s -> %s" % (
                ("%.1f" % entry["ms"]) if entry["ms"] is not None else "TIMEOUT",
                expr, (entry["result"] or "")[:60]), flush=True)
        # 截屏耗时
        shots = []
        for _ in range(3):
            im, info = link.screenshot()
            if im is not None:
                shots.append({"seconds": round(info.get("seconds", 0), 3),
                              "png_bytes": info.get("png_bytes"),
                              "b64_bytes": info.get("b64_bytes")})
        print("截屏:", shots, flush=True)
    finally:
        link.close()

    passed = sum(1 for r in results if r["ok"])
    total = len(results)
    print("===== 基准完成: %d/%d 有结果 =====" % (passed, total))
    with open(args.out, "w", encoding="utf-8") as f:
        json.dump({"timestamp": time.strftime("%Y-%m-%d %H:%M:%S"),
                   "port": link.port, "results": results, "screenshots": shots},
                  f, ensure_ascii=False, indent=1)
    print("输出:", args.out)
    sys.exit(0 if passed == total else 1)


if __name__ == "__main__":
    main()
