/* graphest_core.h - trimmed C++ port of the Graphest (GrafEQ-style) reliable 2D relation engine.
 * The Rust project is used as an algorithm reference only; nothing here compiles Rust.
 * Interval arithmetic uses outward-rounded IEEE double (with conservative libm padding).
 * See docs/research/graphest-port.md for the supported subset and honest guarantees. */
#ifndef GRAPHEST_CORE_H
#define GRAPHEST_CORE_H
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GraphestResult {
    int width, height;
    int yes;    /* every point in cell satisfies the relation (drawn dark) */
    int maybe;  /* interval test cannot decide (drawn blue) */
    int none;   /* definitely no solution (white) */
    int evals;  /* interval node evaluations */
} GraphestResult;
/* Render into row-major out[width*height]: 0=none, 1=maybe, 2=yes. Row 0 is ymax. */
int graphest_render(const char *expr, double xmin, double xmax, double ymin, double ymax,
                    int width, int height, unsigned char *out, GraphestResult *stats);
/* p50: same renderer with a minimum classified pixel region (1..8 px).  Larger
 * values coarsen the subdivision stop rule; 1 px gives the finest trace. */
int graphest_render_ex(const char *expr, double xmin, double xmax, double ymin, double ymax,
                       int width, int height, int min_px, unsigned char *out, GraphestResult *stats);
/* Return 0 when expr parses, otherwise -1 and a short message. */
int graphest_check_parse(const char *expr, char *err, unsigned int errcap);
#ifdef __cplusplus
}
#endif
#endif
