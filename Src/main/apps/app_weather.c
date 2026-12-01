#include <stdio.h>
#include <math.h>
#include <string.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gfx.h"
#include "ui.h"
#include "wifi_app.h"
#include "weather.h"
#include "buttons.h"

#define GRAY      ILI9341_COLOR565(60, 60, 60)
#define LIGHTGRAY ILI9341_COLOR565(150, 150, 150)

typedef enum { S_OFFLINE, S_WEATHER } screen_t;

static screen_t s_screen;
static wifi_app_state_t s_drawn_state = -1;
static unsigned s_seen_seq;
static time_t s_clock_second = -1;
static int s_dots;
static int64_t s_dots_tick;

static int w(void) { return ili9341_width(); }
static int h(void) { return ili9341_height(); }

static void button(int x, int y, int bw, int bh, const char *label, uint16_t bg)
{
    gfx_fill_rect(x + 1, y + 1, bw - 2, bh - 2, bg);
    int len = (int)strlen(label);
    ili9341_write_string(x + (bw - len * 7) / 2, y + (bh - 10) / 2, label, Font_7x10, ILI9341_WHITE, bg);
}

/* ---------------------------------------------------------------- weather */

static void draw_cloud(int cx, int cy, uint16_t c)
{
    gfx_fill_circle(cx - 11, cy + 2, 9, c);
    gfx_fill_circle(cx + 1, cy - 6, 12, c);
    gfx_fill_circle(cx + 13, cy + 2, 9, c);
    gfx_fill_rect(cx - 11, cy + 2, 25, 9, c);
}

static void draw_sun(int cx, int cy, int r)
{
    static const int dir[8][2] = { {10,0}, {7,7}, {0,10}, {-7,7}, {-10,0}, {-7,-7}, {0,-10}, {7,-7} };
    gfx_fill_circle(cx, cy, r, ILI9341_YELLOW);
    for (int i = 0; i < 8; i++) {
        gfx_line(cx + dir[i][0] * (r + 4) / 10, cy + dir[i][1] * (r + 4) / 10,
                 cx + dir[i][0] * (r + 9) / 10, cy + dir[i][1] * (r + 9) / 10, ILI9341_YELLOW, 2);
    }
}

static const char *describe(int code)
{
    if (code == 0) return "Clear sky";
    if (code <= 2) return "Partly cloudy";
    if (code == 3) return "Overcast";
    if (code == 45 || code == 48) return "Fog";
    if (code >= 51 && code <= 57) return "Drizzle";
    if (code >= 61 && code <= 67) return "Rain";
    if (code >= 71 && code <= 77) return "Snow";
    if (code >= 80 && code <= 82) return "Rain showers";
    if (code >= 85 && code <= 86) return "Snow showers";
    if (code >= 95) return "Thunderstorm";
    return "Unknown";
}

static void draw_icon(int cx, int cy, int code)
{
    uint16_t cloud = ILI9341_COLOR565(200, 200, 210);
    if (code == 0) {
        draw_sun(cx, cy, 16);
    } else if (code <= 2) {
        draw_sun(cx - 10, cy - 8, 11);
        draw_cloud(cx + 6, cy + 6, cloud);
    } else if (code == 3 || code == 45 || code == 48) {
        draw_cloud(cx, cy, cloud);
    } else if (code >= 71 && code <= 77) {
        draw_cloud(cx, cy - 6, cloud);
        for (int i = -1; i <= 1; i++) gfx_fill_circle(cx + i * 12, cy + 18, 2, ILI9341_WHITE);
    } else if (code >= 95) {
        draw_cloud(cx, cy - 6, ILI9341_COLOR565(120, 120, 140));
        gfx_line(cx + 2, cy + 8, cx - 4, cy + 16, ILI9341_YELLOW, 2);
        gfx_line(cx - 4, cy + 16, cx + 4, cy + 16, ILI9341_YELLOW, 2);
        gfx_line(cx + 4, cy + 16, cx - 2, cy + 26, ILI9341_YELLOW, 2);
    } else {   // drizzle / rain / showers
        draw_cloud(cx, cy - 6, ILI9341_COLOR565(150, 150, 170));
        for (int i = -1; i <= 1; i++) {
            gfx_line(cx + i * 12 + 2, cy + 10, cx + i * 12 - 2, cy + 20, ILI9341_CYAN, 2);
        }
    }
}

