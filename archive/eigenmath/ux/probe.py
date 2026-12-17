import sys
from PIL import Image

path = sys.argv[1]
im = Image.open(path).convert("RGB")
px = im.load()
W, H = im.size

def hexc(c):
    return "%02X%02X%02X" % c

# vertical probes at several x
for x in [int(v) for v in sys.argv[2:]]:
    print(f"=== vertical probe x={x} ===")
    runs = []
    prev = None
    for y in range(40, 860):
        c = hexc(px[x, y])
        if c != prev:
            runs.append((y, c))
            prev = c
    # compress: print run boundaries
    out = []
    for i in range(len(runs)):
        y0, c = runs[i]
        y1 = runs[i + 1][0] if i + 1 < len(runs) else 860
        out.append(f"{y0}-{y1-1}:{c}")
    print(" ".join(out))
