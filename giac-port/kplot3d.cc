// Native 3D plotting for the ESP32 KhiCAS build.
//
// plot3d(f,x=a..b,y=c..d)             explicit height field
// implicitplot3d(F,x=..,y=..,z=..)     marching-tetrahedra isosurface F=0
// plotparam3d([fx,fy,fz],u=..,v=..)    parametric quadrilateral mesh
// plotcontour3d(f,x=..,y=..)           stacked iso-level curves
//
// All four return an inert at_pnt marker carrying sampled geometry.  The
// renderer in kdisplay.cc deliberately uses no gnuplot, OpenGL or the
// upstream 3D geometry code, so the whole implementation fits in the ESP32
// application slot.
#include "giacPCH.h"
#include "kplot3d.h"
#include "vector.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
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

static bool plot3d_stored_number(const gen & g,double & d){
  if (g.type==_INT_){ d=g.val; return true; }
  if (g.type==_DOUBLE_){ d=g._DOUBLE_val; return std::isfinite(d); }
  return false;
}

static bool plot3d_range(const gen & g,double & a,double & b,GIAC_CONTEXT){
  if (!chk_double_interval(g,a,b,contextptr)) return false;
  return std::isfinite(a) && std::isfinite(b) && a<b;
}

static std::string plot3d_tag_of(const gen & g){
  if (g.type!=_STRNG || g.subtype!=0) return std::string();
  std::string s=g.print(0);
  // gen::print(0) quotes strings; strip the outer quotes for tag comparisons.
  if (s.size()>=2 && s[0]=='"' && s[s.size()-1]=='"') s=s.substr(1,s.size()-2);
  return s;
}

static void plot3d_make_mesh_marker(const char * tag,
    const std::vector<double> & xs,const std::vector<double> & ys,const std::vector<double> & zs,
    const std::vector<int> & faces,int nf,const double b[6],gen & result){
  int nv=(int)xs.size();
  vecteur data; data.reserve((size_t)(9+3*nv+faces.size()));
  data.push_back(string2gen(tag,false));
  data.push_back(gen(nv)); data.push_back(gen(nf));
  for (int k=0;k<6;++k) data.push_back(gen(b[k]));
  for (int i=0;i<nv;++i){ data.push_back(gen(xs[i])); data.push_back(gen(ys[i])); data.push_back(gen(zs[i])); }
  for (size_t i=0;i<faces.size();++i) data.push_back(gen(faces[i]));
  vecteur wrap; wrap.push_back(gen(data,0)); wrap.push_back(gen(0));
  result=symbolic(at_pnt,gen(wrap,_PNT__VECT));
}

static void plot3d_make_contour_marker(const std::vector<double> & xs,const std::vector<double> & ys,
    const std::vector<double> & zs,const std::vector<int> & segs,int levels,const double b[6],gen & result){
  int nv=(int)xs.size(), ns=(int)(segs.size()/2);
  vecteur data; data.reserve((size_t)(10+3*nv+segs.size()));
  data.push_back(string2gen("__plot3d__contour",false));
  data.push_back(gen(nv)); data.push_back(gen(ns)); data.push_back(gen(levels));
  for (int k=0;k<6;++k) data.push_back(gen(b[k]));
  for (int i=0;i<nv;++i){ data.push_back(gen(xs[i])); data.push_back(gen(ys[i])); data.push_back(gen(zs[i])); }
  for (size_t i=0;i<segs.size();++i) data.push_back(gen(segs[i]));
  vecteur wrap; wrap.push_back(gen(data,0)); wrap.push_back(gen(0));
  result=symbolic(at_pnt,gen(wrap,_PNT__VECT));
}

static void plot3d_make_filled_marker(int nx,int ny,int levels,const std::vector<double> & g,const double b[6],gen & result){
  vecteur data; data.reserve((size_t)(10+g.size()));
  data.push_back(string2gen("__plot3d__filled",false));
  data.push_back(gen(nx)); data.push_back(gen(ny)); data.push_back(gen(levels));
  for (int k=0;k<6;++k) data.push_back(gen(b[k]));
  for (size_t i=0;i<g.size();++i) data.push_back(gen(std::isfinite(g[i])?g[i]:0.0));
  vecteur wrap; wrap.push_back(gen(data,0)); wrap.push_back(gen(0));
  result=symbolic(at_pnt,gen(wrap,_PNT__VECT));
}

static inline float plot3d_norm(double v,double lo,double hi){
  double r=hi-lo; if (!(r>0) || !std::isfinite(v)) return NAN;
  return (float)(2.0*(v-lo)/r-1.0);
}

