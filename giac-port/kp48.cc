// p48: sampling helpers and 2D heat-map marker builder.
// sampletable(f,x=a..b,step=h) -> numeric [x,f(x)] matrix
// tableplot(M)                 -> __tableplot__ at_pnt marker (one or more y columns)
// heatmap(f,x=..,y=..,nx=,ny=,cmap=..[,zmin=,zmax=]) or heatmap(M[,cmap=..]) -> __heatmap__ marker
#include "giacPCH.h"
#include "kp48.h"
#include "vector.h"
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>
#include "gen.h"
#include "usual.h"
#include "prog.h"
#include "identificateur.h"
#include "subst.h"
#include "symbolic.h"
#include "misc.h"
#include "giacintl.h"
using namespace std;
#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

struct Kp48Anchor { double t,r,g,b; };
static const Kp48Anchor kp48_viridis[]={{0,68,1,84},{.25,59,82,139},{.5,33,145,140},{.75,94,201,98},{1,253,231,37}};
static const Kp48Anchor kp48_plasma[]={{0,13,8,135},{.14,84,2,163},{.29,139,10,165},{.43,185,50,137},{.57,219,92,104},{.71,244,136,73},{.86,254,188,43},{1,240,249,33}};
static const Kp48Anchor kp48_inferno[]={{0,0,0,4},{.125,31,12,72},{.25,85,15,109},{.375,136,34,106},{.5,186,54,85},{.625,227,89,51},{.75,249,140,10},{.875,249,201,50},{1,252,255,164}};
static const Kp48Anchor kp48_magma[]={{0,0,0,4},{.125,28,16,68},{.25,79,18,123},{.375,129,37,129},{.5,181,54,122},{.625,229,80,100},{.75,251,135,97},{.875,254,194,135},{1,252,253,191}};
static const Kp48Anchor kp48_cividis[]={{0,0,32,76},{.125,0,42,102},{.25,66,77,108},{.375,105,107,113},{.5,147,139,119},{.625,190,173,128},{.75,235,209,137},{.875,255,234,70},{1,255,249,191}};
static const Kp48Anchor kp48_coolwarm[]={{0,59,76,192},{.17,107,133,235},{.33,170,190,247},{.5,221,221,221},{.67,244,164,133},{.83,216,83,73},{1,180,4,38}};
static const Kp48Anchor kp48_turbo[]={{0,48,18,59},{.11,57,99,229},{.22,27,171,245},{.33,62,231,165},{.44,130,253,70},{.56,204,234,34},{.67,254,169,19},{.78,240,93,5},{.89,179,29,3},{1,122,4,3}};
static const Kp48Anchor kp48_gray[]={{0,0,0,0},{1,255,255,255}};
static const Kp48Anchor * kp48_anchors(int id,int & n){
  switch(id){ case KP48_CMAP_PLASMA: n=8; return kp48_plasma; case KP48_CMAP_INFERNO: n=9; return kp48_inferno;
    case KP48_CMAP_MAGMA: n=9; return kp48_magma; case KP48_CMAP_CIVIDIS: n=9; return kp48_cividis;
    case KP48_CMAP_COOLWARM: n=7; return kp48_coolwarm; case KP48_CMAP_TURBO: n=10; return kp48_turbo;
    case KP48_CMAP_GRAY: n=2; return kp48_gray; default: n=5; return kp48_viridis; }
}
const char *kp48_colormap_name(int id){
  static const char * names[KP48_CMAP_COUNT]={"viridis","plasma","inferno","magma","cividis","coolwarm","turbo","gray"};
  if(id<0||id>=KP48_CMAP_COUNT) id=0; return names[id];
}
bool kp48_colormap_index(const char *name,int & id){
  if(!name||!*name) return false; char b[24]; int n=0; for(;name[n]&&n<23;n++){ char c=name[n]; if(c>='A'&&c<='Z') c=(char)(c+32); b[n]=c; } b[n]=0;
  if(!strcmp(b,"viridis")||!strcmp(b,"default")) id=KP48_CMAP_VIRIDIS;
  else if(!strcmp(b,"plasma")) id=KP48_CMAP_PLASMA; else if(!strcmp(b,"inferno")||!strcmp(b,"heat")) id=KP48_CMAP_INFERNO;
  else if(!strcmp(b,"magma")) id=KP48_CMAP_MAGMA; else if(!strcmp(b,"cividis")) id=KP48_CMAP_CIVIDIS;
  else if(!strcmp(b,"coolwarm")) id=KP48_CMAP_COOLWARM; else if(!strcmp(b,"turbo")||!strcmp(b,"jet")||!strcmp(b,"rainbow")) id=KP48_CMAP_TURBO;
  else if(!strcmp(b,"gray")||!strcmp(b,"grey")||!strcmp(b,"grayscale")) id=KP48_CMAP_GRAY; else return false; return true;
}
void kp48_colormap_rgb(int id,double t,double & r,double & g,double & b){
  int n=0; const Kp48Anchor *a=kp48_anchors(id,n); if(!(t>0)) t=0; if(t>1) t=1;
  int k=0; while(k<n-2 && t>a[k+1].t) ++k; double u=(t-a[k].t)/(a[k+1].t-a[k].t);
  r=a[k].r+(a[k+1].r-a[k].r)*u; g=a[k].g+(a[k+1].g-a[k].g)*u; b=a[k].b+(a[k+1].b-a[k].b)*u;
}

