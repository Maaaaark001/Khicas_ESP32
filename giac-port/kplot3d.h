#ifndef GIAC_KPLOT3D_H
#define GIAC_KPLOT3D_H
#include "gen.h"
#include <vector>

namespace giac {
// Unified scene for the native ESP32 3D renderer.  Coordinates are stored
// normalised to [-1,1]; height-field markers from _p45 are still accepted.
enum Plot3DKind { PLOT3D_HEIGHT=0, PLOT3D_PARAM=1, PLOT3D_IMPLICIT=2, PLOT3D_CONTOUR=3, PLOT3D_FILLED=4 };
struct Plot3DScene {
  int kind;
  int nv;
  int levels;
  double xmin, xmax, ymin, ymax, zmin, zmax;
  std::vector<float> vx, vy, vz;   // normalised world coordinates
  std::vector<int> faces;          // quads (HEIGHT/PARAM) or triangles (IMPLICIT)
  std::vector<int> segments;       // vertex-index pairs for CONTOUR
  Plot3DScene(): kind(0), nv(0), levels(0), xmin(-3), xmax(3), ymin(-3), ymax(3), zmin(-1), zmax(1) {}
};
bool plot3d_scene_from_marker(const gen & payload, Plot3DScene & scene);
}
#endif