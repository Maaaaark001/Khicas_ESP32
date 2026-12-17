#!/usr/bin/env python3
"""Generate the UI fonts (body / small / tiny) as proportional grayscale coverage bitmaps.

Coverage, not 1bpp: each pixel carries a 4-bit alpha (0 = background, 15 = full
ink), which is what makes the edges look smooth on the LCD instead of jagged.

How the coverage is produced: the glyph is rendered with GDI at 8x the target size
with NONANTIALIASED_QUALITY (so the strokes are hinted onto whole 8x pixels and the
weight stays even), then box-filtered down. That keeps the crisp stem placement and
adds the soft edges.

Proportional, not monospaced: every glyph carries its own advance. A monospaced face
makes "1" as wide as "M", which is what makes the UI read like a terminal instead of
a calculator. Glyphs are stored in fixed-width cells (the widest advance of the face)
so the per-glyph structs stay a fixed size and the C side just uses g->adv.

Outputs firmware/components/cas_port/include/cas_font_data.h:
    cr_font_body[]  : ascent 14, descent 4, cell 12 px wide
    cr_font_small[] : ascent  9, descent 2, cell  8 px wide
    cr_font_tiny[]  : ascent  8, descent 2, cell  6 px wide
Rows are packed two pixels per byte, high nibble = the left pixel.
"""
import ctypes, os
from ctypes import wintypes
from PIL import Image

H = ctypes.c_void_p
gdi32 = ctypes.WinDLL("gdi32")
user32 = ctypes.WinDLL("user32")
gdi32.CreateCompatibleDC.restype = H; gdi32.CreateCompatibleDC.argtypes = [H]
gdi32.CreateFontIndirectW.restype = H; gdi32.CreateFontIndirectW.argtypes = [H]
gdi32.SelectObject.restype = H; gdi32.SelectObject.argtypes = [H, H]
gdi32.DeleteObject.argtypes = [H]; gdi32.DeleteDC.argtypes = [H]
gdi32.CreateCompatibleBitmap.restype = H; gdi32.CreateCompatibleBitmap.argtypes = [H, ctypes.c_int, ctypes.c_int]
gdi32.GetDIBits.argtypes = [H, H, ctypes.c_uint, ctypes.c_uint, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint]
gdi32.TextOutW.argtypes = [H, ctypes.c_int, ctypes.c_int, ctypes.c_wchar_p, ctypes.c_int]
gdi32.GetTextExtentPoint32W.argtypes = [H, ctypes.c_wchar_p, ctypes.c_int, ctypes.POINTER(wintypes.SIZE)]
user32.GetDC.restype = H; user32.GetDC.argtypes = [H]
gdi32.CreateSolidBrush.restype = H; gdi32.CreateSolidBrush.argtypes = [ctypes.c_uint32]
gdi32.SetBkMode.argtypes = [H, ctypes.c_int]
gdi32.SetTextColor.argtypes = [H, ctypes.c_uint32]
gdi32.SetBkColor.argtypes = [H, ctypes.c_uint32]
user32.FillRect.argtypes = [H, ctypes.POINTER(wintypes.RECT), H]


class LOGFONTW(ctypes.Structure):
    _fields_ = [("lfHeight", ctypes.c_long), ("lfWidth", ctypes.c_long), ("lfEscapement", ctypes.c_long),
                ("lfOrientation", ctypes.c_long), ("lfWeight", ctypes.c_long), ("lfItalic", ctypes.c_ubyte),
                ("lfUnderline", ctypes.c_ubyte), ("lfStrikeOut", ctypes.c_ubyte), ("lfCharSet", ctypes.c_ubyte),
                ("lfOutPrecision", ctypes.c_ubyte), ("lfClipPrecision", ctypes.c_ubyte), ("lfQuality", ctypes.c_ubyte),
                ("lfPitchAndFamily", ctypes.c_ubyte), ("lfFaceName", ctypes.c_wchar * 32)]


class BIH(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_int32), ("biHeight", ctypes.c_int32),
                ("biPlanes", ctypes.c_uint16), ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("biXPelsPerMeter", ctypes.c_int32),
                ("biYPelsPerMeter", ctypes.c_int32), ("biClrUsed", ctypes.c_uint32), ("biClrImportant", ctypes.c_uint32)]


class BI(ctypes.Structure):
    _fields_ = [("bmiHeader", BIH), ("bmiColors", ctypes.c_uint32 * 3)]