static bool kp48_num(const gen & g,double & d,GIAC_CONTEXT){
  if(g.type==_INT_){ d=g.val; return true; } if(g.type==_DOUBLE_){ d=g._DOUBLE_val; return std::isfinite(d); }
  gen e=evalf_double(g,1,contextptr); if(e.type==_DOUBLE_ && std::isfinite(e._DOUBLE_val)){ d=e._DOUBLE_val; return true; } return false;
}
static bool kp48_stored(const gen & g,double & d){ if(g.type==_INT_){ d=g.val; return true; } if(g.type==_DOUBLE_){ d=g._DOUBLE_val; return std::isfinite(d); } return false; }
static std::string kp48_tag_of(const gen & g){ if(g.type!=_STRNG||g.subtype!=0) return std::string(); std::string s=g.print(0); if(s.size()>=2&&s[0]=='"'&&s[s.size()-1]=='"') s=s.substr(1,s.size()-2); return s; }
static void kp48_marker(const char *tag,const std::vector<double> & nums,gen & result){
  vecteur data; data.reserve(nums.size()+1); data.push_back(string2gen(tag,false)); for(size_t i=0;i<nums.size();++i){ gen gd(nums[i]); gd.subtype=0; data.push_back(gd); }
  vecteur wrap; wrap.push_back(gen(data,0)); wrap.push_back(gen(0)); result=symbolic(at_pnt,gen(wrap,_PNT__VECT));
}
static int kp48_cmap_from_gen(const gen & g){
  if(g.type==_INT_) return ((g.val%KP48_CMAP_COUNT)+KP48_CMAP_COUNT)%KP48_CMAP_COUNT;
  std::string s; if(g.type==_STRNG) s=g.print(0); else if(g.type==_IDNT) s=g._IDNTptr->id_name; else s=g.print(0);
  int id; if(kp48_colormap_index(s.c_str(),id)) return id; return -1;
}
static gen kp48_err(const char *msg,const context * contextptr){ return gensizeerr(msg); }

