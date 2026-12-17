import sys, io
from pypdf import PdfReader

path, out = sys.argv[1], sys.argv[2]
reader = PdfReader(path)
with io.open(out, "w", encoding="utf-8") as f:
    f.write("pages: %d\n" % len(reader.pages))
    for i, page in enumerate(reader.pages):
        t = page.extract_text() or ""
        f.write("===== PAGE %d =====\n" % (i + 1))
        f.write(t + "\n")
print("wrote", out)