static char s_clock_text[9], s_date_text[32];
static weather_t s_drawn;

static void draw_weather_clock(void)
{
    time_t now = time(NULL);
    s_clock_second = now;
    struct tm tm = {0};
    bool synced = wifi_app_time_synced();
    if (synced) localtime_r(&now, &tm);
    char text[32];
    if (synced) strftime(text, sizeof(text), "%H:%M:%S", &tm);
    else snprintf(text, sizeof(text), "--:--:--");
    int x = (w() - 176) / 2;
    // Only transfer digits that changed, with opaque background to erase old glyphs.
    for (int i=0; i<8; ++i) {
        if (text[i] == s_clock_text[i]) continue;
        char digit[] = {text[i], 0};
        gfx_text_scaled(x + i*22, 46, digit, Font_11x18, 2, ILI9341_WHITE, ILI9341_BLACK);
    }
    memcpy(s_clock_text, text, 9);
    static const char *days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    if (synced) snprintf(text, sizeof(text), "%s, %02d.%02d.%04d", days[tm.tm_wday],
                         tm.tm_mday, tm.tm_mon+1, tm.tm_year+1900);
    else snprintf(text, sizeof(text), "Waiting for time");
    if (strcmp(text,s_date_text)) {
        gfx_fill_rect(0,30,w(),10,ILI9341_BLACK);
        gfx_text_center(w()/2,30,text,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
        snprintf(s_date_text,sizeof(s_date_text),"%s",text);
    }
}

static void event_time(int x, int y, time_t stamp)
{
    char text[8] = "--:--";
    if (stamp) {
        struct tm tm;
        localtime_r(&stamp,&tm);
        strftime(text,sizeof(text),"%H:%M",&tm);
    }
    gfx_text_center(x,y,text,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
}

static void draw_moon(int cx, int cy, int r, const weather_t *d)
{
    if (!d->moon_valid) {
        gfx_circle(cx,cy,r,LIGHTGRAY);
        gfx_text_center(cx,cy-5,"?",Font_7x10,LIGHTGRAY,ILI9341_BLACK);
        return;
    }
    float phase = d->moon_phase;
    float terminator = cosf(phase * 2.0f * (float)M_PI);
    for (int y=-r; y<=r; ++y) {
        int half = (int)sqrtf((float)(r*r-y*y));
        gfx_fill_rect(cx-half,cy+y,2*half+1,1,GRAY);
        int cut = (int)(half*terminator);
        if (phase < 0.5f) gfx_fill_rect(cx+cut,cy+y,half-cut+1,1,ILI9341_COLOR565(190,220,240));
        else gfx_fill_rect(cx-half,cy+y,half-cut+1,1,ILI9341_COLOR565(190,220,240));
    }
}

static void draw_dashboard_data(const weather_t *d)
{
    int pw = w();
    gfx_fill_rect(0,90,w(),h()-26-90,ILI9341_BLACK);
    gfx_text_center(pw/2,92,d->valid ? describe(d->code) : "Waiting for weather",
                    Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
    char line[40];
    if (d->valid) draw_icon(36,132,d->code);
    if (d->valid) snprintf(line,sizeof(line),"%.1f",(double)d->temp_c);
    else snprintf(line,sizeof(line),"--.-");
    FontDef temp_font = Font_16x26;
    gfx_text_center(pw/2,110,line,temp_font,ILI9341_WHITE,ILI9341_BLACK);
    int degree_x = pw/2 + strlen(line)*temp_font.width/2 + 3;
    gfx_circle(degree_x,113,2,ILI9341_WHITE);
    if (d->valid) snprintf(line,sizeof(line),"%d %%",d->humidity);
    else snprintf(line,sizeof(line),"-- %%");
    gfx_text_center(pw/2,139,line,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
    if (d->valid) snprintf(line,sizeof(line),"%.0f hPa",(double)d->pressure_hpa);
    else snprintf(line,sizeof(line),"-- hPa");
    gfx_text_center(pw/2,153,line,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
    int compass_x = pw - 31, compass_y=127;
    gfx_circle(compass_x,compass_y,18,ILI9341_COLOR565(65,125,220));
    if (d->valid) {
        float a = d->wind_deg * (float)M_PI/180;
        int dx=(int)(12*sinf(a)), dy=(int)(-12*cosf(a));
        gfx_line(compass_x,compass_y,compass_x+dx,compass_y+dy,ILI9341_MAGENTA,3);
        gfx_fill_circle(compass_x+dx,compass_y+dy,3,ILI9341_MAGENTA);
        snprintf(line,sizeof(line),"%.1f m/s",(double)(d->wind_kmh/3.6f));
    } else snprintf(line,sizeof(line),"-- m/s");
    gfx_text_center(compass_x,151,line,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);

    gfx_fill_rect(8,170,w()-16,1,GRAY);
    for (int i=0; i<WEATHER_FORECAST_DAYS; ++i) {
        const weather_day_t *f=&d->forecast[i];
        int cx = (i*2+1)*w()/8, y = 178;
        char day_name[8]="---";
        if (f->valid) { struct tm tm; localtime_r(&f->date,&tm); strftime(day_name,sizeof(day_name),"%a",&tm); }
        gfx_text_center(cx,y,day_name,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
        if (f->valid) snprintf(line,sizeof(line),"%.0f~%.0f",(double)f->low_c,(double)f->high_c);
        else snprintf(line,sizeof(line),"--~--");
        gfx_text_center(cx,y+13,line,Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
        if (f->valid) {
            // Compact icons leave enough room for all four columns.
            if (f->code<=2) draw_sun(cx,y+38,6);
            else {
                draw_cloud(cx,y+38,LIGHTGRAY);
                if (f->code>=51) for(int j=-1;j<=1;j++)
                    gfx_line(cx+j*10,y+50,cx+j*10-2,y+54,ILI9341_CYAN,1);
            }
        }
    }
    int astro = 240;
    gfx_fill_rect(8,astro-4,pw-16,1,GRAY);
    gfx_text_center(pw/6,astro,"Sun",Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
    gfx_text_center(pw*5/6,astro,"Moon",Font_7x10,ILI9341_WHITE,ILI9341_BLACK);
    event_time(pw/6,astro+13,d->sunrise); event_time(pw/6,astro+26,d->sunset);
    event_time(pw*5/6,astro+13,d->moonrise); event_time(pw*5/6,astro+26,d->moonset);
    draw_moon(pw/2,astro+22,17,d);
    {
        static const char *phases[]={"New moon","Waxing crescent","First quarter","Waxing gibbous",
                                     "Full moon","Waning gibbous","Last quarter","Waning crescent"};
        const char *phase=d->moon_valid ? phases[((int)(d->moon_phase*8+0.5f))%8] : "Moon phase --";
        gfx_text_center(pw/2,283,phase,Font_7x10,LIGHTGRAY,ILI9341_BLACK);
    }
}

static void draw_weather_status(const weather_t *d)
{
    char line[40];
    if (d->fetching) snprintf(line,sizeof(line),"UPDATING...");
    else if (d->error) snprintf(line,sizeof(line),"LOAD FAILED - SELECT TO RETRY");
    else if (d->updated) {
        struct tm tm; localtime_r(&d->updated,&tm);
        snprintf(line,sizeof(line),"UPDATED %02d:%02d",tm.tm_hour,tm.tm_min);
    } else snprintf(line,sizeof(line),"SELECT TO REFRESH");
    button(0,h()-26,w(),26,line,GRAY);
}

static void draw_weather(bool full)
{
    weather_t d;
    weather_get(&d);
    s_seen_seq=d.seq;
    if (full) {
        ili9341_fill_screen(ILI9341_BLACK);
        ui_draw_back_button();
        gfx_text_center((w()+UI_BACK_W)/2,7,WEATHER_CITY,Font_7x10,LIGHTGRAY,ILI9341_BLACK);
        gfx_fill_rect(8,87,w()-16,1,GRAY);
        memset(s_clock_text,0,sizeof(s_clock_text));
        s_date_text[0]=0;
    }
    // A fetch-start/error notification changes only the footer, keeping the
    // clock and data visible instead of clearing and repainting the screen.
    bool changed = full || d.valid!=s_drawn.valid || d.temp_c!=s_drawn.temp_c ||
        d.humidity!=s_drawn.humidity || d.pressure_hpa!=s_drawn.pressure_hpa ||
        d.wind_kmh!=s_drawn.wind_kmh || d.wind_deg!=s_drawn.wind_deg || d.code!=s_drawn.code ||
        memcmp(d.forecast,s_drawn.forecast,sizeof(d.forecast)) ||
        d.sunrise!=s_drawn.sunrise || d.sunset!=s_drawn.sunset ||
        d.moonrise!=s_drawn.moonrise || d.moonset!=s_drawn.moonset ||
        d.moon_valid!=s_drawn.moon_valid || d.moon_phase!=s_drawn.moon_phase;
    if (changed) draw_dashboard_data(&d);
    draw_weather_clock();
    draw_weather_status(&d);
    s_drawn=d;
}

/* --------------------------------------------------------------- offline */

static void draw_offline(void)
{
    ili9341_fill_screen(ILI9341_BLACK);
    ui_draw_back_button();
    int cx = w() / 2;
    wifi_app_state_t st = wifi_app_state();
    s_drawn_state = st;
    if (st == WIFI_APP_CONNECTING) {
        gfx_text_center(cx, h() / 2 - 40, "Connecting to WiFi", Font_11x18, ILI9341_WHITE, ILI9341_BLACK);
        gfx_text_center(cx, h() / 2 - 10, wifi_app_ssid(), Font_11x18, ILI9341_YELLOW, ILI9341_BLACK);
    } else {
        gfx_text_center(cx, h() / 2 - 40, "No WiFi", Font_11x18, ILI9341_WHITE, ILI9341_BLACK);
        gfx_text_center(cx, h() / 2 - 8, "Open Wi-Fi > SETUP", Font_7x10, ILI9341_YELLOW, ILI9341_BLACK);
        gfx_text_center(cx, h() / 2 + 6, "to connect with your phone", Font_7x10, LIGHTGRAY, ILI9341_BLACK);
    }
    s_dots = 0;
}

static void connecting_dots(void)
{
    int64_t now = (int64_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    if (now - s_dots_tick <= 400) return;
    s_dots_tick = now;
    s_dots = (s_dots + 1) % 4;
    char buf[4] = "   ";
    for (int i = 0; i < s_dots; i++) buf[i] = '.';
    gfx_text_center(w() / 2, h() / 2 + 20, buf, Font_11x18, ILI9341_WHITE, ILI9341_BLACK);
}

/* ------------------------------------------------------------------- app */

static void weather_enter(void)
{
    if (wifi_app_state() == WIFI_APP_CONNECTED) {
        s_screen = S_WEATHER;
        draw_weather(true);
    } else {
        s_screen = S_OFFLINE;
        draw_offline();
    }
}

static void weather_update(void)
{
    wifi_app_state_t st = wifi_app_state();
    if (s_screen == S_OFFLINE) {
        if (st == WIFI_APP_CONNECTED) weather_enter();
        else if (st != s_drawn_state) draw_offline();
        else if (st == WIFI_APP_CONNECTING) connecting_dots();
        return;
    }
    if (st != WIFI_APP_CONNECTED) {      // connection lost
        weather_enter();
        return;
    }
    weather_t d;
    weather_get(&d);
    if (d.seq != s_seen_seq) draw_weather(false);
    else if (time(NULL) != s_clock_second) draw_weather_clock();
}

// SELECT (nothing focused on the top bar): fetch the forecast now.
static bool weather_key(uint32_t keys)
{
    if (!(keys & BUTTON_SELECT) || s_screen != S_WEATHER) return false;
    weather_refresh();
    return true;
}

const app_t app_weather = { "Weather", weather_enter, weather_update, weather_key, NULL, NULL };