gen _sampletable(const gen & args,GIAC_CONTEXT){
  if(args.type==_STRNG&&args.subtype==-1) return args;
  vecteur v; if(args.type==_VECT&&args._VECTptr) v=*args._VECTptr; else v.push_back(args);
  if(v.empty()) return kp48_err("sampletable: missing function",contextptr);
  gen f=v[0], var=vx_var(); double xmin=-5,xmax=5,step=0; int N=0; bool haveRange=false;
  if(v.size()>=4 && v[1].type==_IDNT){
    double a,b; if(!kp48_num(v[2],a,contextptr)||!kp48_num(v[3],b,contextptr)||!(a<b)) return kp48_err("sampletable: bad range",contextptr);
    var=v[1]; xmin=a; xmax=b; haveRange=true; if(v.size()>=5) kp48_num(v[4],step,contextptr);
  }
  for(size_t i=1;i<v.size();++i){
    const gen & vi=v[i];
    if(vi.is_symb_of_sommet(at_equal)){
      gen lhs=vi._SYMBptr->feuille; if(lhs.type!=_VECT||!lhs._VECTptr||lhs._VECTptr->size()!=2) continue;
      gen opt=lhs._VECTptr->front(), val=lhs._VECTptr->back(); double a,b;
      if(opt.type==_IDNT){
        const char *name=opt._IDNTptr->id_name?opt._IDNTptr->id_name:"";
        if(chk_double_interval(val,a,b,contextptr) && a<b){ var=opt; xmin=a; xmax=b; haveRange=true; continue; }
        if(!strcmp(name,"stepsize")||!strcmp(name,"delta")||!strcmp(name,"inc")||!strcmp(name,"dt")){ kp48_num(val,step,contextptr); continue; }
        if(!strcmp(name,"n")||!strcmp(name,"samples")){ double d; if(kp48_num(val,d,contextptr)) N=(int)std::floor(d+0.5); continue; }
      }
    }
  }
  if(step==0 && v.size()>=3){ double d; const gen & tail=v.back(); if(!tail.is_symb_of_sommet(at_equal) && kp48_num(tail,d,contextptr) && d>0) step=d; }
  if(!haveRange) return kp48_err("sampletable: use x=a..b",contextptr);
  if(N>0){ if(N>2000) N=2000; step=(xmax-xmin)/double(N); }
  if(!(step>0)) step=(xmax-xmin)/10.0;
  if(!std::isfinite(step)||step<=0||(xmax-xmin)/step>2000.0) return kp48_err("sampletable: step too small (max 2000 rows)",contextptr);
  vecteur rows; double x=xmin; for(int i=0;i<=2000 && x<=xmax+1e-10*step;++i){
    gen ev=evalf_double(subst(f,var,gen(x),false,contextptr),1,contextptr); double y=std::numeric_limits<double>::quiet_NaN(); if(ev.type==_DOUBLE_ && std::isfinite(ev._DOUBLE_val)) y=ev._DOUBLE_val;
    vecteur row; row.push_back(gen(x)); row.push_back(gen(y)); rows.push_back(row); x=xmin+double(i+1)*step;
  }
  if(rows.empty()) return kp48_err("sampletable: no samples",contextptr);
  return gen(rows);
}

