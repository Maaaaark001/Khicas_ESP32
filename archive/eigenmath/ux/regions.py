import sys
from PIL import Image
from collections import Counter

path = sys.argv[1]
im = Image.open(path).convert("RGB")
w, h = im.size
px = im.load()

# column profile: for each x, fraction of non-white pixels over y in 44..844 (candidate LCD area)
print("=== column scan (x: nonwhite fraction in y=44..844) ===")
prev = None
for x in range(w):
    nonwhite = sum(1 for y in range(44, 844, 2) if sum(px[x, y]) < 720)
    frac = nonwhite / ((844 - 44) // 2)
    key = round(frac, 1)
    if key != prev:
        print(f"x={x}: nonwhite={frac:.2f}")
        prev = key
