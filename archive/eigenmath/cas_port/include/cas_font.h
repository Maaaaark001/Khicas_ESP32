// cas_font.h - how wide a character is, for laying out an expression.
//
// The renderer (cas_render.c) works out a layout before any pixel exists, so it needs
// the advance of a character without touching the UI's glyph bitmaps. The tables live
// in the generated cas_font_adv.h; the bitmaps stay in cas_font_data.h, which only the
// UI includes (150 KB of flash that the core component must not pull in).
#ifndef CAS_FONT_H
#define CAS_FONT_H

#define CAS_FONT_BODY 0
#define CAS_FONT_SMALL 1
#define CAS_FONT_TINY 2

// Advance in pixels of one codepoint at the given size.
int cas_glyph_adv(unsigned int cp, int size);

// Advance of a whole UTF-8 string.
int cas_text_adv(const char *s, int size);

#endif