gen _tableplot(const gen & args,GIAC_CONTEXT){
  if(args.type==_STRNG&&args.subtype==-1) return args;
  const vecteur * mat=0; vecteur v;
  if(args.type==_VECT&&args._VECTptr){
    bool direct=!args._VECTptr->empty() && args._VECTptr->front().type==_VECT; const vecteur & fr=*args._VECTptr->front()._VECTptr;
    if(direct && !fr.empty() && (fr.front().type==_INT_||fr.front().type==_DOUBLE_)) mat=args._VECTptr;
    else { v=*args._VECTptr; if(!v.empty()&&v[0].type==_VECT&&v[0]._VECTptr) mat=v[0]._VECTptr; }
  }
  if(!mat) return kp48_err("tableplot: expected numeric matrix",contextptr);
  const vecteur & rows=*mat; int nr=(int)rows.size(); if(nr<2) return kp48_err("tableplot: need at least two rows",contextptr);
  int nc=0; for(int r=0;r<nr;++r){ if(rows[r].type!=_VECT||!rows[r]._VECTptr||rows[r]._VECTptr->empty()) return kp48_err("tableplot: expected numeric matrix",contextptr); if(!nc) nc=(int)rows[r]._VECTptr->size(); else if(int(rows[r]._VECTptr->size())!=nc) return kp48_err("tableplot: ragged matrix",contextptr); }
  if(nc<2) return kp48_err("tableplot: need x and at least one y column",contextptr);
  int nt=nc-1; std::vector<double> nums; nums.reserve(3+(size_t)nr*nc); nums.push_back(double(nr)); nums.push_back(double(nt));
  int validx=0; for(int r=0;r<nr;++r){ double x; if(!kp48_num((*rows[r]._VECTptr)[0],x,contextptr)) x=std::numeric_limits<double>::quiet_NaN(); if(std::isfinite(x)) validx++; nums.push_back(x); }
  for(int c=1;c<nc;++c) for(int r=0;r<nr;++r){ double y; if(!kp48_num((*rows[r]._VECTptr)[c],y,contextptr)) y=std::numeric_limits<double>::quiet_NaN(); nums.push_back(y); }
  if(validx<2) return kp48_err("tableplot: need at least two numeric x values",contextptr);
  gen result; kp48_marker("__tableplot__",nums,result); return result;
}

