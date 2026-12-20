/* ce_graphest.cc - Graphest Studio app: advanced implicit/inequality 2D plotter.
 * Uses the trimmed C++ Graphest core; all rendering is local and offline.
 * p48: up to four semicolon-separated relations with distinct colours, plus
 * labelled x/y axes, outward ticks and numeric tick labels.
 * p49: reserve room above the y=214 softbar for tick labels and anchor the
 * x/y axis names to the actual zero axes instead of the viewport corners. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
extern "C" {
#include "ui_internal.h"
}
#include "graphest_core.h"

#define GP_W 126
#define GP_H 78
#define GP_PX 2
#define GP_LEFT 34
#define GP_TOP 34
#define GP_EXPR_MAX 84
#define GP_MAXTR 4

struct GpPreset { const char *expr; double xmin,xmax,ymin,ymax; };
static const GpPreset k_presets[] = {
    {"x^2+y^2=1", -3,3,-2,2},
    {"sin(x)=cos(y)", -3,3,-2,2},
    {"x^2+y^2<=1", -3,3,-2,2},
    {"abs(x)+abs(y)<2", -3,3,-2,2},
    {"y=sin(x) and y>x/2", -3,3,-2,2},
    {"y>=floor(x)", -3,3,-2,2},
    {"x*y<1", -3,3,-2,2},
    {"0<x<1 and abs(y)<0.5", -3,3,-2,2},
    {"y=sin(x); y=cos(x); y=x/3", -6,6,-2,2},
    {"x^2+y^2=4; y=x; y=-x", -3,3,-3,3},
};
#define GP_NPRESET ((int)(sizeof(k_presets)/sizeof(k_presets[0])))
static char s_expr[GP_EXPR_MAX+1] = "x^2+y^2=1";
static char s_edit[GP_EXPR_MAX+1];
static double s_xmin=-3.0, s_xmax=3.0, s_ymin=-2.0, s_ymax=2.0;
/* Per-trace truth maps: 0 none, 1 maybe, 2 yes. */
/* p49 keeps four truth maps (39,312 bytes).  They live in PSRAM, not .bss: the
 * internal-SRAM budget must stay free for the KhiCAS 32 KB task stack. */
static unsigned char (*s_cells)[GP_W*GP_H];
static GraphestResult s_stats[GP_MAXTR];
static int s_ntr=0;
static int s_preset=0;
static char s_err[64];
/* First trace keeps the familiar green/orange; additional traces are distinct. */
static const int k_yes_col[GP_MAXTR] = { C_GREEN, C_BLUE, C_RED, C_MUTED };
static const int k_maybe_col[GP_MAXTR] = { C_ORANGE, C_CYAN, C_YELLOW, C_RED };

static int gp_split(const char *src, char parts[][GP_EXPR_MAX+1], int maxn){
    int n=0; const char *p=src?src:"";
    while (*p && n<maxn){
        while (*p==';' || *p==' ' || *p=='\t') p++;
        if (!*p) break;
        char *q=parts[n]; int len=0;
        while (*p && *p!=';'){ if (len<GP_EXPR_MAX){ *q++=*p; len++; } p++; }
        *q=0; while (len>0 && (q[-1]==' ' || q[-1]=='\t')){ *--q=0; len--; }
        if (len) n++;
        if (*p==';') p++;
    }
    return n;
}
/* Validate every trace before changing the live plot. */
static int gp_validate(const char *src, char *err, unsigned int cap){
    char parts[GP_MAXTR+1][GP_EXPR_MAX+1]; int n=gp_split(src,parts,GP_MAXTR+1);
    if (n<1){ snprintf(err,cap,"empty expression"); return -1; }
    if (n>GP_MAXTR){ snprintf(err,cap,"at most %d traces;",GP_MAXTR); return -1; }
    for (int i=0;i<n;i++){
        char e[64]; if (graphest_check_parse(parts[i],e,sizeof(e))<0){
            if (i==0) snprintf(err,cap,"%.58s",e); else snprintf(err,cap,"trace %d: %.48s",i+1,e); return -1; }
    }
    if (err && cap) err[0]=0;
    return 0;
}

static void draw_header(const char *status){
    ui_fill_rect(0,20,UI_W,14,C_BG);
    ui_text(4,21,1,C_BLUE,C_BG,"Graphest");
    char shown[46];
    const char *src = status ? status : s_expr;
    int n=(int)strlen(src);
    if (n>42){ memcpy(shown,src,40); shown[40]='.'; shown[41]='.'; shown[42]=0; }
    else { strncpy(shown,src,42); shown[42]=0; }
    ui_text(64,21,1,status?C_RED:C_FG,C_BG,shown);
}

