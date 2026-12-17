import sys
from PIL import Image
from collections import Counter

path = sys.argv[1]
im = Image.open(path).convert("RGB")
w, h = im.size
px = im.load()

# border detection: rows/cols that are uniform background at edges
def row_uniform(y):
    return len(set(px[x, y] for x in range(0, w, 3))) == 1

def col_uniform(x):
    return len(set(px[x, y] for y in range(0, h, 3))) == 1

corners = [px[0,0], px[w-1,0], px[0,h-1], px[w-1,h-1]]
cnt = Counter()
for y in range(0, h, 4):
    for x in range(0, w, 4):
        cnt[px[x, y]] += 1
print("size", w, h)
print("corners", corners)
print("top colors", cnt.most_common(8))

# find non-background bounding box
bg = cnt.most_common(1)[0][0]
xs = [x for x in range(w) if any(px[x, y] != bg for y in range(0, h, 2))]
ys = [y for y in range(h) if any(px[x, y] != bg for x in range(0, w, 2))]
if xs and ys:
    print("content bbox", min(xs), min(ys), max(xs), max(ys))
