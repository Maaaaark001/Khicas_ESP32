import sys
from PIL import Image
path, box, out = sys.argv[1], sys.argv[2], sys.argv[3]
x0, y0, x1, y1 = [int(v) for v in box.split(",")]
im = Image.open(path).convert("RGB")
im.crop((x0, y0, x1, y1)).save(out)
print("cropped", out, im.size)