static double gp_nice_step(double range, int target){
    double raw=range/(target>0?target:1); double p=pow(10.0,floor(log10(raw)));
    double m=raw/p; double step=m<1.5?1.0:(m<3.0?2.0:(m<7.0?5.0:10.0)); return step*p;
}
static void gp_fmt(char *b, size_t n, double v){
    if (fabs(v)<1e-12) snprintf(b,n,"0"); else snprintf(b,n,"%.4g",v);
}

static void draw_plot(void){
    const int pw=GP_W*GP_PX, ph=GP_H*GP_PX;
    ce_screen_lock();
    ui_fill_rect(0,0,UI_W,UI_H,C_BG);
    draw_statusbar();
    draw_header(NULL);
    ui_fill_rect(GP_LEFT,GP_TOP,pw,ph,C_SURFACE);
    for(int iy=0; iy<GP_H; iy++){
        int run_start=-1, run_col=-1;
        for(int ix=0; ix<=GP_W; ix++){
            int col=-1;
            if(ix<GP_W){
                for(int tr=0; tr<s_ntr; tr++){
                    unsigned char st=s_cells[tr][iy*GP_W+ix];
                    if(st) col = (st==2)?k_yes_col[tr]:k_maybe_col[tr];
                }
            }
            if (col!=run_col || ix==GP_W){
                if (run_col>=0 && run_start>=0)
                    ui_fill_rect(GP_LEFT+run_start*GP_PX, GP_TOP+iy*GP_PX, (ix-run_start)*GP_PX, GP_PX, run_col);
                run_start=ix; run_col=col;
            }
        }
    }
    /* Plot rect is x=34..285, y=34..189.  Its bottom tick labels occupy
     * y=192..204, leaving y=205..213 clear above the Studio softbar (y=214). */
    const int plot_right=GP_LEFT+pw-1, plot_bottom=GP_TOP+ph-1;
    int ax=-1, ay=-1; /* actual zero-axis positions when visible */
    if (s_ymin<0.0 && s_ymax>0.0){
        ay=GP_TOP+(int)lround((s_ymax/(s_ymax-s_ymin))*ph);
        if (ay>=GP_TOP && ay<=plot_bottom) ui_line(GP_LEFT,ay,plot_right,ay,C_MUTED);
        else ay=-1;
    }
    if (s_xmin<0.0 && s_xmax>0.0){
        ax=GP_LEFT+(int)lround((-s_xmin/(s_xmax-s_xmin))*pw);
        if (ax>=GP_LEFT && ax<=plot_right) ui_line(ax,GP_TOP,ax,plot_bottom,C_MUTED);
        else ax=-1;
    }
    /* Frame, outward tick marks and readable numeric labels. */
    ui_line(GP_LEFT-1,GP_TOP,GP_LEFT+pw,GP_TOP,C_BORDER);
    ui_line(GP_LEFT-1,GP_TOP+ph,GP_LEFT+pw,GP_TOP+ph,C_BORDER);
    ui_line(GP_LEFT-1,GP_TOP,GP_LEFT-1,GP_TOP+ph,C_BORDER);
    ui_line(GP_LEFT+pw,GP_TOP,GP_LEFT+pw,GP_TOP+ph,C_BORDER);
    double dx=s_xmax-s_xmin, dy=s_ymax-s_ymin;
    double xs=gp_nice_step(dx,5), ys=gp_nice_step(dy,4);
    char lb[20];
    double v0=ceil(s_xmin/xs-1e-9)*xs;
    for (double v=v0; v<=s_xmax+1e-9*xs; v+=xs){
        int px=(int)lround((v-s_xmin)/dx*pw); if(px<0||px>pw) continue;
        ui_line(GP_LEFT+px,GP_TOP+ph,GP_LEFT+px,GP_TOP+ph+3,C_FG);
        gp_fmt(lb,sizeof(lb),v); int tw=ui_text_width(lb,1); int tx=GP_LEFT+px-tw/2;
        if(tx<0) tx=0;
        if(tx+tw>UI_W-1) tx=UI_W-1-tw;
        ui_text(tx,GP_TOP+ph+2,1,C_MUTED,C_BG,lb);
    }
    v0=ceil(s_ymin/ys-1e-9)*ys;
    for (double v=v0; v<=s_ymax+1e-9*ys; v+=ys){
        int py=(int)lround((s_ymax-v)/dy*ph); if(py<0||py>ph) continue;
        ui_line(GP_LEFT-3,GP_TOP+py,GP_LEFT,GP_TOP+py,C_FG);
        gp_fmt(lb,sizeof(lb),v); int tw=ui_text_width(lb,1); int tx=GP_LEFT-5-tw; if(tx<1)tx=1;
        int ty=GP_TOP+py-6;
        if(ty<GP_TOP+1)ty=GP_TOP+1; /* keep the top tick clear of the header */
        if(ty+13>GP_TOP+ph)ty=GP_TOP+ph-13;
        ui_text(tx,ty,1,C_MUTED,C_BG,lb);
    }
    /* Axis names follow the real axes: x sits near the right end of the
     * horizontal y=0 axis (above it, or below it if it is near the top);
     * y sits beside the top of the vertical x=0 axis.  Do not use the
     * viewport corners: the old top-right x was far from the x axis. */
    int xlx=plot_right-10, xly=plot_bottom-16;
    if (ay>=0){
        if (ay-15>=GP_TOP+1) xly=ay-15;
        else if (ay+3+13<=plot_bottom) xly=ay+3;
    }
    ui_text(xlx,xly,1,C_MUTED,C_SURFACE,"x");
    int ylx=GP_LEFT+4, yly=GP_TOP+2;
    if (ax>=0){
        if (ax+4+7<=plot_right-1) ylx=ax+4;
        else if (ax-4-7>=GP_LEFT+1) ylx=ax-4-7;
    }
    ui_text(ylx,yly,1,C_MUTED,C_SURFACE,"y");
    draw_softbar("Edit","Zoom +","Zoom -","Preset","Exit");
    ce_screen_unlock();
    ce_screen_flush();
}

