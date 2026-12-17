#ifndef STUB_USTL_H
#define STUB_USTL_H
/* uSTL compatibility shim.
 *
 * The KhiCAS shell headers do `#define std ustl` (console.h:14, file.h:7,
 * main.h:7, mathinput.h:9, textGUI.h:6), because on the CE it was built against
 * uSTL. Every std::name in those translation units therefore lands in namespace
 * ustl, and it is not just containers: the shell writes std::cerr, std::ceil,
 * std::endl, std::string, std::vector, std::pair...
 *
 * Rather than chase them one by one, pull the whole standard library in.
 * This header is force-included first, so `std` is still the real namespace
 * when the using-directive below is parsed.
 */
#include <string>
#include <vector>
#include <map>
#include <set>
#include <list>
#include <utility>
#include <algorithm>
#include <iostream>
#include <sstream>
#include <cmath>
#include <cstring>
#include <cstdlib>

namespace ustl {
  using namespace ::std;
}
#endif
