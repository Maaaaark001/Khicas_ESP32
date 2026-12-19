/* ce_graphest.cc - Graphest Studio app: advanced implicit/inequality 2D plotter.
 * Uses the trimmed C++ Graphest core; all rendering is local and offline. */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
extern "C" {
#include "ui_internal.h"
}
#include "graphest_core.h"

#define GP_W 160
#define GP_H 90
#define GP_PX 2
#define GP_TOP 34
#define GP_EXPR_MAX 84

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
};
#define GP_NPRESET ((int)(sizeof(k_presets)/sizeof(k_presets[0])))
static char s_expr[GP_EXPR_MAX+1] = "x^2+y^2=1";
static char s_edit[GP_EXPR_MAX+1];
static double s_xmin=-3.0, s_xmax=3.0, s_ymin=-2.0, s_ymax=2.0;
static unsigned char s_cells[GP_W*GP_H];
static GraphestResult s_stats;
static int s_preset=0;
static char s_err[64];

static void draw_header(const char *status){
    ui_fill_rect(0,20,UI_W,14,C_BG);
    ui_text(4,21,1,C_BLUE,C_BG,"Graphest");
    char shown[46];
    const char *src = status ? status : s_expr;
    int n=(int)strlen(src);
    if (n>42){ memcpy(shown,src,40); shown[40]='.'; shown[41]='.'; shown[42]=0; }
    else { strncpy(shown,src,45); shown[45]=0; }
    ui_text(64,21,1,status?C_RED:C_FG,C_BG,shown);
}

static void draw_plot(void){
    ce_screen_lock();
    ui_fill_rect(0,0,UI_W,UI_H,C_BG);
    draw_statusbar();
    draw_header(NULL);
    ui_fill_rect(0,GP_TOP,UI_W,GP_H*GP_PX,C_SURFACE);
    for(int iy=0; iy<GP_H; iy++){
        int run_start=-1, run_state=0;
        for(int ix=0; ix<=GP_W; ix++){
            int st = (ix<GP_W)?s_cells[iy*GP_W+ix]:0;
            if (st!=run_state || ix==GP_W){
                if (run_state && run_start>=0){
                    int col = (run_state==2)?C_GREEN:C_ORANGE;
                    ui_fill_rect(run_start*GP_PX, GP_TOP+iy*GP_PX, (ix-run_start)*GP_PX, GP_PX, col);
                }
                run_start=ix; run_state=st;
            }
        }
    }
    if (s_ymin<0.0 && s_ymax>0.0){
        int ay=(int)((s_ymax/(s_ymax-s_ymin))*GP_H*GP_PX)+GP_TOP;
        if (ay>=GP_TOP && ay<GP_TOP+GP_H*GP_PX) ui_line(0,ay,UI_W-1,ay,C_MUTED);
    }
    if (s_xmin<0.0 && s_xmax>0.0){
        int ax=(int)((-s_xmin/(s_xmax-s_xmin))*UI_W);
        if (ax>=0 && ax<UI_W) ui_line(ax,GP_TOP,ax,GP_TOP+GP_H*GP_PX-1,C_MUTED);
    }
    draw_softbar("Edit","Zoom +","Zoom -","Preset","Exit");
    ce_screen_unlock();
    ce_screen_flush();
}

static int render_current(void){
    if (graphest_render(s_expr,s_xmin,s_xmax,s_ymin,s_ymax,GP_W,GP_H,s_cells,&s_stats)<0){
        graphest_check_parse(s_expr,s_err,sizeof(s_err));
        return -1;
    }
    s_err[0]=0; return 0;
}

static void edit_expr(void){
    strncpy(s_edit,s_expr,GP_EXPR_MAX); s_edit[GP_EXPR_MAX]=0;
    s_err[0]=0;
    for(;;){
        ce_screen_lock();
        ui_fill_rect(0,0,UI_W,UI_H,C_BG);
        draw_statusbar();
        ui_text(10,26,1,C_BLUE,C_BG,"Graphest expression");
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
        ui_text(12,158,1,C_MUTED,C_BG,"Esc: cancel");
        ui_text(12,178,1,C_MUTED,C_BG,"Implicit/inequality: = < <= > >= and or not");
        ui_text(12,194,1,C_MUTED,C_BG,"sin cos tan sqrt abs floor ceil min max pi");
        draw_softbar("Plot","","","","Cancel");
        ce_screen_unlock();
        ce_screen_flush();
        int k=ui_wait_key(120);
        if (k<0) continue;
        if (k==KEY_CTRL_EXIT) return;
        if (k==KEY_CTRL_EXE || k==KEY_CTRL_OK){
            char e[64]; if (graphest_check_parse(s_edit,e,sizeof(e))<0){ snprintf(s_err,sizeof(s_err),"%.58s",e); continue; }
            strcpy(s_expr,s_edit);
            if (render_current()<0) continue;
            return;
        }
        if (k==KEY_CTRL_DEL){ if (n>0) s_edit[n-1]=0; s_err[0]=0; continue; }
        if (k==KEY_CTRL_AC){ s_edit[0]=0; s_err[0]=0; continue; }
        if (k==KEY_CTRL_F1 || k==KEY_CTRL_F5) { /* soft keys: F1 plot, F5 cancel */
            if (k==KEY_CTRL_F5) return;
            char e[64]; if (graphest_check_parse(s_edit,e,sizeof(e))<0){ snprintf(s_err,sizeof(s_err),"%.58s",e); continue; }
            strcpy(s_expr,s_edit); if (render_current()<0) continue; return;
        }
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
    if (render_current()<0){ s_expr[0]=0; strcpy(s_expr,"x^2+y^2=1"); s_preset=0; s_xmin=-3; s_xmax=3; s_ymin=-2; s_ymax=2; render_current(); }
    for(;;){
        draw_plot();
        int k=ui_wait_key_clock(1000);
        if (k<0) continue;
        if (k==KEY_CTRL_F5 || k==KEY_CTRL_EXIT) return;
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
