import sys
from PIL import Image, ImageOps
path, box, out, scale, invert = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5] == "inv"
x0, y0, x1, y1 = [int(v) for v in box.split(",")]
im = Image.open(path).convert("RGB")
c = im.crop((x0, y0, x1, y1))
if invert:
    c = ImageOps.invert(c.convert("L")).convert("RGB")
if scale != 1:
    c = c.resize((c.width * scale, c.height * scale), Image.LANCZOS)
c.save(out)
print("cropped", out, c.size)