# codepoints the engine and the UI actually print
CPS = list(range(0x20, 0x7F))
CPS += [0x00B0, 0x00B1, 0x00B7, 0x00B2, 0x00B3, 0x00B9, 0x00D7, 0x00F7, 0x2192, 0x2190, 0x2191, 0x2193,
        0x2202, 0x2212, 0x221A, 0x221D, 0x221E, 0x222B, 0x2248, 0x2260, 0x2264, 0x2265, 0x210F,
        0x0391, 0x0392, 0x0393, 0x0394, 0x0398, 0x039B, 0x039C, 0x039E, 0x03A0, 0x03A3, 0x03A6, 0x03A8, 0x03A9,
        0x03B1, 0x03B2, 0x03B3, 0x03B4, 0x03B5, 0x03B6, 0x03B7, 0x03B8, 0x03B9, 0x03BA, 0x03BB, 0x03BC,
        0x03BD, 0x03BE, 0x03C0, 0x03C1, 0x03C2, 0x03C3, 0x03C4, 0x03C5, 0x03C6, 0x03C7, 0x03C8, 0x03C9]
CPS = sorted(set(CPS))

SS = 8  # supersampling factor


class Face:
    def __init__(self, name, px):
        self.px = px
        lf = LOGFONTW()
        lf.lfHeight = -px * SS
        lf.lfWeight = 400
        lf.lfCharSet = 0
        lf.lfQuality = 2  # NONANTIALIASED: stems land on whole (8x) pixels
        lf.lfPitchAndFamily = 0x00
        lf.lfFaceName = name
        self.hf = gdi32.CreateFontIndirectW(ctypes.byref(lf))
        self.scr = user32.GetDC(None)
        self.hdc = gdi32.CreateCompatibleDC(self.scr)

    def advance(self, ch):
        """Advance width of one character, in target pixels (rounded up)."""
        gdi32.SelectObject(self.hdc, self.hf)
        sz = wintypes.SIZE()
        gdi32.GetTextExtentPoint32W(self.hdc, ch, len(ch), ctypes.byref(sz))
        return max(1, (sz.cx + SS - 1) // SS)

    def coverage(self, ch, w, asc, desc):
        """w x (asc+desc) bytes, each 0..255 of ink coverage."""
        ww, h = w * SS, (asc + desc) * SS
        bmp = gdi32.CreateCompatibleBitmap(self.scr, ww, h)
        old = gdi32.SelectObject(self.hdc, bmp)
        br = gdi32.CreateSolidBrush(0xFFFFFF)
        rect = wintypes.RECT(0, 0, ww, h)
        user32.FillRect(self.hdc, ctypes.byref(rect), br)
        gdi32.DeleteObject(br)
        gdi32.SelectObject(self.hdc, self.hf)
        gdi32.SetBkMode(self.hdc, 1)  # transparent
        gdi32.SetTextColor(self.hdc, 0)
        gdi32.TextOutW(self.hdc, 0, 0, ch, 1)
        bi = BI(); bi.bmiHeader.biSize = ctypes.sizeof(BIH)
        bi.bmiHeader.biWidth = ww; bi.bmiHeader.biHeight = -h
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32
        buf = ctypes.create_string_buffer(ww * h * 4)
        gdi32.GetDIBits(self.hdc, bmp, 0, h, buf, ctypes.byref(bi), 0)
        img = Image.frombuffer("RGBA", (ww, h), buf, "raw", "BGRA", 0, 1).convert("L")
        gdi32.SelectObject(self.hdc, old); gdi32.DeleteObject(bmp)
        return img.resize((w, asc + desc), Image.BOX)


def pack(img, w, rows):
    """Two pixels per byte, high nibble = left pixel; 0..15 of ink."""
    ink = []
    for y in range(rows):
        line = []
        for x in range(w):
            line.append((255 - img.getpixel((x, y))) * 15 / 255.0)
        ink.append(line)
    peak = max((max(line) for line in ink), default=0.0)
    scale = 15.0 / peak if peak > 0.5 else 1.0
    # Gamma: a box-filtered 1 px stem lands at ~0.5 coverage, which on a small LCD
    # reads as grey haze. Pulling mid tones darker keeps the stroke solid while the
    # edge pixels stay partial, which is what actually looks like antialiasing.
    GAMMA = 0.62
    out = []
    stride = (w + 1) // 2
    for y in range(rows):
        line = []
        for k in range(stride):
            hi = min(15, int(round(15.0 * (min(1.0, ink[y][2 * k] * scale / 15.0) ** GAMMA)))) if 2 * k < w else 0
            lo = min(15, int(round(15.0 * (min(1.0, ink[y][2 * k + 1] * scale / 15.0) ** GAMMA)))) if 2 * k + 1 < w else 0
            line.append(((hi & 0x0F) << 4) | (lo & 0x0F))
        out.append(line)
    return out


# name, c name, c type, face, px, asc, desc, cell padding
SIZES = [
    ("body",  "cr_font_body",  "cr_font_glyph_t",       "DejaVu Sans", 15, 14, 4, 1),
    ("small", "cr_font_small", "cr_font_small_glyph_t", "DejaVu Sans", 10,  9, 2, 1),
    ("tiny",  "cr_font_tiny",  "cr_font_tiny_glyph_t",  "DejaVu Sans",  9,  8, 2, 1),
]


def write_face(inc, faces):
    """Emit the advance tables the expression renderer lays out with.

    The renderer works out a layout before any pixels exist, so it cannot ask the UI's
    glyph table (which lives in the simulator, not in the core component) how wide a
    character is. The advances go into their own tiny header, NOT into
    cas_font_data.h, so the component never drags the 150 KB bitmap table into flash.
    """
    adv = []
    adv.append("// GENERATED by tools/gen_font.py -- do not edit by hand.")
    adv.append("// Advance width in pixels of every glyph the UI can draw.")
    adv.append("#ifndef CAS_FONT_ADV_H")
    adv.append("#define CAS_FONT_ADV_H")
    adv.append("")
    adv.append("#define CAS_FONT_ADV_COUNT %d" % len(CPS))
    adv.append("")
    for label, cname, ctype, face_, fname, px, advs, cell, asc, desc in faces:
        adv.append("static const unsigned char cas_adv_%s[CAS_FONT_ADV_COUNT] = {" % label)
        row = [str(advs[cp]) for cp in CPS]
        for i in range(0, len(row), 24):
            adv.append("\t" + ", ".join(row[i:i + 24]) + ",")
        adv.append("};")
        adv.append("")
    adv.append("static const unsigned short cas_adv_cp[CAS_FONT_ADV_COUNT] = {")
    row = ["0x%04X" % cp for cp in CPS]
    for i in range(0, len(row), 12):
        adv.append("\t" + ", ".join(row[i:i + 12]) + ",")
    adv.append("};")
    adv.append("")
    adv.append("#endif")
    with open(os.path.join(inc, "cas_font_adv.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(adv) + "\n")


def write_face_c(root, faces):
    lines = []
    lines.append("// GENERATED by tools/gen_font.py -- do not edit by hand.")
    lines.append("// Glyph advances for the expression renderer (see cas_render.c).")
    lines.append("#include \"cas_font.h\"")
    lines.append("")
    lines.append("#include \"cas_font_adv.h\"")
    lines.append("")
    lines.append("static int adv_lookup(unsigned int cp)")
    lines.append("{")
    lines.append("\tint lo = 0, hi = CAS_FONT_ADV_COUNT - 1;")
    lines.append("")
    lines.append("\twhile (lo <= hi) {")
    lines.append("\t\tint mid = (lo + hi) / 2;")
    lines.append("")
    lines.append("\t\tif (cas_adv_cp[mid] == cp)")
    lines.append("\t\t\treturn mid;")
    lines.append("\t\tif (cas_adv_cp[mid] < cp)")
    lines.append("\t\t\tlo = mid + 1;")
    lines.append("\t\telse")
    lines.append("\t\t\thi = mid - 1;")
    lines.append("\t}")
    lines.append("\treturn -1;")
    lines.append("}")
    lines.append("")
    lines.append("int cas_glyph_adv(unsigned int cp, int size)")
    lines.append("{")
    lines.append("\tint i = adv_lookup(cp);")
    lines.append("")
    lines.append("\tif (i < 0)")
    lines.append("\t\ti = adv_lookup('?');")
    lines.append("\tif (i < 0)")
    lines.append("\t\treturn size == 0 ? 8 : (size == 1 ? 6 : 5);")
    lines.append("\tif (size == 0)")
    lines.append("\t\treturn cas_adv_body[i];")
    lines.append("\tif (size == 1)")
    lines.append("\t\treturn cas_adv_small[i];")
    lines.append("\treturn cas_adv_tiny[i];")
    lines.append("}")
    lines.append("")
    lines.append("int cas_text_adv(const char *s, int size)")
    lines.append("{")
    lines.append("\tconst unsigned char *p = (const unsigned char *) s;")
    lines.append("\tint w = 0;")
    lines.append("")
    lines.append("\twhile (p != NULL && *p) {")
    lines.append("\t\tunsigned int cp;")
    lines.append("")
    lines.append("\t\tif (p[0] < 0x80) {")
    lines.append("\t\t\tcp = p[0];")
    lines.append("\t\t\tp += 1;")
    lines.append("\t\t} else if ((p[0] & 0xE0) == 0xC0 && p[1]) {")
    lines.append("\t\t\tcp = ((unsigned int) (p[0] & 0x1F) << 6) | (p[1] & 0x3F);")
    lines.append("\t\t\tp += 2;")
    lines.append("\t\t} else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {")
    lines.append("\t\t\tcp = ((unsigned int) (p[0] & 0x0F) << 12) | ((unsigned int) (p[1] & 0x3F) << 6) | (p[2] & 0x3F);")
    lines.append("\t\t\tp += 3;")
    lines.append("\t\t} else {")
    lines.append("\t\t\tp += 1;")
    lines.append("\t\t\tcontinue;")
    lines.append("\t\t}")
    lines.append("\t\tw += cas_glyph_adv(cp, size);")
    lines.append("\t}")
    lines.append("\treturn w;")
    lines.append("}")
    out = os.path.join(root, "firmware", "components", "cas_port", "cas_face.c")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print("wrote", out)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    inc = os.path.join(root, "firmware", "components", "cas_port", "include")
    hdr = os.path.join(inc, "cas_font_data.h")
    mhdr = os.path.join(inc, "cas_font_metrics.h")

    faces = []
    for label, cname, ctype, fname, px, asc, desc, pad in SIZES:
        face = Face(fname, px)
        advs = {}
        for cp in CPS:
            advs[cp] = min(face.advance(chr(cp)) + pad, 18)
        cell = max(advs.values())
        faces.append((label, cname, ctype, face, fname, px, advs, cell, asc, desc))
        print("%s: %s %d px, cell %d, advance min %d max %d"
              % (label, fname, px, cell, min(advs.values()), max(advs.values())))

    lines = []
    lines.append("// GENERATED by tools/gen_font.py -- do not edit by hand.")
    lines.append("// Proportional grayscale coverage: 4 bits per pixel, two pixels per byte,")
    lines.append("// high nibble = left. Glyphs sit in a fixed cell; the advance field says how")
    lines.append("// much of it the pen moves.")
    lines.append("// Rendered at %dx with NONANTIALIASED_QUALITY, then box-filtered down." % SS)
    for label, cname, ctype, face, fname, px, advs, cell, asc, desc in faces:
        lines.append("// %-5s %s %d px, cell %d, ascent %d, descent %d"
                     % (label, fname, px, cell, asc, desc))
    lines.append("#ifndef CAS_FONT_DATA_H")
    lines.append("#define CAS_FONT_DATA_H")
    lines.append("")
    lines.append("#include <stdint.h>")
    lines.append("")
    for label, cname, ctype, face, fname, px, advs, cell, asc, desc in faces:
        lines.append("typedef struct { uint16_t cp; uint8_t adv; uint8_t rows[%d][%d]; } %s;"
                     % (asc + desc, (cell + 1) // 2, ctype))
    lines.append("")

    previews = []
    for label, cname, ctype, face, fname, px, advs, cell, asc, desc in faces:
        lines.append("static const %s %s[] = {" % (ctype, cname))
        prev = Image.new("L", (len(CPS) * cell, asc + desc), 255)
        for i, cp in enumerate(CPS):
            w = advs[cp]
            img = face.coverage(chr(cp), cell, asc, desc)
            prev.paste(img.crop((0, 0, w, asc + desc)), (i * cell, 0))
            rows = pack(img, cell, asc + desc)
            body = ", ".join("{%s}" % ", ".join("0x%02X" % b for b in row) for row in rows)
            lines.append("\t{0x%04X, %d, {%s}}," % (cp, w, body))
        lines.append("};")
        lines.append("")
        lines.append("#define CR_FONT_%s_COUNT %d" % (label.upper(), len(CPS)))
        lines.append("#define CR_FONT_%s_CELL %d" % (label.upper(), cell))
        lines.append("#define CR_FONT_%s_ASC %d" % (label.upper(), asc))
        lines.append("#define CR_FONT_%s_DESC %d" % (label.upper(), desc))
        lines.append("")
        previews.append((label, prev, cell, asc + desc))
    lines.append("#endif")
    with open(hdr, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")

    with open(mhdr, "w", encoding="utf-8", newline="\n") as f:
        f.write("// GENERATED by tools/gen_font.py -- do not edit by hand.\n")
        f.write("#ifndef CAS_FONT_METRICS_H\n#define CAS_FONT_METRICS_H\n\n")
        for label, cname, ctype, face, fname, px, advs, cell, asc, desc in faces:
            f.write("#define CR_%s_CELL %d\n#define CR_%s_ASC %d\n#define CR_%s_DESC %d\n"
                    % (label.upper(), cell, label.upper(), asc, label.upper(), desc))
        f.write("\n#endif\n")

    # one stacked preview so the shapes can be eyeballed without the calculator
    wid = max(p[1].width for p in previews)
    hei = sum(p[1].height + 3 for p in previews)
    comb = Image.new("L", (wid, hei), 200)
    y = 0
    for label, prev, cell, h in previews:
        comb.paste(prev, (0, y))
        y += h + 3
    comb.resize((comb.width * 2, comb.height * 2), Image.NEAREST).save(
        os.path.join(root, "logs", "font_new.png"))
    print("wrote", hdr)
    write_face(inc, faces)
    write_face_c(root, faces)


main()