gen _heatmap(const gen & args,GIAC_CONTEXT){
  if(args.type==_STRNG&&args.subtype==-1) return args;
  vecteur v; const vecteur * mat=0; size_t optStart=1;
  if(args.type==_VECT&&args._VECTptr){ v=*args._VECTptr; if(!v.empty()&&v[0].type==_VECT&&v[0]._VECTptr){
      const vecteur & fr=*v[0]._VECTptr; bool direct=!fr.empty() && (fr.front().type==_INT_||fr.front().type==_DOUBLE_);
      if(direct){ mat=args._VECTptr; optStart=v.size(); } else mat=v[0]._VECTptr;
    } } else v.push_back(args);
  if(v.empty()) return kp48_err("heatmap: missing data",contextptr);
  bool matrix=mat!=0;
  int nx=49,ny=37,cmap=KP48_CMAP_VIRIDIS; double xmin=-3,xmax=3,ymin=-3,ymax=3,zmin=0,zmax=0; bool havez=false,havex=false,havey=false;
  gen f=matrix?gen(0):v[0],xvar=vx_var(),yvar=y__IDNT_e;
  if(matrix){ const vecteur & rows=*mat; ny=(int)rows.size(); if(ny<2||ny>101) return kp48_err("heatmap: matrix needs 2..101 rows",contextptr); if(rows[0].type!=_VECT||!rows[0]._VECTptr) return kp48_err("heatmap: expected numeric matrix",contextptr); nx=(int)rows[0]._VECTptr->size(); if(nx<2||nx>101) return kp48_err("heatmap: matrix needs 2..101 columns",contextptr); for(int j=0;j<ny;++j) if(rows[j].type!=_VECT||!rows[j]._VECTptr||int(rows[j]._VECTptr->size())!=nx) return kp48_err("heatmap: ragged matrix",contextptr); xmin=0; xmax=nx-1; ymin=0; ymax=ny-1; havex=havey=true; }
  for(size_t i=optStart;i<v.size();++i){
    const gen & vi=v[i]; if(!vi.is_symb_of_sommet(at_equal)) continue; gen lhs=vi._SYMBptr->feuille; if(lhs.type!=_VECT||!lhs._VECTptr||lhs._VECTptr->size()!=2) continue;
    gen opt=lhs._VECTptr->front(), val=lhs._VECTptr->back(); double a,b;
    if(opt.type==_IDNT){
      const char *name=opt._IDNTptr->id_name?opt._IDNTptr->id_name:"";
      if(!strcmp(name,"cmap")||!strcmp(name,"colormap")||!strcmp(name,"palette")){ int c=kp48_cmap_from_gen(val); if(c>=0) cmap=c; continue; }
      if(chk_double_interval(val,a,b,contextptr)&&a<b){ if(!strcmp(name,"z")){ zmin=a; zmax=b; havez=true; continue; } if(!matrix){ if(!strcmp(name,"x")||!havex){ xvar=opt; xmin=a; xmax=b; havex=true; continue; } if(!strcmp(name,"y")||!havey){ yvar=opt; ymin=a; ymax=b; havey=true; continue; } } }
      double d; if(!strcmp(name,"nx")||!strcmp(name,"ny")||!strcmp(name,"grid")){ if(kp48_num(val,d,contextptr)){ int n=(int)std::floor(d+0.5); if(n>=2&&n<=101){ if(!strcmp(name,"nx")) nx=n; else if(!strcmp(name,"ny")) ny=n; else nx=ny=n; } } continue; }
      if(!strcmp(name,"zmin")){ if(kp48_num(val,d,contextptr)){ zmin=d; havez=true; } continue; } if(!strcmp(name,"zmax")){ if(kp48_num(val,d,contextptr)){ zmax=d; havez=true; } continue; }
    }
  }
  if(!(xmin<xmax)||!(ymin<ymax)) return kp48_err("heatmap: bad range",contextptr);
  if(!havez) { zmin=1e300; zmax=-1e300; } std::vector<double> vals((size_t)nx*ny,std::numeric_limits<double>::quiet_NaN()); double lo=1e300,hi=-1e300;
  if(matrix){ const vecteur & rows=*mat; for(int j=0;j<ny;++j) for(int i=0;i<nx;++i){ double d; if(kp48_num((*rows[j]._VECTptr)[i],d,contextptr)){ vals[(size_t)(ny-1-j)*nx+i]=d; if(d<lo)lo=d; if(d>hi)hi=d; } } }
  else { for(int j=0;j<ny;++j){ double y=ymin+(ymax-ymin)*double(j)/double(ny-1); for(int i=0;i<nx;++i){ double x=xmin+(xmax-xmin)*double(i)/double(nx-1); gen xy=subst(f,makevecteur(xvar,yvar),makevecteur(gen(x),gen(y)),false,contextptr); gen ev=evalf_double(xy,1,contextptr); if(ev.type==_DOUBLE_&&std::isfinite(ev._DOUBLE_val)){ vals[(size_t)j*nx+i]=ev._DOUBLE_val; if(ev._DOUBLE_val<lo)lo=ev._DOUBLE_val; if(ev._DOUBLE_val>hi)hi=ev._DOUBLE_val; } } } }
  if(lo>hi) return kp48_err("heatmap: no finite values",contextptr);
  if(!havez){ zmin=lo; zmax=hi; } if(!(zmax>zmin)){ double pad=(zmax==zmin&&zmax!=0)?std::fabs(zmax)*0.01:1.0; zmin-=pad; zmax+=pad; }
  std::vector<double> nums; nums.reserve(10+vals.size()); nums.push_back(double(nx)); nums.push_back(double(ny)); nums.push_back(double(cmap)); nums.push_back(xmin); nums.push_back(xmax); nums.push_back(ymin); nums.push_back(ymax); nums.push_back(zmin); nums.push_back(zmax);
  for(size_t i=0;i<vals.size();++i) nums.push_back(vals[i]);
  gen result; kp48_marker("__heatmap__",nums,result); return result;
}

#define KP48_REG(name) static const char _##name##_s [] = #name; static define_unary_function_eval (__##name,&_##name,_##name##_s); define_unary_function_ptr5(at_##name,alias_at_##name,&__##name,0,true);
KP48_REG(sampletable)
KP48_REG(tableplot)
KP48_REG(heatmap)
static const char _plotheatmap_s []="plotheatmap";
static define_unary_function_eval (__plotheatmap,&_heatmap,_plotheatmap_s);
define_unary_function_ptr5(at_plotheatmap,alias_at_plotheatmap,&__plotheatmap,0,true);
#ifndef NO_NAMESPACE_GIAC
}
#endif
