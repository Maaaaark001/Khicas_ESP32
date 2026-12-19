// Standalone host probe: evaluate each command-line expression with the same
// giac sources and compile-time flags as the firmware.
#include "giacPCH.h"
#include "giac.h"
#include <cstdio>
#include <cstdlib>
#include <string>

using namespace giac;

int main(int argc, char **argv) {
  context *ctx = new context;
  for (int i = 1; i < argc; ++i) {
    gen g(argv[i], ctx);
    gen r = g.eval(1, ctx);
    std::string s = r.print(ctx);
    std::printf("%s\t=>\t%s\n", argv[i], s.c_str());
  }
  delete ctx;
  return 0;
}
