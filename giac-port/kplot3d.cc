// Lightweight 3D surface plotting for the ESP32 KhiCAS build.
//
// plot3d(f(x,y), x=a..b, y=c..d) evaluates f on a regular grid and returns
// an inert at_pnt marker carrying the samples.  The UI in kdisplay.cc renders
// it with a rotating orthographic projection and painter's-algorithm shading.
// This deliberately does not depend on gnuplot, OpenGL or the upstream 3D
// geometry/plot3d.cc code (which is unavailable under XLIGHT).
#include "giacPCH.h"
#include "kplot3d.h"
#include "vector.h"
#include <cmath>
#include <cstring>
#include <vector>
#include "gen.h"
#include "usual.h"
#include "prog.h"
#include "identificateur.h"
#include "subst.h"
#include "symbolic.h"
#include "plot.h"
#include "plot3d.h"
#include "misc.h"
#include "giacintl.h"

using namespace std;

#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

static bool plot3d_numeric(const gen & g,double & d,GIAC_CONTEXT){
  if (g.type==_INT_){ d=g.val; return true; }
  if (g.type==_DOUBLE_){ d=g._DOUBLE_val; return std::isfinite(d); }
  gen e=evalf_double(g,1,contextptr);
  if (e.type==_DOUBLE_ && std::isfinite(e._DOUBLE_val)){ d=e._DOUBLE_val; return true; }
  return false;
}

static bool plot3d_is_marker(const gen & g){
  return g.type==_STRNG && g.subtype==0 && g.print(0).find("__plot3d__")!=string::npos;
}

bool plot3d_scene_from_marker(const gen & payload, Plot3DScene & s){
  if (payload.type!=_VECT || !payload._VECTptr) return false;
  const vecteur & v=*payload._VECTptr;
  if (v.size()<9 || !plot3d_is_marker(v[0])) return false;
  if (v[1].type!=_INT_ || v[2].type!=_INT_) return false;
  int nx=v[1].val, ny=v[2].val;
  if (nx<2 || ny<2 || nx>121 || ny>121 || int(v.size())!=9+nx*ny) return false;
  double b[6];
  for (int i=0;i<6;++i){ if (v[3+i].type!=_DOUBLE_) return false; b[i]=v[3+i]._DOUBLE_val; }
  if (!(b[0]<b[1]) || !(b[2]<b[3]) || !(b[4]<b[5])) return false;
  s.nx=nx; s.ny=ny; s.xmin=b[0]; s.xmax=b[1]; s.ymin=b[2]; s.ymax=b[3]; s.zmin=b[4]; s.zmax=b[5];
  s.z.resize((size_t)nx*(size_t)ny);
  for (int i=0;i<nx*ny;++i){
    const gen & e=v[9+i];
    if (e.type==_DOUBLE_) s.z[i]=e._DOUBLE_val;
    else if (e.type==_INT_) s.z[i]=e.val;
    else s.z[i]=NAN;
  }
  return true;
}