bool plot3d_scene_from_marker(const gen & payload, Plot3DScene & s){
  if (payload.type!=_VECT || !payload._VECTptr) return false;
  const vecteur & v=*payload._VECTptr;
  if (v.size()<9) return false;
  std::string tag=plot3d_tag_of(v[0]);
  if (tag.compare(0,10,"__plot3d__")!=0) return false;
  double b[6];
  int off=0, nv=0, nf=0, arity=4;
  bool is_height=false, is_mesh=false, is_contour=false, is_filled=false;
  if (tag=="__plot3d__") {
    if (v.size()<9 || v[1].type!=_INT_ || v[2].type!=_INT_) return false;
    int nx=v[1].val, ny=v[2].val;
    if (nx<2 || ny<2 || nx>121 || ny>121 || int(v.size())!=9+nx*ny) return false;
    for (int k=0;k<6;++k){ if (!plot3d_stored_number(v[3+k],b[k])) return false; }
    s.kind=PLOT3D_HEIGHT; s.nv=nx*ny; s.levels=0; nv=s.nv; is_height=true;
  } else if (tag=="__plot3d__param" || tag=="__plot3d__implicit") {
    if (v[1].type!=_INT_ || v[2].type!=_INT_) return false;
    nv=v[1].val; nf=v[2].val; arity=(tag=="__plot3d__param") ? 4 : 3;
    if (nv<3 || nf<1 || nv>200000 || nf>200000) return false;
    if (int(v.size())!=(int)(9+3*nv+arity*nf)) return false;
    for (int k=0;k<6;++k){ if (!plot3d_stored_number(v[3+k],b[k])) return false; }
    s.kind=(arity==4)?PLOT3D_PARAM:PLOT3D_IMPLICIT; s.nv=nv; s.levels=0; is_mesh=true; off=9;
  } else if (tag=="__plot3d__filled") {
    if (v[1].type!=_INT_ || v[2].type!=_INT_ || v[3].type!=_INT_) return false;
    int nx=v[1].val, ny=v[2].val, levels=v[3].val;
    if (nx<2 || ny<2 || nx>121 || ny>121 || levels<1 || int(v.size())!=10+nx*ny) return false;
    for (int k=0;k<6;++k){ if (!plot3d_stored_number(v[4+k],b[k])) return false; }
    s.kind=PLOT3D_FILLED; s.nv=nx*ny; s.levels=levels; nv=s.nv; is_filled=true; off=10;
  } else if (tag=="__plot3d__contour") {
    if (v[1].type!=_INT_ || v[2].type!=_INT_ || v[3].type!=_INT_) return false;
    nv=v[1].val; int ns=v[2].val, levels=v[3].val;
    if (nv<2 || ns<1 || nv>200000 || ns>200000 || int(v.size())!=(10+3*nv+2*ns)) return false;
    int o=4; for (int k=0;k<6;++k,++o){ if (!plot3d_stored_number(v[o],b[k])) return false; }
    s.kind=PLOT3D_CONTOUR; s.nv=nv; s.levels=levels; is_contour=true; off=10;
  } else return false;
  if (!(b[0]<b[1]) || !(b[2]<b[3]) || !(b[4]<b[5])) return false;
  for (int k=0;k<6;++k) if (!std::isfinite(b[k])) return false;
  s.xmin=b[0]; s.xmax=b[1]; s.ymin=b[2]; s.ymax=b[3]; s.zmin=b[4]; s.zmax=b[5];
  s.vx.assign((size_t)nv,0.0f); s.vy.assign((size_t)nv,0.0f); s.vz.assign((size_t)nv,0.0f);
  s.faces.clear(); s.segments.clear();
  if (is_height || is_filled) {
    int nx=v[1].val, ny=v[2].val; int zoff=is_filled?10:9;
    for (int j=0;j<ny;++j){
      double y=s.ymin+(s.ymax-s.ymin)*double(j)/double(ny-1);
      for (int i=0;i<nx;++i){
        int id=j*nx+i; double z=0;
        double x=s.xmin+(s.xmax-s.xmin)*double(i)/double(nx-1);
        if (!plot3d_stored_number(v[zoff+id],z)) { s.vx[id]=s.vy[id]=s.vz[id]=NAN; continue; }
        s.vx[id]=plot3d_norm(x,s.xmin,s.xmax); s.vy[id]=plot3d_norm(y,s.ymin,s.ymax); s.vz[id]=plot3d_norm(z,s.zmin,s.zmax);
      }
    }
    s.faces.reserve((size_t)(nx-1)*(size_t)(ny-1)*4);
    for (int j=0;j<ny-1;++j) for (int i=0;i<nx-1;++i){
      int a=j*nx+i; s.faces.push_back(a); s.faces.push_back(a+1); s.faces.push_back(a+1+nx); s.faces.push_back(a+nx);
    }
    return true;
  }
  if (is_mesh) {
    int pos=off;
    for (int i=0;i<nv;++i,pos+=3){
      double x,y,z; if (!plot3d_stored_number(v[pos],x) || !plot3d_stored_number(v[pos+1],y) || !plot3d_stored_number(v[pos+2],z)) { s.vx[i]=s.vy[i]=s.vz[i]=NAN; continue; }
      s.vx[i]=plot3d_norm(x,s.xmin,s.xmax); s.vy[i]=plot3d_norm(y,s.ymin,s.ymax); s.vz[i]=plot3d_norm(z,s.zmin,s.zmax);
    }
    s.faces.reserve((size_t)nf*arity);
    for (int f=0;f<nf;++f) for (int k=0;k<arity;++k){
      const gen & ig=v[pos+f*arity+k]; if (ig.type!=_INT_ || ig.val<0 || ig.val>=nv) return false;
      s.faces.push_back(ig.val);
    }
    return true;
  }
  int pos=off;
  for (int i=0;i<nv;++i,pos+=3){
    double x,y,z; if (!plot3d_stored_number(v[pos],x) || !plot3d_stored_number(v[pos+1],y) || !plot3d_stored_number(v[pos+2],z)) { s.vx[i]=s.vy[i]=s.vz[i]=NAN; continue; }
    s.vx[i]=plot3d_norm(x,s.xmin,s.xmax); s.vy[i]=plot3d_norm(y,s.ymin,s.ymax); s.vz[i]=plot3d_norm(z,s.zmin,s.zmax);
  }
  int ns=(int)((v.size()-pos)/2); s.segments.reserve((size_t)ns*2);
  for (int k=0;k<2*ns;++k){ const gen & ig=v[pos+k]; if (ig.type!=_INT_ || ig.val<0 || ig.val>=nv) return false; s.segments.push_back(ig.val); }
  return true;
}

