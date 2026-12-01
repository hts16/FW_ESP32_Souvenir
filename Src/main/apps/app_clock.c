#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "esp_timer.h"
#include "wifi_app.h"
#include "gfx.h"
#include "ui.h"

// Compact static face, 4 bits/pixel (25 KB maximum), not an RGB framebuffer.
// Dynamic hands are composited into DMA buffers. Repainting dirty bands from
// the face cache restores numbers/ticks exactly, including overlapping hands.
#define MAX_DIAL 224
#define BAND 16
static uint8_t face[MAX_DIAL * MAX_DIAL / 2];
static const uint16_t colors[] = {
    ILI9341_BLACK, ILI9341_COLOR565(9,18,32), ILI9341_COLOR565(20,36,56),
    ILI9341_COLOR565(43,72,101), ILI9341_COLOR565(65,218,235),
    ILI9341_COLOR565(245,188,74), ILI9341_COLOR565(222,237,249),
    ILI9341_COLOR565(103,132,156), ILI9341_COLOR565(252,91,115),
};
enum { BLACK, NAVY, RIM, BLUE, CYAN, GOLD, WHITE, MUTED, CORAL };
typedef struct { int x,y; } point_t;
typedef struct { point_t p[4]; uint16_t color; int x0,y0,x1,y1; } hand_t;
static hand_t hands[3];
static int size, radius, left, top;
static int last_second = -1;
static bool have_hands, was_synced;
static char old_digital[9], old_date[32];
static int dirty_lo[MAX_DIAL], dirty_hi[MAX_DIAL];

