/* ce_table.cc - Studio interactive numeric data table with CSV save/load. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
extern "C" {
#include "ui_internal.h"
}

#define TR 5
#define TC 4
static double s_val[TR][TC] = {
    {1,2,3,4}, {2,4,6,8}, {3,6,9,12}, {4,8,12,16}, {5,10,15,20}
};
static int s_r=0, s_c=0, s_editing=0, s_elen=0;
static char s_edit[24];
static char s_msg[48];

static void table_stats(double *sum,double *mean,double *mn,double *mx,double *sd){
    double ss=0,vmin=1e300,vmax=-1e300; int n=TR*TC;
    for(int r=0;r<TR;r++) for(int c=0;c<TC;c++){ double v=s_val[r][c]; ss+=v; if(v<vmin)vmin=v; if(v>vmax)vmax=v; }
    double m=ss/n,var=0;
    for(int r=0;r<TR;r++) for(int c=0;c<TC;c++){ double d=s_val[r][c]-m; var+=d*d; }
    var/=n; if(var<0)var=0;
    *sum=ss; *mean=m; *mn=vmin; *mx=vmax; *sd=sqrt(var);
}

static void table_draw(void){
    ce_screen_lock();
    ui_fill_rect(0,0,UI_W,UI_H,C_BG);
    draw_statusbar();
    ui_fill_rect(0,20,UI_W,14,C_BG);
    ui_text(4,21,1,C_BLUE,C_BG,"Data");
    ui_text(42,21,1,C_FG,C_BG,"numeric table  arrows move  type number");
    for(int r=0;r<TR;r++) for(int c=0;c<TC;c++){
        int x=4+c*78, y=38+r*26, w=76, h=24;
        int sel=(r==s_r && c==s_c);
        if(sel) ui_fill_round_rect(x,y,w,h,4,C_BLUE);
        else { ui_fill_round_rect(x,y,w,h,4,C_SURFACE); ui_frame_round_rect(x,y,w,h,4,C_BORDER,1); }
        char b[24];
        if(sel && s_editing){ int n=s_elen; if(n>17)n=17; memcpy(b,s_edit,n); b[n]=0; if(((int)(xTaskGetTickCount()/pdMS_TO_TICKS(350)))&1){ b[n]='_'; b[n+1]=0; } }
        else snprintf(b,sizeof(b),"%.5g",s_val[r][c]);
        ui_text(x+6,y+6,1,sel?C_BG:C_FG,sel?C_BLUE:C_SURFACE,b);
    }
    double sum,mean,mn,mx,sd; table_stats(&sum,&mean,&mn,&mx,&sd);
    char l1[64],l2[64];
    snprintf(l1,sizeof(l1),"n=%d  sum=%.5g  mean=%.5g",TR*TC,sum,mean);
    snprintf(l2,sizeof(l2),"min=%.5g  max=%.5g  sd=%.5g",mn,mx,sd);
    ui_text(5,174,1,C_FG,C_BG,l1);
    ui_text(5,187,1,C_FG,C_BG,l2);
    if(s_msg[0]) ui_text(5,201,1,C_BLUE,C_BG,s_msg);
    else ui_text(5,201,1,C_MUTED,C_BG,"Enter commit  DEL backspace  F1 zero cell");
    draw_softbar("Zero","Save","Clear","Load","Exit");
    ce_screen_unlock();
    ce_screen_flush();
}

static void table_save(void){
    FILE *fp=fopen("/storage/table.csv","w");
    if(!fp){ snprintf(s_msg,sizeof(s_msg),"Cannot write /storage/table.csv"); return; }
    for(int r=0;r<TR;r++){ for(int c=0;c<TC;c++){ if(c) fputc(',',fp); fprintf(fp,"%.10g",s_val[r][c]); } fputc('\n',fp); }
    long sz=ftell(fp); fclose(fp);
    if(sz<0) sz=0;
    snprintf(s_msg,sizeof(s_msg),"Saved table.csv (%ld B)",sz);
}
static void table_load(void){
    FILE *fp=fopen("/storage/table.csv","r");
    if(!fp){ snprintf(s_msg,sizeof(s_msg),"No /storage/table.csv"); return; }
    char line[256]; int r=0,count=0;
    while(r<TR && fgets(line,sizeof(line),fp)){
        char *p=line; int c=0;
        while(c<TC && *p){
            char *end=0; double v=strtod(p,&end);
            if(end==p) break;
            if(isfinite(v)){ s_val[r][c]=v; count++; }
            c++; p=end; while(*p==' '||*p=='\t') p++; if(*p==',') p++;
        }
        r++;
    }
    fclose(fp);
    snprintf(s_msg,sizeof(s_msg),"Loaded %d values from table.csv",count);
}

static void table_commit(void){
    if(!s_editing) return;
    char *end=0; double v=strtod(s_edit,&end);
    if(end!=s_edit && isfinite(v)) s_val[s_r][s_c]=v;
    s_editing=0; s_elen=0; s_msg[0]=0;
}

extern "C" void table_run(void){
    s_msg[0]=0; s_editing=0;
    for(;;){
        table_draw();
        int k=ui_wait_key_clock(1000);
        if(k<0) continue;
        if(k==KEY_CTRL_F5 || k==KEY_CTRL_EXIT) return;
        if(k==KEY_CTRL_F1){ s_val[s_r][s_c]=0; s_editing=0; s_msg[0]=0; continue; }
        if(k==KEY_CTRL_F2 || k==KEY_CHAR_STORE){ table_save(); continue; }
        if(k==KEY_CTRL_F3){ for(int r=0;r<TR;r++) for(int c=0;c<TC;c++) s_val[r][c]=0; s_editing=0; snprintf(s_msg,sizeof(s_msg),"Table cleared"); continue; }
        if(k==KEY_CTRL_F4){ table_load(); continue; }
        if(k==KEY_CTRL_DEL){ if(s_editing){ if(s_elen>0) s_edit[--s_elen]=0; else s_editing=0; } else s_val[s_r][s_c]=0; continue; }
        if(k==KEY_CTRL_AC){ s_val[s_r][s_c]=0; s_editing=0; s_msg[0]=0; continue; }
        if(k==KEY_CTRL_EXE || k==KEY_CTRL_OK){ table_commit(); if(s_c<TC-1) s_c++; else { s_c=0; s_r=(s_r+1)%TR; } continue; }
        if(k==KEY_CTRL_LEFT || k==KEY_CTRL_RIGHT || k==KEY_CTRL_UP || k==KEY_CTRL_DOWN){
            table_commit(); s_msg[0]=0;
            if(k==KEY_CTRL_LEFT) s_c=(s_c+TC-1)%TC; else if(k==KEY_CTRL_RIGHT) s_c=(s_c+1)%TC;
            else if(k==KEY_CTRL_UP) s_r=(s_r+TR-1)%TR; else s_r=(s_r+1)%TR;
            continue;
        }
        if(k>=32 && k<=126){
            char ch=(char)k;
            int ok=(ch>='0'&&ch<='9')||ch=='.'||ch=='-'||ch=='+'||ch=='e'||ch=='E';
            if(ok){ if(!s_editing){ s_editing=1; s_elen=0; s_edit[0]=0; } if(s_elen<18){ s_edit[s_elen++]=ch; s_edit[s_elen]=0; } s_msg[0]=0; }
        }
    }
}