gen _plot3d(const gen & args,const context * contextptr){
#ifndef WITH_PLOT
  return undef;
#else
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v;
  if (args.type==_VECT && args._VECTptr) v=*args._VECTptr;
  else v.push_back(args);
  if (v.empty()) return gensizeerr(contextptr);
  gen f=v[0];
  gen xvar(vx_var()), yvar(y__IDNT_e);
  double xmin=-3,xmax=3,ymin=-3,ymax=3,zmin=0,zmax=0;
  bool have_x=false,have_y=false,have_z=false;
  int nx=21,ny=21;
  if (v.size()>=5){
    double a,b,c,d;
    if (plot3d_numeric(v[1],a,contextptr) && plot3d_numeric(v[2],b,contextptr) &&
        plot3d_numeric(v[3],c,contextptr) && plot3d_numeric(v[4],d,contextptr)){
      xmin=a; xmax=b; ymin=c; ymax=d; have_x=have_y=true;
    }
  }
  for (int i=1;i<int(v.size());++i){
    if (have_x && have_y && i<=4 && v.size()>=5) { /* numeric ranges already parsed */ }
    const gen & vi=v[i];
    if (vi.is_symb_of_sommet(at_equal)){
      gen lhs=vi._SYMBptr->feuille;
      if (lhs.type==_VECT && lhs._VECTptr->size()==2){
        gen opt=lhs._VECTptr->front(), val=lhs._VECTptr->back();
        if (opt.type==_IDNT){
          const char * name=opt._IDNTptr->id_name;
          double a,b;
          if (name && strcmp(name,"grid")==0){
            double d; if (plot3d_numeric(val,d,contextptr) && d>=4 && d<=81){ nx=ny=int(d); }
            continue;
          }
          if (name && strcmp(name,"nx")==0){
            double d; if (plot3d_numeric(val,d,contextptr) && d>=3 && d<=81) nx=int(d);
            continue;
          }
          if (name && strcmp(name,"ny")==0){
            double d; if (plot3d_numeric(val,d,contextptr) && d>=3 && d<=81) ny=int(d);
            continue;
          }
          if (chk_double_interval(val,a,b,contextptr) && a<b){
            if (name && strcmp(name,"z")==0){ zmin=a; zmax=b; have_z=true; continue; }
            if (!have_x || (name && strcmp(name,"x")==0)){ xvar=opt; xmin=a; xmax=b; have_x=true; continue; }
            if (!have_y || (name && strcmp(name,"y")==0)){ yvar=opt; ymin=a; ymax=b; have_y=true; continue; }
          }
        }
      }
      continue;
    }
    if (vi.is_interval()){
      double a,b;
      if (chk_double_interval(vi,a,b,contextptr) && a<b){
        if (!have_x){ xmin=a; xmax=b; have_x=true; }
        else if (!have_y){ ymin=a; ymax=b; have_y=true; }
      }
    }
  }
  if (!(xmin<xmax) || !(ymin<ymax)) return gensizeerr("plot3d: invalid x/y range");
  if (nx<2) nx=2; if (ny<2) ny=2;
  std::vector<double> zs((size_t)nx*ny, NAN);
  int nvalid=0; double zlo=1e300,zhi=-1e300;
  for (int j=0;j<ny;++j){
    double y=ymin+(ymax-ymin)*double(j)/double(ny-1);
    for (int i=0;i<nx;++i){
      double x=xmin+(xmax-xmin)*double(i)/double(nx-1);
      gen xy=subst(f,makevecteur(xvar,yvar),makevecteur(gen(x),gen(y)),false,contextptr);
      gen ev=evalf_double(xy,1,contextptr);
      double z;
      if (ev.type==_DOUBLE_ && std::isfinite(ev._DOUBLE_val)){
        z=ev._DOUBLE_val; zs[(size_t)j*nx+i]=z; ++nvalid;
        if (z<zlo) zlo=z; if (z>zhi) zhi=z;
      }
    }
  }
  if (nvalid<4) return gensizeerr("plot3d: expression is not real/numeric on the grid");
  if (!have_z || !(zmin<zmax)){
    double span=zhi-zlo; if (!(span>0)) span=1;
    zmin=zlo-0.06*span; zmax=zhi+0.06*span;
  }
  vecteur data; data.reserve(9+(size_t)nx*ny);
  data.push_back(string2gen("__plot3d__",false));
  data.push_back(gen(nx)); data.push_back(gen(ny));
  data.push_back(gen(xmin)); data.push_back(gen(xmax));
  data.push_back(gen(ymin)); data.push_back(gen(ymax));
  data.push_back(gen(zmin)); data.push_back(gen(zmax));
  for (int i=0;i<nx*ny;++i) data.push_back(gen(zs[i]));
  vecteur wrap; wrap.push_back(gen(data,0)); wrap.push_back(gen(0)); // colour slot (unused by the 3D renderer)
  return symbolic(at_pnt,gen(wrap,_PNT__VECT));
#endif
}

static const char _plot3d_s []="plot3d";
static define_unary_function_eval_quoted (__plot3d,&_plot3d,_plot3d_s);
define_unary_function_ptr5( at_plot3d ,alias_at_plot3d,&__plot3d,_QUOTE_ARGUMENTS,true);

#ifndef NO_NAMESPACE_GIAC
}
#endif