static gen _plotparam3d(const gen & args,const context * contextptr);
gen _implicitplot3d(const gen & args,const context * contextptr);

gen _plot3d(const gen & args,const context * contextptr){
#ifndef WITH_PLOT
  return undef;
#else
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v;
  if (args.type==_VECT && args._VECTptr) v=*args._VECTptr; else v.push_back(args);
  if (v.empty()) return gensizeerr(contextptr);
  // Convenient overloads: plot3d(F=0, x=..,y=..,z=..) and plot3d([fx,fy,fz],u=..,v=..).
  if (v[0].is_symb_of_sommet(at_equal)) return _implicitplot3d(args,contextptr);
  if (v[0].type==_VECT && v[0]._VECTptr && v[0]._VECTptr->size()==3) return _plotparam3d(args,contextptr);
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

static gen _plotparam3d(const gen & args,const context * contextptr){
#ifndef WITH_PLOT
  return undef;
#else
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v;
  if (args.type==_VECT && args._VECTptr) v=*args._VECTptr; else v.push_back(args);
  if (v.empty()) return gensizeerr(contextptr);
  gen f=v[0];
  if (f.type!=_VECT || !f._VECTptr || f._VECTptr->size()!=3) return gensizeerr("plotparam3d: expected [fx,fy,fz]");
  gen uvar(u__IDNT_e), vvar(v__IDNT_e);
  double umin=-3,umax=3,vmin=-3,vmax=3;
  bool have_u=false,have_v=false;
  int nu=17,nv=17; bool has_nu=false,has_nv=false;
  if (v.size()>=5){
    double a,b,c,d;
    if (plot3d_numeric(v[1],a,contextptr) && plot3d_numeric(v[2],b,contextptr) &&
        plot3d_numeric(v[3],c,contextptr) && plot3d_numeric(v[4],d,contextptr)){
      umin=a; umax=b; vmin=c; vmax=d; have_u=have_v=true;
    }
  }
  for (int i=1;i<int(v.size());++i){
    const gen & vi=v[i];
    if (vi.is_symb_of_sommet(at_equal)){
      gen lhs=vi._SYMBptr->feuille;
      if (lhs.type==_VECT && lhs._VECTptr->size()==2){
        gen opt=lhs._VECTptr->front(), val=lhs._VECTptr->back();
        if (opt.type==_IDNT){
          const char * name=opt._IDNTptr->id_name;
          double d;
          if (name && strcmp(name,"grid")==0){
            if (plot3d_numeric(val,d,contextptr) && d>=3 && d<=41){ if (!has_nu) nu=int(d); if (!has_nv) nv=int(d); }
            continue;
          }
          if (name && strcmp(name,"nu")==0){ if (plot3d_numeric(val,d,contextptr) && d>=3 && d<=41){ nu=int(d); has_nu=true; } continue; }
          if (name && strcmp(name,"nv")==0){ if (plot3d_numeric(val,d,contextptr) && d>=3 && d<=41){ nv=int(d); has_nv=true; } continue; }
          double a,b; if (plot3d_range(val,a,b,contextptr)){
            if (!have_u){ uvar=opt; umin=a; umax=b; have_u=true; }
            else if (!have_v){ vvar=opt; vmin=a; vmax=b; have_v=true; }
            continue;
          }
        }
      }
      continue;
    }
    if (vi.is_interval()){
      double a,b; if (plot3d_range(vi,a,b,contextptr)){
        if (!have_u){ umin=a; umax=b; have_u=true; }
        else if (!have_v){ vmin=a; vmax=b; have_v=true; }
      }
    }
  }
  if (!(umin<umax) || !(vmin<vmax)) return gensizeerr("plotparam3d: invalid u/v range");
  if (nu<2) nu=2; if (nv<2) nv=2;
  size_t nvert=(size_t)nu*(size_t)nv;
  std::vector<double> rx(nvert,NAN), ry(nvert,NAN), rz(nvert,NAN);
  vecteur vars; vars.push_back(uvar); vars.push_back(vvar);
  vecteur vals; vals.push_back(gen(0.0)); vals.push_back(gen(0.0));
  int nvalid=0; double xlo=1e300,xhi=-1e300,ylo=1e300,yhi=-1e300,zlo=1e300,zhi=-1e300;
  for (int j=0;j<nv;++j){
    double vv=vmin+(vmax-vmin)*double(j)/double(nv-1);
    for (int i=0;i<nu;++i){
      double uu=umin+(umax-umin)*double(i)/double(nu-1);
      vals[0]=gen(uu); vals[1]=gen(vv);
      gen sub=subst(f,vars,vals,false,contextptr);
      gen ev=evalf_double(sub,1,contextptr);
      double ax=0,ay=0,az=0; bool ok=false;
      if (ev.type==_VECT && ev._VECTptr && ev._VECTptr->size()==3){
        ok=plot3d_stored_number((*ev._VECTptr)[0],ax) && plot3d_stored_number((*ev._VECTptr)[1],ay) && plot3d_stored_number((*ev._VECTptr)[2],az);
      }
      if (!ok){
        const vecteur & comps=*f._VECTptr;
        gen ex=evalf_double(subst(comps[0],vars,vals,false,contextptr),1,contextptr);
        gen ey=evalf_double(subst(comps[1],vars,vals,false,contextptr),1,contextptr);
        gen ez=evalf_double(subst(comps[2],vars,vals,false,contextptr),1,contextptr);
        ok=plot3d_stored_number(ex,ax) && plot3d_stored_number(ey,ay) && plot3d_stored_number(ez,az);
      }
      if (ok){ size_t id=(size_t)j*nu+i; rx[id]=ax; ry[id]=ay; rz[id]=az; ++nvalid; if(ax<xlo)xlo=ax; if(ax>xhi)xhi=ax; if(ay<ylo)ylo=ay; if(ay>yhi)yhi=ay; if(az<zlo)zlo=az; if(az>zhi)zhi=az; }
    }
  }
  if (nvalid<4) return gensizeerr("plotparam3d: expressions are not real/numeric on the grid");
  double b[6];
  double sx=xhi-xlo; if (!(sx>0)) sx=1.0; b[0]=xlo-0.04*sx; b[1]=xhi+0.04*sx;
  double sy=yhi-ylo; if (!(sy>0)) sy=1.0; b[2]=ylo-0.04*sy; b[3]=yhi+0.04*sy;
  double sz=zhi-zlo; if (!(sz>0)) sz=1.0; b[4]=zlo-0.04*sz; b[5]=zhi+0.04*sz;
  std::vector<int> faces; faces.reserve((size_t)(nu-1)*(size_t)(nv-1)*4);
  for (int j=0;j<nv-1;++j) for (int i=0;i<nu-1;++i){
    int a=j*nu+i; faces.push_back(a); faces.push_back(a+1); faces.push_back(a+nu+1); faces.push_back(a+nu);
  }
  gen result; plot3d_make_mesh_marker("__plot3d__param",rx,ry,rz,faces,(nu-1)*(nv-1),b,result);
  return result;
#endif
}

static void plot3d_tetra_triangle(std::vector<int> & faces,int a,int b,int c){
  if (a<0 || b<0 || c<0 || a==b || b==c || a==c) return;
  faces.push_back(a); faces.push_back(b); faces.push_back(c);
}

static bool plot3d_marching_tetra(const std::vector<double> & val,int nx,int ny,int nz,
    double xmin,double xmax,double ymin,double ymax,double zmin,double zmax,
    std::vector<double> & rx,std::vector<double> & ry,std::vector<double> & rz,std::vector<int> & faces){
  // Cache intersections by the global pair of grid corners: tetrahedra also use
  // face diagonals and the body diagonal, not just axis-aligned grid edges.
  std::map<unsigned long long,int> edge_cache;
  const int tets[6][4]={{0,1,2,6},{0,2,3,6},{0,3,7,6},{0,7,4,6},{0,4,5,6},{0,5,1,6}};
  for (int k=0;k<nz-1;++k) for (int j=0;j<ny-1;++j) for (int i=0;i<nx-1;++i){
    int ci[8]={i,i+1,i+1,i,i,i+1,i+1,i};
    int cj[8]={j,j,j+1,j+1,j,j,j+1,j+1};
    int ck[8]={k,k,k,k,k+1,k+1,k+1,k+1};
    int cid[8]; double cv[8]; bool bad=false;
    for (int c=0;c<8;++c){ cid[c]=(int)(((size_t)ci[c]*ny+cj[c])*nz+ck[c]); cv[c]=val[cid[c]]; if (!std::isfinite(cv[c])) { bad=true; break; } }
    if (bad) continue;
    auto edge=[&](int a,int b)->int{
      int ga=cid[a], gb=cid[b]; if (ga>gb){ int tmp=ga; ga=gb; gb=tmp; }
      unsigned long long key=((unsigned long long)(unsigned)ga<<32) | (unsigned)gb;
      std::map<unsigned long long,int>::iterator it=edge_cache.find(key);
      if (it!=edge_cache.end()) return it->second;
      double v0=cv[a], v1=cv[b]; double den=v0-v1; if (den==0) return -1;
      double t=v0/den; if (t<0) t=0; if (t>1) t=1;
      double fi=ci[a]+t*(ci[b]-ci[a]), fj=cj[a]+t*(cj[b]-cj[a]), fk=ck[a]+t*(ck[b]-ck[a]);
      double x=xmin+(xmax-xmin)*fi/double(nx-1);
      double y=ymin+(ymax-ymin)*fj/double(ny-1);
      double z=zmin+(zmax-zmin)*fk/double(nz-1);
      int id=(int)rx.size(); rx.push_back(x); ry.push_back(y); rz.push_back(z);
      edge_cache[key]=id; return id;
    };
    for (int ti=0;ti<6;++ti){
      int in[4]; int nin=0;
      for (int c=0;c<4;++c){ int corner=tets[ti][c]; if (cv[corner]<0) in[nin++]=corner; }
      if (nin==0 || nin==4) continue;
      if (nin==1){ int a=in[0]; int o[3],no=0; for(int c=0;c<4;++c){ int q=tets[ti][c]; if(q!=a) o[no++]=q; } plot3d_tetra_triangle(faces,edge(a,o[0]),edge(a,o[1]),edge(a,o[2])); }
      else if (nin==3){ int out=-1; for(int c=0;c<4;++c){ int q=tets[ti][c]; bool isin=false; for(int kk=0;kk<3;++kk) if(in[kk]==q) isin=true; if(!isin) out=q; } plot3d_tetra_triangle(faces,edge(out,in[0]),edge(out,in[1]),edge(out,in[2])); }
      else {
        int o[2],no=0; for(int c=0;c<4;++c){ int q=tets[ti][c]; bool isin=false; for(int kk=0;kk<2;++kk) if(in[kk]==q) isin=true; if(!isin && no<2) o[no++]=q; }
        int a=in[0],b=in[1],c=o[0],d=o[1];
        int e0=edge(a,c),e1=edge(b,c),e2=edge(b,d),e3=edge(a,d);
        plot3d_tetra_triangle(faces,e0,e1,e2);
        plot3d_tetra_triangle(faces,e0,e2,e3);
      }
    }
  }
  return !faces.empty();
}

gen _implicitplot3d(const gen & args,const context * contextptr){
#ifndef WITH_PLOT
  return undef;
#else
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v;
  if (args.type==_VECT && args._VECTptr) v=*args._VECTptr; else v.push_back(args);
  if (v.empty()) return gensizeerr(contextptr);
  gen f=v[0];
  if (f.is_symb_of_sommet(at_equal)){
    gen e=f._SYMBptr->feuille;
    if (e.type==_VECT && e._VECTptr && e._VECTptr->size()==2) f=(*e._VECTptr)[0]-(*e._VECTptr)[1];
  }
  gen xvar(x__IDNT_e), yvar(y__IDNT_e), zvar(z__IDNT_e);
  double xmin=-3,xmax=3,ymin=-3,ymax=3,zmin=-3,zmax=3;
  int nx=11,ny=11,nz=11; bool has_nx=false,has_ny=false,has_nz=false;
  if (v.size()>=7){ double a,b,c,d,e,g; if(plot3d_numeric(v[1],a,contextptr)&&plot3d_numeric(v[2],b,contextptr)&&plot3d_numeric(v[3],c,contextptr)&&plot3d_numeric(v[4],d,contextptr)&&plot3d_numeric(v[5],e,contextptr)&&plot3d_numeric(v[6],g,contextptr)){ xmin=a;xmax=b;ymin=c;ymax=d;zmin=e;zmax=g; } }
  for (int i=1;i<int(v.size());++i){
    const gen & vi=v[i];
    if (vi.is_symb_of_sommet(at_equal)){
      gen lhs=vi._SYMBptr->feuille;
      if (lhs.type==_VECT && lhs._VECTptr->size()==2){
        gen opt=lhs._VECTptr->front(), val=lhs._VECTptr->back();
        if (opt.type==_IDNT){
          const char * name=opt._IDNTptr->id_name; double d,a,b;
          if (name && strcmp(name,"grid")==0){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=19){ int n=int(d+0.5); if(!has_nx)nx=n; if(!has_ny)ny=n; if(!has_nz)nz=n; } continue; }
          if (name && strcmp(name,"nx")==0){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=19){ nx=int(d+0.5); has_nx=true; } continue; }
          if (name && strcmp(name,"ny")==0){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=19){ ny=int(d+0.5); has_ny=true; } continue; }
          if (name && strcmp(name,"nz")==0){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=19){ nz=int(d+0.5); has_nz=true; } continue; }
          if (plot3d_range(val,a,b,contextptr)){
            if (name && strcmp(name,"x")==0){ xvar=opt; xmin=a; xmax=b; }
            else if (name && strcmp(name,"y")==0){ yvar=opt; ymin=a; ymax=b; }
            else if (name && strcmp(name,"z")==0){ zvar=opt; zmin=a; zmax=b; }
          }
        }
      }
    }
  }
  if (!(xmin<xmax) || !(ymin<ymax) || !(zmin<zmax)) return gensizeerr("implicitplot3d: invalid x/y/z range");
  int nvox=nx*ny*nz;
  std::vector<double> vals((size_t)nvox,NAN);
  vecteur vars; vars.push_back(xvar); vars.push_back(yvar); vars.push_back(zvar);
  vecteur gvals; gvals.push_back(gen(0.0)); gvals.push_back(gen(0.0)); gvals.push_back(gen(0.0));
  int nvalid=0;
  for (int k=0;k<nz;++k){
    double z=zmin+(zmax-zmin)*double(k)/double(nz-1); gvals[2]=gen(z);
    for (int j=0;j<ny;++j){
      double y=ymin+(ymax-ymin)*double(j)/double(ny-1); gvals[1]=gen(y);
      for (int i=0;i<nx;++i){
        double x=xmin+(xmax-xmin)*double(i)/double(nx-1); gvals[0]=gen(x);
        gen ev=evalf_double(subst(f,vars,gvals,false,contextptr),1,contextptr);
        double val; if (plot3d_stored_number(ev,val)){ vals[((size_t)i*ny+j)*nz+k]=val; ++nvalid; }
      }
    }
  }
  if (nvalid<8) return gensizeerr("implicitplot3d: expression is not real/numeric on the grid");
  std::vector<double> rx,ry,rz; std::vector<int> faces;
  if (!plot3d_marching_tetra(vals,nx,ny,nz,xmin,xmax,ymin,ymax,zmin,zmax,rx,ry,rz,faces)) return gensizeerr("implicitplot3d: no zero-level surface found in the box");
  double b[6]={xmin,xmax,ymin,ymax,zmin,zmax};
  gen result; plot3d_make_mesh_marker("__plot3d__implicit",rx,ry,rz,faces,(int)(faces.size()/3),b,result);
  return result;
