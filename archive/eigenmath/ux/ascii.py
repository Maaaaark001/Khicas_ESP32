import sys
from PIL import Image

path = sys.argv[1]
cell = int(sys.argv[2]) if len(sys.argv) > 2 else 10
im = Image.open(path).convert("RGB")
W, H = im.size
px = im.load()

def classify(rgb):
    r, g, b = rgb
    if r > 230 and g > 230 and b > 230: return "."
    if r < 40 and g < 40 and b < 40: return "#"
    if b > 120 and b > r + 40 and g > 90: return "B"
    if r > 130 and g > 130 and b > 130: return "-"
    if r > 90 and g > 90 and b > 90: return "+"
    return "o"

out = []
for cy in range(0, H, cell):
    row = []
    for cx in range(0, W, cell):
        # sample center of cell
        x = min(cx + cell // 2, W - 1)
        y = min(cy + cell // 2, H - 1)
        row.append(classify(px[x, y]))
    out.append("".join(row))
print("\n".join(out))
