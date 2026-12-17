import sys
from PIL import Image
from collections import Counter

path = sys.argv[1]
im = Image.open(path).convert("RGB")
w, h = im.size
px = im.load()

def row_profile(y):
    """count distinct colors + dark pixel count in a row"""
    colors = Counter(px[x, y] for x in range(w))
    dark = sum(1 for x in range(w) if sum(px[x, y]) < 300)
    return colors, dark

# print a compact per-row summary for the whole image (sampled rows)
print("=== row scan (y: ncolors dark first-colors) ===")
prev = None
for y in range(h):
    colors, dark = row_profile(y)
    key = (len(colors) > 3, dark > 5)
    if key != prev:
        print(f"y={y}: colors={len(colors)} dark={dark} sample={colors.most_common(3)}")
        prev = key
