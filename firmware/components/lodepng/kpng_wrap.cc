/* C entry point for the lodepng encoder.
 *
 * lodepng.cpp is C++ and exports mangled symbols; ce_screen.c is C. This tiny
 * wrapper (compiled as C++) calls lodepng with a palette-indexed 8-bit image
 * and exposes an unmangled C symbol the screen driver can link against.
 */
#include "lodepng.h"
#include <stdlib.h>

extern "C" unsigned char *kpng_encode_palette8(
    const unsigned char *indices, unsigned width, unsigned height,
    const unsigned char *palette_rgb, unsigned ncolors,
    size_t *out_size, unsigned *err_out)
{
    LodePNGState st;

    lodepng_state_init(&st);
    st.info_raw.colortype = LCT_PALETTE;
    st.info_raw.bitdepth = 8;
    st.info_png.color.colortype = LCT_PALETTE;
    st.info_png.color.bitdepth = 8;
    st.encoder.auto_convert = 0;
    /* Faster deflate for a screen that changes once per keystroke: the default
     * 2048-byte window with lazy matching spends ~0.4 s on the S3 to shave a
     * few hundred bytes off a ~2 KB PNG. w256 / nicematch 32 / no lazy match
     * measured 5x faster on the host for +19% size (still ~1/140 of raw). */
    st.encoder.zlibsettings.windowsize = 256;
    st.encoder.zlibsettings.nicematch = 32;
    st.encoder.zlibsettings.lazymatching = 0;
    for (unsigned i = 0; i < ncolors && i < 256; i++) {
        unsigned char r = palette_rgb[i * 3 + 0];
        unsigned char g = palette_rgb[i * 3 + 1];
        unsigned char b = palette_rgb[i * 3 + 2];

        lodepng_palette_add(&st.info_raw, r, g, b, 255);
        lodepng_palette_add(&st.info_png.color, r, g, b, 255);
    }

    unsigned char *out = NULL;
    size_t sz = 0;
    unsigned err = lodepng_encode(&out, &sz, indices, width, height, &st);

    lodepng_state_cleanup(&st);
    if (err_out != NULL)
        *err_out = err;
    if (err != 0 || out == NULL) {
        if (out != NULL)
            free(out);
        if (out_size != NULL)
            *out_size = 0;
        return NULL;
    }
    if (out_size != NULL)
        *out_size = sz;
    return out;
}
