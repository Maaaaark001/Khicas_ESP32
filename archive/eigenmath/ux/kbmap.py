import sys
from PIL import Image

path = sys.argv[1]
im = Image.open(path).convert("RGB")
W, H = im.size
px = im.size and im.load()

# keyboard region starts ~y=852 per earlier scan. Find rows that are mostly dark (key gaps)
# and light (key faces). Print row darkness profile for y=840..1037
print("=== keyboard row darkness (y: darkfrac) ===")
for y in range(840, H):
    dark = sum(1 for x in range(0, W, 2) if sum(px[x, y]) < 250)
    light = sum(1 for x in range(0, W, 2) if sum(px[x, y]) > 600)
    tot = W // 2
    print(f"{y}: dark={dark/tot:.2f} light={light/tot:.2f}")