static int render_current(void){
    char parts[GP_MAXTR+1][GP_EXPR_MAX+1]; int n=gp_split(s_expr,parts,GP_MAXTR+1);
    if (n<1 || n>GP_MAXTR){ snprintf(s_err,sizeof(s_err),"empty or too many traces"); return -1; }
    for (int i=0;i<n;i++){
        if (graphest_render(parts[i],s_xmin,s_xmax,s_ymin,s_ymax,GP_W,GP_H,s_cells[i],&s_stats[i])<0){
            graphest_check_parse(parts[i],s_err,sizeof(s_err));
            if (i>0) snprintf(s_err,sizeof(s_err),"trace %d error",i+1);
            if (i==0) { s_ntr=0; }
            return -1;
        }
    }
    s_ntr=n; s_err[0]=0; return 0;
}

static void edit_expr(void){
    strncpy(s_edit,s_expr,GP_EXPR_MAX); s_edit[GP_EXPR_MAX]=0;
    s_err[0]=0;
    for(;;){
        ce_screen_lock();
        ui_fill_rect(0,0,UI_W,UI_H,C_BG);
        draw_statusbar();
        ui_text(10,26,1,C_BLUE,C_BG,"Graphest expressions (; separates up to 4)");
        ui_fill_round_rect(10,48,300,64,6,C_SURFACE);
        ui_frame_round_rect(10,48,300,64,6,C_BLUE,2);
        char l1[43], l2[43];
        int n=(int)strlen(s_edit);
        int a=n>42?42:n; memcpy(l1,s_edit,a); l1[a]=0;
        int b=n>42?n-42:0; if (b>42) b=42; if (b>0) memcpy(l2,s_edit+42,b); l2[b]=0;
        ui_text(18,58,1,C_FG,C_SURFACE,l1);
        if (n>42) ui_text(18,78,1,C_FG,C_SURFACE,l2);
        int curline=n>42?1:0;
        const char *cur = curline?l2:l1;
        int cx=18+ui_text_width(cur,1); int cy=curline?78:58;
        if (((int)(xTaskGetTickCount()/pdMS_TO_TICKS(350)))&1) ui_fill_rect(cx,cy+1,2,11,C_BLUE);
        if (s_err[0]) ui_text(12,120,1,C_RED,C_BG,s_err);
        ui_text(12,142,1,C_MUTED,C_BG,"Enter: plot   DEL: backspace   AC: clear");
        ui_text(12,158,1,C_MUTED,C_BG,"Esc: cancel   ; : next trace (max 4)");
        ui_text(12,178,1,C_MUTED,C_BG,"Relations: = != < <= > >= and or not |x|");
        ui_text(12,194,1,C_MUTED,C_BG,"sin cos tan sqrt abs floor ceil min max pi");
        draw_softbar("Plot","","","","Cancel");
        ce_screen_unlock();
        ce_screen_flush();
        int k=ui_wait_key(120);
        if (k<0) continue;
        if (k==KEY_CTRL_EXIT) return;
        if (k==KEY_CTRL_EXE || k==KEY_CTRL_OK || k==KEY_CTRL_F1){
            char e[64]; if (gp_validate(s_edit,e,sizeof(e))<0){ snprintf(s_err,sizeof(s_err),"%.58s",e); continue; }
            char backup[GP_EXPR_MAX+1]; strcpy(backup,s_expr); strcpy(s_expr,s_edit);
            if (render_current()<0){ strcpy(s_expr,backup); render_current(); continue; }
            return;
        }
        if (k==KEY_CTRL_F5) return;
        if (k==KEY_CTRL_DEL){ if (n>0) s_edit[n-1]=0; s_err[0]=0; continue; }
        if (k==KEY_CTRL_AC){ s_edit[0]=0; s_err[0]=0; continue; }
        if (k>=32 && k<=126 && n<GP_EXPR_MAX){ s_edit[n]=(char)k; s_edit[n+1]=0; s_err[0]=0; }
    }
}

