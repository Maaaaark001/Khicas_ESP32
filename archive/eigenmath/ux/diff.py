import sys
from PIL import Image, ImageChops

a = Image.open(sys.argv[1]).convert("RGB")
b = Image.open(sys.argv[2]).convert("RGB")
diff = ImageChops.difference(a, b)
print("diff bbox:", diff.getbbox())
px = diff.load()
W, H = diff.size
rows = []
for y in range(H):
    c = sum(1 for x in range(0, W, 2) if sum(px[x, y]) > 40)
    if c > 3:
        rows.append((y, c))
print("changed rows (y, count):")
print(rows[:60])