#endif
}

static inline void plot3d_contour_segment(std::vector<int> & segs,std::vector<double> & xs,std::vector<double> & ys,std::vector<double> & zs,
    double x0,double y0,double z0,double x1,double y1,double z1){
  int a=(int)xs.size(); xs.push_back(x0); ys.push_back(y0); zs.push_back(z0); int b=(int)xs.size(); xs.push_back(x1); ys.push_back(y1); zs.push_back(z1);
  segs.push_back(a); segs.push_back(b);
}

static gen _plotcontour3d(const gen & args,const context * contextptr){
#ifndef WITH_PLOT
  return undef;
#else
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v;
  if (args.type==_VECT && args._VECTptr) v=*args._VECTptr; else v.push_back(args);
  if (v.empty()) return gensizeerr(contextptr);
  gen f=v[0];
  gen xvar(x__IDNT_e), yvar(y__IDNT_e);
  double xmin=-3,xmax=3,ymin=-3,ymax=3,zmin=0,zmax=0;
  bool have_x=false,have_y=false,have_z=false;
  int nx=31,ny=31,levels=10; bool fill=false;
  if (v.size()>=5){ double a,b,c,d; if(plot3d_numeric(v[1],a,contextptr)&&plot3d_numeric(v[2],b,contextptr)&&plot3d_numeric(v[3],c,contextptr)&&plot3d_numeric(v[4],d,contextptr)){ xmin=a;xmax=b;ymin=c;ymax=d;have_x=have_y=true; } }
  for (int i=1;i<int(v.size());++i){
    const gen & vi=v[i];
    if (vi.is_symb_of_sommet(at_equal)){
      gen lhs=vi._SYMBptr->feuille;
      if (lhs.type==_VECT && lhs._VECTptr->size()==2){
        gen opt=lhs._VECTptr->front(), val=lhs._VECTptr->back();
        if (opt.type==_IDNT){
          const char * name=opt._IDNTptr->id_name; double d,a,b;
          if (name && (strcmp(name,"grid")==0)){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=61){ nx=ny=int(d+0.5); } continue; }
          if (name && strcmp(name,"nx")==0){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=61){ nx=int(d+0.5); } continue; }
          if (name && strcmp(name,"ny")==0){ if(plot3d_numeric(val,d,contextptr) && d>=5 && d<=61){ ny=int(d+0.5); } continue; }
          if (name && (strcmp(name,"levels")==0 || strcmp(name,"contours")==0)){ if(plot3d_numeric(val,d,contextptr) && d>=2 && d<=32){ levels=int(d+0.5); } continue; }
          if (name && (strcmp(name,"fill")==0 || strcmp(name,"filled")==0)){ if(plot3d_numeric(val,d,contextptr)) fill=(d!=0); continue; }
          if (plot3d_range(val,a,b,contextptr)){
            if (name && strcmp(name,"z")==0){ zmin=a; zmax=b; have_z=true; }
            else if (!have_x || (name && strcmp(name,"x")==0)){ xvar=opt; xmin=a; xmax=b; have_x=true; }
            else if (!have_y || (name && strcmp(name,"y")==0)){ yvar=opt; ymin=a; ymax=b; have_y=true; }
          }
        }
      }
      continue;
    }
    if (vi.is_interval()){ double a,b; if(plot3d_range(vi,a,b,contextptr)){ if(!have_x){ xmin=a;xmax=b;have_x=true; } else if(!have_y){ ymin=a;ymax=b;have_y=true; } } }
  }
  if (!(xmin<xmax) || !(ymin<ymax)) return gensizeerr("plotcontour3d: invalid x/y range");
  std::vector<double> g((size_t)nx*ny,NAN); int nvalid=0; double zlo=1e300,zhi=-1e300;
  vecteur vars; vars.push_back(xvar); vars.push_back(yvar); vecteur gvals; gvals.push_back(gen(0.0)); gvals.push_back(gen(0.0));
  for (int j=0;j<ny;++j){ double y=ymin+(ymax-ymin)*double(j)/double(ny-1); gvals[1]=gen(y);
    for (int i=0;i<nx;++i){ double x=xmin+(xmax-xmin)*double(i)/double(nx-1); gvals[0]=gen(x);
      gen ev=evalf_double(subst(f,vars,gvals,false,contextptr),1,contextptr); double val;
      if (plot3d_stored_number(ev,val)){ g[(size_t)j*nx+i]=val; ++nvalid; if(val<zlo)zlo=val; if(val>zhi)zhi=val; }
    }
  }
  if (nvalid<4) return gensizeerr("plotcontour3d: expression is not real/numeric on the grid");
  if (!have_z || !(zmin<zmax)){ double span=zhi-zlo; if(!(span>0)) span=1; zmin=zlo; zmax=zhi; if(!(zmax>zmin)){ zmin-=0.5; zmax+=0.5; } }
  if (fill){ double b[6]={xmin,xmax,ymin,ymax,zmin,zmax}; gen result; plot3d_make_filled_marker(nx,ny,levels,g,b,result); return result; }
  std::vector<double> rx,ry,rz; std::vector<int> segs;
  for (int lev=0;lev<levels;++lev){
    double L=zmin+(zmax-zmin)*(double(lev)+0.5)/double(levels);
    for (int j=0;j<ny-1;++j) for (int i=0;i<nx-1;++i){
      int ids[4]={j*nx+i,j*nx+i+1,(j+1)*nx+i+1,(j+1)*nx+i};
      double vv[4]; bool bad=false; for(int c=0;c<4;++c){ vv[c]=g[ids[c]]; if(!std::isfinite(vv[c])){ bad=true; break; } } if(bad) continue;
      bool below[4]; int nb=0; for(int c=0;c<4;++c){ below[c]=(vv[c]<L); if(below[c]) ++nb; }
      if (nb==0 || nb==4) continue;
      double xs[4],ys[4]; bool has[4]={false,false,false,false};
      for (int e=0;e<4;++e){ int a=e,b=(e+1)%4; if(below[a]!=below[b]){ double den=vv[b]-vv[a]; double t=(L-vv[a])/den; if(t<0)t=0; if(t>1)t=1;
          int ia=ids[a],ib=ids[b]; double xa=xmin+(xmax-xmin)*double(ia%nx)/double(nx-1), xb=xmin+(xmax-xmin)*double(ib%nx)/double(nx-1);
          double ya=ymin+(ymax-ymin)*double(ia/nx)/double(ny-1), yb=ymin+(ymax-ymin)*double(ib/nx)/double(ny-1);
          xs[e]=xa+t*(xb-xa); ys[e]=ya+t*(yb-ya); has[e]=true;
        } }
      if (nb==1 || nb==3){ int e2[2],n2=0; for(int e=0;e<4;++e) if(has[e]) e2[n2++]=e; if(n2==2) plot3d_contour_segment(segs,rx,ry,rz,xs[e2[0]],ys[e2[0]],L,xs[e2[1]],ys[e2[1]],L); }
      else {
        int ec[4],nc=0; for(int e=0;e<4;++e) if(has[e]) ec[nc++]=e;
        if (nc==2){ plot3d_contour_segment(segs,rx,ry,rz,xs[ec[0]],ys[ec[0]],L,xs[ec[1]],ys[ec[1]],L); continue; }
        if (nc!=4) continue;
        bool diag=(below[1]&&below[3]); // positive corners 1 and 3 (checkerboard)
        bool center=(vv[0]+vv[1]+vv[2]+vv[3])*0.25>=L;
        int pairs[2][2];
        if (diag){ if (center){ pairs[0][0]=0;pairs[0][1]=1;pairs[1][0]=2;pairs[1][1]=3; } else { pairs[0][0]=3;pairs[0][1]=0;pairs[1][0]=1;pairs[1][1]=2; } }
        else { if (center){ pairs[0][0]=3;pairs[0][1]=0;pairs[1][0]=1;pairs[1][1]=2; } else { pairs[0][0]=0;pairs[0][1]=1;pairs[1][0]=2;pairs[1][1]=3; } }
        for(int p=0;p<2;++p){ int ea=pairs[p][0],eb=pairs[p][1]; if(has[ea]&&has[eb]) plot3d_contour_segment(segs,rx,ry,rz,xs[ea],ys[ea],L,xs[eb],ys[eb],L); }
      }
    }
  }
  if (segs.empty()) return gensizeerr("plotcontour3d: no contour lines found in the z range");
  double b[6]={xmin,xmax,ymin,ymax,zmin,zmax};
  gen result; plot3d_make_contour_marker(rx,ry,rz,segs,levels,b,result);
  return result;
