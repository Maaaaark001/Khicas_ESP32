/* graphest_core.cc - trimmed Graphest/GrafEQ-style reliable relation plotter for ESP32.
 * Reference: Graphest Rust sources (unageek/graphest) and Tupper SIGGRAPH 2001.
 * No Rust code, crates, GMP/MPFR/Arb/FLINT or FFTW are compiled or linked here.
 * Numeric interval arithmetic uses outward-rounded IEEE-754 double plus conservative
 * libm pads for transcendental functions.  It is a finite-resolution, double-precision
 * port, not a claim of arbitrary-precision formal proof. */
#include "graphest_core.h"
#include <math.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <float.h>

namespace {
const int MAXN = 420;
const int MAXT = 420;
const double PI = 3.14159265358979323846264338327950288;
const double TWO_PI = 6.283185307179586476925286766559;
enum TokKind { TK_END = 0, TK_NUM, TK_ID, TK_OP };
enum NodeKind {
    N_NUM = 1, N_X, N_Y, N_ADD, N_SUB, N_MUL, N_DIV, N_POW, N_NEG,
    N_SIN, N_COS, N_TAN, N_ASIN, N_ACOS, N_ATAN, N_SINH, N_COSH, N_TANH,
    N_EXP, N_LN, N_LOG10, N_SQRT, N_ABS, N_FLOOR, N_CEIL, N_SIGN, N_MIN, N_MAX,
    N_EQ, N_NE, N_LT, N_LE, N_GT, N_GE, N_AND, N_OR, N_NOT
};
struct Token { unsigned char kind; unsigned char len; char text[12]; double num; };
struct Node { unsigned char kind; int a, b; double val; };
struct Parser {
    Token tok[MAXT]; int nt, pos, nn, err; char msg[80]; Node nd[MAXN];
};
static Parser P;

static int is_alpha(char c){ return (c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_'; }
static int is_digit(char c){ return c>='0' && c<='9'; }
static char lowerc(char c){ return (c>='A' && c<='Z') ? (char)(c+32) : c; }
static int add_tok(unsigned char kind, const char *s, int len, double num){
    if (P.nt >= MAXT){ P.err=1; snprintf(P.msg,sizeof(P.msg),"too many tokens"); return -1; }
    Token *t=&P.tok[P.nt++]; t->kind=kind; t->num=num; t->len=(unsigned char)(len>11?11:len);
    for (int i=0;i<len && i<11;i++) t->text[i]=s[i];
    t->text[t->len]=0;
    return 0;
}
static int tokenize(const char *s){
    P.nt=P.pos=P.nn=0; P.err=0; P.msg[0]=0;
    const char *p=s;
    while (*p){
        while (*p==' ' || *p=='\t' || *p=='\r' || *p=='\n') p++;
        if (!*p) break;
        if (is_digit(*p) || (*p=='.' && is_digit(p[1]))){
            char *end=0; double v=strtod(p,&end);
            if (end==p){ P.err=1; snprintf(P.msg,sizeof(P.msg),"bad number"); return -1; }
            add_tok(TK_NUM,p,(int)(end-p),v); p=end; continue;
        }
        if (is_alpha(*p)){
            const char *q=p; while (is_alpha(*p) || is_digit(*p)) p++;
            char b[12]; int n=(int)(p-q); if (n>11) n=11;
            for (int i=0;i<n;i++) b[i]=lowerc(q[i]);
            b[n]=0;
            add_tok(TK_ID,b,n,0); continue;
        }
        if ((p[0]=='<' && p[1]=='=') || (p[0]=='>' && p[1]=='=') ||
            (p[0]=='=' && p[1]=='=') || (p[0]=='!' && p[1]=='=') ||
            (p[0]=='&' && p[1]=='&') || (p[0]=='|' && p[1]=='|')){
            add_tok(TK_OP,p,2,0); p+=2; continue;
        }
        if (strchr("+-*/^(),<>=!&|",*p)){ add_tok(TK_OP,p,1,0); p++; continue; }
        P.err=1; snprintf(P.msg,sizeof(P.msg),"bad character %c",*p); return -1;
    }
    add_tok(TK_END,"",0,0); return P.err?-1:0;
}
static int is_op(const char *s){ Token &t=P.tok[P.pos]; return t.kind==TK_OP && strcmp(t.text,s)==0; }
static int is_word(const char *s){ Token &t=P.tok[P.pos]; return t.kind==TK_ID && strcmp(t.text,s)==0; }
static int eat_op(const char *s){ if (is_op(s)){ P.pos++; return 1; } return 0; }
static int node(unsigned char kind,int a,int b,double val){
    if (P.nn>=MAXN){ P.err=1; if (!P.msg[0]) snprintf(P.msg,sizeof(P.msg),"expression too complex"); return 0; }
    int i=P.nn++; P.nd[i].kind=kind; P.nd[i].a=a; P.nd[i].b=b; P.nd[i].val=val; return i;
}
static int parse_expr(void);
static int parse_unary(void);
static int parse_primary(void){
    Token &t=P.tok[P.pos];
    if (t.kind==TK_NUM){ P.pos++; return node(N_NUM,0,0,t.num); }
    if (eat_op("(")){ int r=parse_expr(); if (!eat_op(")")){ P.err=1; snprintf(P.msg,sizeof(P.msg),"missing )"); return 0; } return r; }
    if (is_op("|")){ P.pos++; int r=parse_expr(); if (!eat_op("|")){ P.err=1; snprintf(P.msg,sizeof(P.msg),"missing |"); return 0; } return node(N_ABS,r,0,0); }
    if (t.kind==TK_ID){
        char name[12]; strcpy(name,t.text); P.pos++;
        if (!strcmp(name,"x")) return node(N_X,0,0,0);
        if (!strcmp(name,"y")) return node(N_Y,0,0,0);
        if (!strcmp(name,"pi")) return node(N_NUM,0,0,PI);
        if (!strcmp(name,"e")) return node(N_NUM,0,0,2.71828182845904523536);
        if (!strcmp(name,"tau")) return node(N_NUM,0,0,TWO_PI);
        int op=0, binary=0;
        if (!strcmp(name,"sin")) op=N_SIN; else if (!strcmp(name,"cos")) op=N_COS;
        else if (!strcmp(name,"tan")) op=N_TAN; else if (!strcmp(name,"asin")) op=N_ASIN;
        else if (!strcmp(name,"acos")) op=N_ACOS; else if (!strcmp(name,"atan")) op=N_ATAN;
        else if (!strcmp(name,"sinh")) op=N_SINH; else if (!strcmp(name,"cosh")) op=N_COSH;
        else if (!strcmp(name,"tanh")) op=N_TANH; else if (!strcmp(name,"exp")) op=N_EXP;
        else if (!strcmp(name,"ln") || !strcmp(name,"log")) op=N_LN;
        else if (!strcmp(name,"log10")) op=N_LOG10; else if (!strcmp(name,"sqrt")) op=N_SQRT;
        else if (!strcmp(name,"abs")) op=N_ABS; else if (!strcmp(name,"floor")) op=N_FLOOR;
        else if (!strcmp(name,"ceil")) op=N_CEIL; else if (!strcmp(name,"sign")) op=N_SIGN;
        else if (!strcmp(name,"min")){ op=N_MIN; binary=1; }
        else if (!strcmp(name,"max")){ op=N_MAX; binary=1; }
        if (op && eat_op("(")){
            int a=parse_expr();
            if (binary){ if (!eat_op(",")){ P.err=1; snprintf(P.msg,sizeof(P.msg),"expected ,"); return 0; } int b=parse_expr(); if (!eat_op(")")){ P.err=1; snprintf(P.msg,sizeof(P.msg),"missing )"); return 0; } return node((unsigned char)op,a,b,0); }
            if (!eat_op(")")){ P.err=1; snprintf(P.msg,sizeof(P.msg),"missing )"); return 0; } return node((unsigned char)op,a,0,0);
        }
        if (!strcmp(name,"true")) return node(N_NUM,0,0,1);
        if (!strcmp(name,"false")) return node(N_NUM,0,0,0);
        P.err=1; snprintf(P.msg,sizeof(P.msg),"unknown %s",name); return 0;
    }
    P.err=1; if (!P.msg[0]) snprintf(P.msg,sizeof(P.msg),"unexpected token"); return 0;
}
static int parse_power(void){ int a=parse_primary(); if (eat_op("^")){ int b=parse_unary(); return node(N_POW,a,b,0); } return a; }
static int parse_unary(void){
    if (eat_op("+")) return parse_unary();
    if (eat_op("-")){ int a=parse_unary(); return node(N_NEG,a,0,0); }
    return parse_power();
}
static int starts_primary(void){
    Token &t=P.tok[P.pos];
    if (t.kind==TK_NUM) return 1;
    if (t.kind==TK_ID && strcmp(t.text,"and") && strcmp(t.text,"or") && strcmp(t.text,"not")) return 1;
    return is_op("(");
}
static int parse_term(void){ int a=parse_unary();
    for(;;){ if (eat_op("*")){ int b=parse_unary(); a=node(N_MUL,a,b,0); }
        else if (eat_op("/")){ int b=parse_unary(); a=node(N_DIV,a,b,0); }
        else if (starts_primary()){ int b=parse_unary(); a=node(N_MUL,a,b,0); }
        else break; }
    return a;
}
static int parse_expr(void){ int a=parse_term();
    for(;;){ if (eat_op("+")){ int b=parse_term(); a=node(N_ADD,a,b,0); }
        else if (eat_op("-")){ int b=parse_term(); a=node(N_SUB,a,b,0); }
        else break; }
    return a;
}
static int parse_cmp(void){
    int lhs=parse_expr(); int cmp=0, op=0;
    if (is_op("=") || is_op("==")){ op=N_EQ; cmp=1; }
    else if (is_op("!=")){ op=N_NE; cmp=1; } else if (is_op("<")){ op=N_LT; cmp=1; }
    else if (is_op("<=")){ op=N_LE; cmp=1; } else if (is_op(">")){ op=N_GT; cmp=1; }
    else if (is_op(">=")){ op=N_GE; cmp=1; }
    if (!cmp) return node(N_EQ,lhs,node(N_NUM,0,0,0.0),0);
    P.pos++; int rhs=parse_expr(); int res=node((unsigned char)op,lhs,rhs,0);
    while (is_op("=") || is_op("==") || is_op("!=") || is_op("<") || is_op("<=") || is_op(">") || is_op(">=")){
        int op2=N_EQ; if (is_op("!=")) op2=N_NE; else if (is_op("<")) op2=N_LT; else if (is_op("<=")) op2=N_LE; else if (is_op(">")) op2=N_GT; else if (is_op(">=")) op2=N_GE;
        P.pos++; int rhs2=parse_expr(); int c2=node((unsigned char)op2,rhs,rhs2,0); res=node(N_AND,res,c2,0); rhs=rhs2;
    }
    return res;
}
static int parse_not_rel(void){ if (is_word("not") || is_op("!")){ P.pos++; int a=parse_not_rel(); return node(N_NOT,a,0,0); } return parse_cmp(); }
static int parse_and2(void){ int a=parse_not_rel(); while (is_word("and") || is_op("&&")){ P.pos++; int b=parse_not_rel(); a=node(N_AND,a,b,0); } return a; }
static int parse_or2(void){ int a=parse_and2(); while (is_word("or") || is_op("||")){ P.pos++; int b=parse_and2(); a=node(N_OR,a,b,0); } return a; }
static int parse_rel(const char *s){ if (tokenize(s)<0) return -1; P.pos=0; int r=parse_or2(); if (!P.err && P.tok[P.pos].kind!=TK_END){ P.err=1; snprintf(P.msg,sizeof(P.msg),"trailing input"); } return P.err?-1:r; }

struct IV { double lo, hi; };
static int g_outward = 1;
static IV whole(void){ IV r={-INFINITY,INFINITY}; return r; }
static IV exact(double v){ IV r={v,v}; return r; }
static double pad_lo(double v){ if (isnan(v)) return -INFINITY; if (!isfinite(v)) return v; return nextafter(v,-INFINITY); }
static double pad_hi(double v){ if (isnan(v)) return INFINITY; if (!isfinite(v)) return v; return nextafter(v,INFINITY); }
static IV finish(double lo,double hi){ if (isnan(lo)||isnan(hi)) return whole(); IV r; if (g_outward){ r.lo=pad_lo(lo); r.hi=pad_hi(hi); } else { r.lo=lo; r.hi=hi; } if (r.lo>r.hi){ double t=r.lo; r.lo=r.hi; r.hi=t; } return r; }
static int contains(double a,double b,double x){ return a<=x && x<=b; }
static double min2(double a,double b){ return a<b?a:b; }
static double max2(double a,double b){ return a>b?a:b; }
static int contains_periodic(double a,double b,double phase,double period){
    if (!isfinite(a)||!isfinite(b)) return 1;
    double k=ceil((a-phase)/period); double x=phase+k*period;
    return x<=b + 1e-14;
}
static IV iv_add(const IV &a,const IV &b){ return finish(a.lo+b.lo,a.hi+b.hi); }
static IV iv_sub(const IV &a,const IV &b){ return finish(a.lo-b.hi,a.hi-b.lo); }
static IV iv_neg(const IV &a){ IV r={-a.hi,-a.lo}; return r; }
static IV iv_mul(const IV &a,const IV &b){
    if ((isinf(a.lo)||isinf(a.hi)||isinf(b.lo)||isinf(b.hi))){
        if ((a.lo==0&&isinf(b.lo))||(a.lo==0&&isinf(b.hi))||(a.hi==0&&isinf(b.lo))||(a.hi==0&&isinf(b.hi))||
            (b.lo==0&&isinf(a.lo))||(b.lo==0&&isinf(a.hi))||(b.hi==0&&isinf(a.lo))||(b.hi==0&&isinf(a.hi))) return whole();
    }
    double v[4]={a.lo*b.lo,a.lo*b.hi,a.hi*b.lo,a.hi*b.hi};
    double lo=v[0],hi=v[0]; for(int i=1;i<4;i++){ if (isnan(v[i])) return whole(); lo=min2(lo,v[i]); hi=max2(hi,v[i]); }
    return finish(lo,hi);
}
static IV iv_div(const IV &a,const IV &b){
    if (contains(b.lo,b.hi,0.0)) return whole();
    double v[4]={a.lo/b.lo,a.lo/b.hi,a.hi/b.lo,a.hi/b.hi};
    double lo=v[0],hi=v[0]; for(int i=1;i<4;i++){ if (isnan(v[i])) return whole(); lo=min2(lo,v[i]); hi=max2(hi,v[i]); }
    return finish(lo,hi);
}
static IV iv_ipow(const IV &a,int n){
    if (n==0) return exact(1.0);
    if (n<0){ if (contains(a.lo,a.hi,0.0)) return whole(); return iv_div(exact(1.0),iv_ipow(a,-n)); }
    if ((n&1)==0 && a.lo<=0.0 && a.hi>=0.0){
        double m=max2(fabs(a.lo),fabs(a.hi)); double r=m; for(int i=1;i<n;i++) r*=m; return finish(0.0,r);
    }
    double p1=pow(a.lo,n), p2=pow(a.hi,n); if (isnan(p1)||isnan(p2)) return whole();
    return finish(min2(p1,p2),max2(p1,p2));
}
static IV iv_sin(const IV &a){
    if (!isfinite(a.lo)||!isfinite(a.hi)||a.hi-a.lo>=TWO_PI) return finish(-1,1);
    double s1=sin(a.lo),s2=sin(a.hi); double lo=min2(s1,s2),hi=max2(s1,s2);
    if (contains_periodic(a.lo,a.hi,PI/2,TWO_PI)) hi=1.0;
    if (contains_periodic(a.lo,a.hi,3*PI/2,TWO_PI)) lo=-1.0;
    return finish(max2(lo,-1.0),min2(hi,1.0));
}
static IV iv_cos(const IV &a){
    if (!isfinite(a.lo)||!isfinite(a.hi)||a.hi-a.lo>=TWO_PI) return finish(-1,1);
    double s1=cos(a.lo),s2=cos(a.hi); double lo=min2(s1,s2),hi=max2(s1,s2);
    if (contains_periodic(a.lo,a.hi,0,TWO_PI)) hi=1.0;
    if (contains_periodic(a.lo,a.hi,PI,TWO_PI)) lo=-1.0;
    return finish(max2(lo,-1.0),min2(hi,1.0));
}
static IV iv_tan(const IV &a){
    if (!isfinite(a.lo)||!isfinite(a.hi)||a.hi-a.lo>=PI) return whole();
    if (contains_periodic(a.lo,a.hi,PI/2,PI)) return whole();
    return finish(tan(a.lo),tan(a.hi));
}
static IV iv_atan(const IV &a){ return finish(atan(a.lo),atan(a.hi)); }
static IV iv_asin(const IV &a){ if (a.hi<-1.0||a.lo>1.0) return whole(); double lo=max2(a.lo,-1.0),hi=min2(a.hi,1.0); return finish(asin(lo),asin(hi)); }
static IV iv_acos(const IV &a){ if (a.hi<-1.0||a.lo>1.0) return whole(); double lo=max2(a.lo,-1.0),hi=min2(a.hi,1.0); return finish(acos(hi),acos(lo)); }
static IV iv_sinh(const IV &a){ return finish(sinh(a.lo),sinh(a.hi)); }
static IV iv_cosh(const IV &a){ if (a.lo<=0.0 && a.hi>=0.0) return finish(1.0,max2(cosh(a.lo),cosh(a.hi))); double p=cosh(a.lo),q=cosh(a.hi); return finish(min2(p,q),max2(p,q)); }
static IV iv_tanh(const IV &a){ return finish(tanh(a.lo),tanh(a.hi)); }
static IV iv_exp(const IV &a){ double lo,hi; if (a.lo>709.0) lo=INFINITY; else lo=exp(a.lo); if (a.hi>709.0) hi=INFINITY; else hi=exp(a.hi); return finish(lo,hi); }
static IV iv_ln(const IV &a){ if (a.hi<=0.0) return whole(); double lo=(a.lo<=0.0)?-INFINITY:log(a.lo); double hi=log(a.hi); if (isnan(hi)) return whole(); return finish(lo,hi); }
static IV iv_log10(const IV &a){ if (a.hi<=0.0) return whole(); double lo=(a.lo<=0.0)?-INFINITY:log10(a.lo); double hi=log10(a.hi); if (isnan(hi)) return whole(); return finish(lo,hi); }
static IV iv_sqrt(const IV &a){ if (a.hi<0.0) return whole(); double lo=max2(a.lo,0.0); double hi=max2(a.hi,0.0); return finish(sqrt(lo),sqrt(hi)); }
static IV iv_abs(const IV &a){ if (a.lo>=0.0) return a; if (a.hi<=0.0){ IV r={-a.hi,-a.lo}; return r; } return finish(0.0,max2(-a.lo,a.hi)); }
static IV iv_floor(const IV &a){ IV r={floor(a.lo),floor(a.hi)}; return r; }
static IV iv_ceil(const IV &a){ IV r={ceil(a.lo),ceil(a.hi)}; return r; }
static IV iv_sign(const IV &a){ if (a.lo>0.0) return exact(1.0); if (a.hi<0.0) return exact(-1.0); if (a.lo==0.0&&a.hi==0.0) return exact(0.0); IV r={-1.0,1.0}; return r; }

static int s_visit[MAXN]; static int s_stamp=1;
static int eval_num_run(int idx,const IV &xv,const IV &yv,int outward,IV &out,int stamp);
static int eval_num(int idx,const IV &xv,const IV &yv,int outward,IV &out){
    int stamp=++s_stamp; if (stamp<=0){ memset(s_visit,0,sizeof(s_visit)); stamp=s_stamp=1; } return eval_num_run(idx,xv,yv,outward,out,stamp);
}
static int eval_num_run(int idx,const IV &xv,const IV &yv,int outward,IV &out,int stamp){
    if (idx<0||idx>=P.nn||s_visit[idx]==stamp) { out=whole(); return 0; }
    s_visit[idx]=stamp; Node &n=P.nd[idx]; int ok=1;
    switch(n.kind){
      case N_NUM: out=exact(n.val); break;
      case N_X: out=xv; break; case N_Y: out=yv; break;
      default: break;
    }
    if (n.kind==N_NUM||n.kind==N_X||n.kind==N_Y){ return 1; }
    if (n.kind==N_ADD||n.kind==N_SUB||n.kind==N_MUL||n.kind==N_DIV||n.kind==N_POW||n.kind==N_MIN||n.kind==N_MAX){
        IV a,b; ok = eval_num_run(n.a,xv,yv,outward,a,stamp) && eval_num_run(n.b,xv,yv,outward,b,stamp);
        if (ok){
            if (n.kind==N_ADD) out=iv_add(a,b); else if (n.kind==N_SUB) out=iv_sub(a,b);
            else if (n.kind==N_MUL) out=iv_mul(a,b); else if (n.kind==N_DIV) out=iv_div(a,b);
            else if (n.kind==N_MIN){ IV r={min2(a.lo,b.lo),min2(a.hi,b.hi)}; out=r; }
            else if (n.kind==N_MAX){ IV r={max2(a.lo,b.lo),max2(a.hi,b.hi)}; out=r; }
            else {
                if (P.nd[n.b].kind==N_NUM){ double e=P.nd[n.b].val; int k=(int)floor(e+0.5); if (fabs(e-(double)k)<1e-12) out=iv_ipow(a,k); else if (a.lo>=0.0) out=iv_exp(iv_mul(b,iv_ln(a))); else out=whole(); }
                else if (fabs(b.lo-b.hi)<1e-14){ double e=b.lo; int k=(int)floor(e+0.5); if (fabs(e-(double)k)<1e-12) out=iv_ipow(a,k); else if (a.lo>=0.0) out=iv_exp(iv_mul(b,iv_ln(a))); else out=whole(); }
                else if (a.lo>=0.0) out=iv_exp(iv_mul(b,iv_ln(a))); else out=whole();
            }
        } else out=whole();
    } else if (n.kind==N_NEG){ IV a; ok=eval_num_run(n.a,xv,yv,outward,a,stamp); out=ok?iv_neg(a):whole(); }
    else { IV a,b; ok=eval_num_run(n.a,xv,yv,outward,a,stamp); if (n.kind==N_MIN||n.kind==N_MAX) ok = ok && eval_num_run(n.b,xv,yv,outward,b,stamp);
        if (!ok) out=whole(); else switch(n.kind){
            case N_SIN: out=iv_sin(a); break; case N_COS: out=iv_cos(a); break; case N_TAN: out=iv_tan(a); break;
            case N_ASIN: out=iv_asin(a); break; case N_ACOS: out=iv_acos(a); break; case N_ATAN: out=iv_atan(a); break;
            case N_SINH: out=iv_sinh(a); break; case N_COSH: out=iv_cosh(a); break; case N_TANH: out=iv_tanh(a); break;
            case N_EXP: out=iv_exp(a); break; case N_LN: out=iv_ln(a); break; case N_LOG10: out=iv_log10(a); break;
            case N_SQRT: out=iv_sqrt(a); break; case N_ABS: out=iv_abs(a); break; case N_FLOOR: out=iv_floor(a); break;
            case N_CEIL: out=iv_ceil(a); break; case N_SIGN: out=iv_sign(a); break;
            default: out=whole(); break;
        }
    }
    return ok;
}
/* truth: 0=false, 1=true, 2=unknown */
static int cmp_truth(int op,const IV &d){
    int pos = d.lo>0.0, neg = d.hi<0.0, zero = (d.lo<=0.0 && d.hi>=0.0);
    switch(op){
      case N_EQ: if (pos||neg) return 0; if (d.lo==0.0&&d.hi==0.0) return 1; return 2;
      case N_NE: if (pos||neg) return 1; if (d.lo==0.0&&d.hi==0.0) return 0; return 2;
      case N_LT: if (d.hi<0.0) return 1; if (d.lo>=0.0) return 0; return 2;
      case N_LE: if (d.hi<=0.0) return 1; if (d.lo>0.0) return 0; return 2;
      case N_GT: if (d.lo>0.0) return 1; if (d.hi<=0.0) return 0; return 2;
      case N_GE: if (d.lo>=0.0) return 1; if (d.hi<0.0) return 0; return 2;
    } (void)zero; return 2;
}
static int and3(int a,int b){ if (a==0||b==0) return 0; if (a==1&&b==1) return 1; return 2; }
static int or3(int a,int b){ if (a==1||b==1) return 1; if (a==0&&b==0) return 0; return 2; }
static int eval_bool(int idx,const IV &xv,const IV &yv,int outward){
    if (idx<0||idx>=P.nn) return 2;
    Node &n=P.nd[idx];
    if (n.kind==N_AND) return and3(eval_bool(n.a,xv,yv,outward),eval_bool(n.b,xv,yv,outward));
    if (n.kind==N_OR) return or3(eval_bool(n.a,xv,yv,outward),eval_bool(n.b,xv,yv,outward));
    if (n.kind==N_NOT){ int a=eval_bool(n.a,xv,yv,outward); return a==2?2:(a?0:1); }
    if (n.kind==N_EQ||n.kind==N_NE||n.kind==N_LT||n.kind==N_LE||n.kind==N_GT||n.kind==N_GE){
        IV a,b; if (!eval_num(n.a,xv,yv,outward,a) || !eval_num(n.b,xv,yv,outward,b)) return 2;
        return cmp_truth(n.kind,iv_sub(a,b));
    }
    /* a numeric expression used as a boolean reads as expr != 0 */
    IV a; if (!eval_num(idx,xv,yv,outward,a)) return 2; IV z=exact(0.0); return cmp_truth(N_NE,iv_sub(a,z));
}

static int g_w,g_h,g_root; static double g_xmin,g_xmax,g_ymin,g_ymax; static unsigned char *g_out; static long g_evals; static int g_min=1; /* minimum classified pixel region (px) */
static const long BUDGET=1600000;
static void fill_rect(int ix0,int ix1,int iy0,int iy1,unsigned char val){ for(int iy=iy0;iy<iy1;iy++) for(int ix=ix0;ix<ix1;ix++) g_out[iy*g_w+ix]=val; }
static void subdivide(int ix0,int ix1,int iy0,int iy1){
    if (ix0>=ix1||iy0>=iy1) return;
    if (g_evals>BUDGET){ fill_rect(ix0,ix1,iy0,iy1,1); return; }
    double x0=g_xmin+(g_xmax-g_xmin)*(double)ix0/g_w, x1=g_xmin+(g_xmax-g_xmin)*(double)ix1/g_w;
    double y0=g_ymin+(g_ymax-g_ymin)*(double)(g_h-iy1)/g_h, y1=g_ymin+(g_ymax-g_ymin)*(double)(g_h-iy0)/g_h;
    IV xv={x0,x1}, yv={y0,y1}; g_evals++; int r=eval_bool(g_root,xv,yv,1);
    if (r==0) return;
    if (r==1){ fill_rect(ix0,ix1,iy0,iy1,2); return; }
    if (ix1-ix0<=g_min && iy1-iy0<=g_min){
        /* Base region: classify at its midpoint.  g_min=1 is per-pixel; larger
         * settings deliberately coarsen both drawing and classification. */
        IV xp={0.5*(x0+x1),0.5*(x0+x1)}, yp={0.5*(y0+y1),0.5*(y0+y1)}; g_evals++;
        g_outward=0; int pt=eval_bool(g_root,xp,yp,0); g_outward=1;
        fill_rect(ix0,ix1,iy0,iy1,(pt==1)?2:1); return;
    }
    if (ix1-ix0>=iy1-iy0){ int mid=(ix0+ix1)/2; subdivide(ix0,mid,iy0,iy1); subdivide(mid,ix1,iy0,iy1); }
    else { int mid=(iy0+iy1)/2; subdivide(ix0,ix1,iy0,mid); subdivide(ix0,ix1,mid,iy1); }
}
} // namespace

extern "C" int graphest_check_parse(const char *expr, char *err, unsigned int errcap){
    const char *s=expr?expr:""; int r=parse_rel(s); if (r<0){ if (err&&errcap){ snprintf(err,errcap,"%s",P.msg[0]?P.msg:"parse error"); } return -1; } if (err&&errcap) err[0]=0; return 0;
}
extern "C" int graphest_render_ex(const char *expr,double xmin,double xmax,double ymin,double ymax,int width,int height,int min_px,unsigned char *out,GraphestResult *stats){
    if (!out||width<1||height<1||width>512||height>512||min_px<1||min_px>8) return -1;
    if (!(xmin<xmax)||!(ymin<ymax)||!isfinite(xmin)||!isfinite(xmax)||!isfinite(ymin)||!isfinite(ymax)) return -1;
    int r=parse_rel(expr?expr:""); if (r<0) return -1;
    g_w=width; g_h=height; g_root=r; g_min=min_px; g_xmin=xmin; g_xmax=xmax; g_ymin=ymin; g_ymax=ymax; g_out=out; g_evals=0;
    memset(out,0,(size_t)width*height); subdivide(0,width,0,height);
    int yes=0,maybe=0,none=0; for(int i=0;i<width*height;i++){ if (out[i]==2) yes++; else if (out[i]==1) maybe++; else none++; }
    if (stats){ stats->width=width; stats->height=height; stats->yes=yes; stats->maybe=maybe; stats->none=none; stats->evals=(int)g_evals; }
    return 0;
}
extern "C" int graphest_render(const char *expr,double xmin,double xmax,double ymin,double ymax,int width,int height,unsigned char *out,GraphestResult *stats){
    return graphest_render_ex(expr,xmin,xmax,ymin,ymax,width,height,1,out,stats);
}