static void face_pixel(int x,int y,unsigned color)
{
    if(x<0 || y<0 || x>=size || y>=size)return;
    int p=y*size+x;
    unsigned shift=(p&1)*4;
    face[p/2]=(face[p/2]&~(15u<<shift))|(color<<shift);
}
static void face_line(int x0,int y0,int x1,int y1,int width,unsigned color)
{
    int dx=abs(x1-x0),dy=abs(y1-y0),n=dx>dy?dx:dy;
    for(int i=0;i<=n;i++) {
        int x=n?x0+(x1-x0)*i/n:x0,y=n?y0+(y1-y0)*i/n:y0;
        for(int yy=0;yy<width;yy++)for(int xx=0;xx<width;xx++)
            face_pixel(x+xx-width/2,y+yy-width/2,color);
    }
}
static point_t polar(float turns,float length)
{
    float a=turns*2.0f*(float)M_PI-(float)M_PI/2;
    return (point_t){radius+(int)lroundf(length*cosf(a)),radius+(int)lroundf(length*sinf(a))};
}
static void face_text(int cx,int y,const char *s,FontDef f,unsigned color)
{
    int x=cx-(int)strlen(s)*f.width/2;
    for(;*s;s++,x+=f.width)for(int row=0;row<f.height;row++) {
        uint16_t bits=f.data[(*s-32)*f.height+row];
        for(int col=0;col<f.width;col++)if(bits&(0x8000>>col))face_pixel(x+col,y+row,color);
    }
}
static void make_face(void)
{
    memset(face,0,sizeof(face));
    for(int y=0;y<size;y++)for(int x=0;x<size;x++) {
        int dx=x-radius,dy=y-radius,d=dx*dx+dy*dy;
        unsigned c=BLACK;
        if(d<(radius-1)*(radius-1))c=BLUE;
        if(d<(radius-3)*(radius-3))c=RIM;
        if(d<(radius-7)*(radius-7))c=NAVY;
        face_pixel(x,y,c);
    }
    for(int i=0;i<60;i++) {
        bool hour=i%5==0;
        point_t a=polar(i/60.0f,radius-(hour?20:13));
        point_t b=polar(i/60.0f,radius-10);
        face_line(a.x,a.y,b.x,b.y,hour?3:1,hour?(i%15==0?CYAN:GOLD):MUTED);
    }
    for(int i=1;i<=12;i++) {
        point_t p=polar(i/12.0f,radius-34);
        char number[4];snprintf(number,sizeof(number),"%d",i);
        face_text(p.x,p.y-9,number,Font_11x18,i%3==0?CYAN:WHITE);
    }
    face_text(radius,radius+radius/3,"ESP32",Font_7x10,MUTED);
}
static hand_t make_hand(float turns,float length,int width,uint16_t color)
{
    float a=turns*2.0f*(float)M_PI-(float)M_PI/2;
    float dx=cosf(a),dy=sinf(a);
    hand_t h={.color=color};
    h.p[0]=polar(turns,length);
    h.p[1]=(point_t){radius+(int)lroundf(-dy*width),radius+(int)lroundf(dx*width)};
    h.p[2]=polar(turns,-radius*0.13f);
    h.p[3]=(point_t){radius+(int)lroundf(dy*width),radius+(int)lroundf(-dx*width)};
    h.x0=h.y0=size;h.x1=h.y1=0;
    for(int i=0;i<4;i++) {
        if(h.p[i].x<h.x0)h.x0=h.p[i].x;
        if(h.p[i].x>h.x1)h.x1=h.p[i].x;
        if(h.p[i].y<h.y0)h.y0=h.p[i].y;
        if(h.p[i].y>h.y1)h.y1=h.p[i].y;
    }
    return h;
}
static bool inside(const hand_t *h,int x,int y)
{
    if(x<h->x0 || x>h->x1 || y<h->y0 || y>h->y1)return false;
    bool positive=false,negative=false;
    for(int i=0;i<4;i++) {
        point_t a=h->p[i],b=h->p[(i+1)%4];
        int cross=(b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);
        positive|=cross>0;negative|=cross<0;
    }
    return !(positive&&negative);
}
typedef struct { int x,y,width; } source_t;
static void clock_pixels(uint16_t *dst,size_t offset,size_t count,void *ctx)
{
    const source_t *s=ctx;
    for(size_t i=0;i<count;i++) {
        int x=s->x+(offset+i)%s->width,y=s->y+(offset+i)/s->width;
        int p=y*size+x;
        uint16_t color=colors[(face[p/2]>>((p&1)*4))&15];
        if(have_hands) {
            for(int k=0;k<3;k++)if(inside(&hands[k],x,y))color=hands[k].color;
            int d=(x-radius)*(x-radius)+(y-radius)*(y-radius);
            if(d<=36)color=colors[GOLD];
            if(d<=9)color=colors[WHITE];
        }
        dst[i]=color;
    }
}
static void draw_region(int x,int y,int width,int height)
{
    source_t src={x,y,width};
    ili9341_draw_generated(left+x,top+y,width,height,clock_pixels,&src);
}
static void mark_hand(const hand_t *h)
{
    for(int y=h->y0;y<=h->y1;y++) {
        if(y<0 || y>=size)continue;
        if(h->x0<dirty_lo[y])dirty_lo[y]=h->x0;
        if(h->x1>dirty_hi[y])dirty_hi[y]=h->x1;
    }
}
static void clock_enter(void)
{
    size=224;radius=size/2;
    left=(ili9341_width()-size)/2;
    top=40;
    ili9341_fill_screen(ILI9341_BLACK);
    have_hands=false;last_second=-1;
    old_digital[0]=old_date[0]=0;
    make_face();
    draw_region(0,0,size,size);
}
static void clock_update(void)
{
    bool synced=wifi_app_time_synced();
    struct tm tm={0};
    int hh,mm,ss;
    if(synced) {
        time_t now=time(NULL);localtime_r(&now,&tm);
        hh=tm.tm_hour;mm=tm.tm_min;ss=tm.tm_sec;
    } else {
        // Explicitly labelled preview until SNTP supplies the real date/time.
        int bh,bm,bs;sscanf(__TIME__,"%d:%d:%d",&bh,&bm,&bs);
        int total=(bh*3600+bm*60+bs+esp_timer_get_time()/1000000)%86400;
        hh=total/3600;mm=total/60%60;ss=total%60;
    }
    int second=hh*3600+mm*60+ss;
    char date[32];
    if(synced)strftime(date,sizeof(date),"%a %d %b %Y",&tm);
    else snprintf(date,sizeof(date),"TIME NOT SYNCED");
    if(second==last_second && synced==was_synced && !strcmp(date,old_date))return;
    bool first=!have_hands;
    for(int y=0;y<size;y++){dirty_lo[y]=size;dirty_hi[y]=-1;}
    if(have_hands)for(int i=0;i<3;i++)mark_hand(&hands[i]);
    hands[0]=make_hand(((hh%12)+mm/60.0f+ss/3600.0f)/12,radius*0.48f,5,colors[GOLD]);
    hands[1]=make_hand((mm+ss/60.0f)/60,radius*0.69f,3,colors[CYAN]);
    hands[2]=make_hand(ss/60.0f,radius*0.85f,1,colors[CORAL]);
    have_hands=true;
    for(int i=0;i<3;i++)mark_hand(&hands[i]);
    // Always include the hub, even when all hands are aligned vertically.
    for(int y=radius-6;y<=radius+6;y++) {
        if(dirty_lo[y]>radius-6)dirty_lo[y]=radius-6;
        if(dirty_hi[y]<radius+6)dirty_hi[y]=radius+6;
    }
    for(int y=0;y<size;y+=BAND) {
        int rows=size-y<BAND?size-y:BAND,lo=size,hi=-1;
        for(int j=y;j<y+rows;j++){if(dirty_lo[j]<lo)lo=dirty_lo[j];if(dirty_hi[j]>hi)hi=dirty_hi[j];}
        if(lo<0)lo=0;
        if(hi>=size)hi=size-1;
        if(hi>=lo)draw_region(lo,y,hi-lo+1,rows);
    }
    if(strcmp(date,old_date)) {
        gfx_fill_rect(UI_BACK_W,0,ili9341_width()-UI_BACK_W,24,ILI9341_BLACK);
        gfx_text_center((ili9341_width()+UI_BACK_W)/2,7,date,Font_7x10,
                        synced?colors[CYAN]:colors[GOLD],ILI9341_BLACK);
        snprintf(old_date,sizeof(old_date),"%s",date);
    }
    char text[9];snprintf(text,sizeof(text),"%02d:%02d:%02d",hh,mm,ss);
    FontDef font=Font_16x26;
    int x=(ili9341_width()-8*font.width)/2;
    int y=279;
    for(int i=0;i<8;i++)if(first || text[i]!=old_digital[i]) {
        char digit[]={text[i],0};
        gfx_text_scaled(x+i*font.width,y,digit,font,1,i<2?colors[GOLD]:(i<5?colors[CYAN]:colors[CORAL]),ILI9341_BLACK);
    }
    if(first || was_synced!=synced) {
        int cx=ili9341_width()/2,sy=308;
        gfx_fill_rect(0,sy,ili9341_width(),10,ILI9341_BLACK);
        gfx_text_center(cx,sy,synced?"NETWORK SYNCED":"PREVIEW TIME",Font_7x10,colors[MUTED],ILI9341_BLACK);
    }
    memcpy(old_digital,text,sizeof(old_digital));
    last_second=second;was_synced=synced;
}
const app_t app_clock={"Clock",clock_enter,clock_update,NULL,NULL,NULL};