#endif
}

static const char _plot3d_s []="plot3d";
static define_unary_function_eval_quoted (__plot3d,&_plot3d,_plot3d_s);
define_unary_function_ptr5( at_plot3d ,alias_at_plot3d,&__plot3d,_QUOTE_ARGUMENTS,true);

static const char _implicitplot3d_s []="implicitplot3d";
static define_unary_function_eval_quoted (__implicitplot3d,&_implicitplot3d,_implicitplot3d_s);
define_unary_function_ptr5( at_implicitplot3d ,alias_at_implicitplot3d,&__implicitplot3d,_QUOTE_ARGUMENTS,true);

static const char _plotparam3d_s []="plotparam3d";
static define_unary_function_eval_quoted (__plotparam3d,&_plotparam3d,_plotparam3d_s);
define_unary_function_ptr5( at_plotparam3d ,alias_at_plotparam3d,&__plotparam3d,_QUOTE_ARGUMENTS,true);

static const char _plotcontour3d_s []="plotcontour3d";
static define_unary_function_eval_quoted (__plotcontour3d,&_plotcontour3d,_plotcontour3d_s);
define_unary_function_ptr5( at_plotcontour3d ,alias_at_plotcontour3d,&__plotcontour3d,_QUOTE_ARGUMENTS,true);

#ifndef NO_NAMESPACE_GIAC
}
#endif