static void toast(const char *msg){
    ce_screen_lock();
    int w=ui_text_width(msg,1)+24; if (w>300) w=300;
    int x=(UI_W-w)/2;
    ui_fill_round_rect(x,112,w,26,6,C_FG);
    ui_text(x+12,119,1,C_BG,C_FG,msg);
    ce_screen_unlock(); ce_screen_flush();
    vTaskDelay(pdMS_TO_TICKS(900));
}

extern "C" void graphest_run(void){
    if (!s_cells) s_cells=(unsigned char (*)[GP_W*GP_H])heap_caps_calloc(GP_MAXTR,GP_W*GP_H,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if (!s_cells) return;
    if (render_current()<0 || s_ntr<1){ s_expr[0]=0; strcpy(s_expr,"x^2+y^2=1"); s_preset=0; s_xmin=-3; s_xmax=3; s_ymin=-2; s_ymax=2; render_current(); }
    for(;;){
        draw_plot();
        int k=ui_wait_key_clock(1000);
        if (k<0) continue;
        if (k==KEY_CTRL_F5 || k==KEY_CTRL_EXIT){ heap_caps_free(s_cells); s_cells=nullptr; return; }
        if (k==KEY_CTRL_F1){ edit_expr(); continue; }
        if (k==KEY_CTRL_F4){ s_preset=(s_preset+1)%GP_NPRESET; strcpy(s_expr,k_presets[s_preset].expr); s_xmin=k_presets[s_preset].xmin; s_xmax=k_presets[s_preset].xmax; s_ymin=k_presets[s_preset].ymin; s_ymax=k_presets[s_preset].ymax; render_current(); continue; }
        if (k==KEY_CHAR_STORE){ unsigned bytes=0; int r=ce_screen_export_png("/storage/graphest.png",&bytes); char m[48]; if (r>0) snprintf(m,sizeof(m),"Saved graphest.png (%u B)",bytes); else snprintf(m,sizeof(m),"PNG export failed (%d)",r); toast(m); continue; }
        double dx=s_xmax-s_xmin, dy=s_ymax-s_ymin;
        if (k==KEY_CTRL_F2 || k==KEY_CHAR_PLUS){ double cx=0.5*(s_xmin+s_xmax), cy=0.5*(s_ymin+s_ymax); s_xmin=cx-0.4*dx; s_xmax=cx+0.4*dx; s_ymin=cy-0.4*dy; s_ymax=cy+0.4*dy; }
        else if (k==KEY_CTRL_F3 || k==KEY_CHAR_MINUS){ double cx=0.5*(s_xmin+s_xmax), cy=0.5*(s_ymin+s_ymax); s_xmin=cx-0.625*dx; s_xmax=cx+0.625*dx; s_ymin=cy-0.625*dy; s_ymax=cy+0.625*dy; }
        else if (k==KEY_CTRL_LEFT){ s_xmin-=0.12*dx; s_xmax-=0.12*dx; }
        else if (k==KEY_CTRL_RIGHT){ s_xmin+=0.12*dx; s_xmax+=0.12*dx; }
        else if (k==KEY_CTRL_UP){ s_ymin+=0.12*dy; s_ymax+=0.12*dy; }
        else if (k==KEY_CTRL_DOWN){ s_ymin-=0.12*dy; s_ymax-=0.12*dy; }
        else continue;
        if (fabs(s_xmax-s_xmin)<1e-9 || fabs(s_ymax-s_ymin)<1e-9 || fabs(s_xmax)>1e12 || fabs(s_ymax)>1e12) continue;
        render_current();
    }
}
