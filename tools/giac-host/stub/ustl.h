#ifndef STUB_USTL_H
#define STUB_USTL_H
/* uSTL compatibility: ti-ce textGUI.h does #define std ustl, and
   giac kdisplay/kglobal/kprog spell ustl::string / ustl::pair /
   ustl::equal_range / ustl::map. Alias them onto libstdc++. */
#include <string>
#include <vector>
#include <utility>
#include <algorithm>
#include <map>
namespace ustl {
  using std::string;
  using std::vector;
  using std::pair;
  using std::make_pair;
  using std::sort;
  using std::equal_range;
  using std::map;
}
#endif
