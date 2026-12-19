#ifndef KP48_H
#define KP48_H
// p48: 2D heat-map colour maps shared by command evaluator and renderer.
namespace giac {
enum { KP48_CMAP_VIRIDIS=0, KP48_CMAP_PLASMA, KP48_CMAP_INFERNO, KP48_CMAP_MAGMA,
       KP48_CMAP_CIVIDIS, KP48_CMAP_COOLWARM, KP48_CMAP_TURBO, KP48_CMAP_GRAY, KP48_CMAP_COUNT };
bool kp48_colormap_index(const char *name,int & id);
const char *kp48_colormap_name(int id);
void kp48_colormap_rgb(int id,double t,double & r,double & g,double & b);
}
#endif
