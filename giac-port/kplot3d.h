#ifndef GIAC_KPLOT3D_H
#define GIAC_KPLOT3D_H
#include "gen.h"
#include <vector>

namespace giac {
// A sampled height-field surface z=f(x,y), stored in a _pnt marker payload.
struct Plot3DScene {
  int nx, ny;
  double xmin, xmax, ymin, ymax, zmin, zmax;
  std::vector<double> z;
  Plot3DScene(): nx(0), ny(0), xmin(-3), xmax(3), ymin(-3), ymax(3), zmin(-1), zmax(1) {}
};
bool plot3d_scene_from_marker(const gen & payload, Plot3DScene & scene);
}
#endif
