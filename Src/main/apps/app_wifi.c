// Wi-Fi: connection status and saved networks. Choosing a network and typing the
// password is done on the phone: SETUP turns on the portal and shows its QR codes.
#include <stdio.h>
#include <string.h>
#include "esp_timer.h"
#include "gfx.h"
#include "ui.h"
#include "wifi_app.h"
#include "web_portal.h"

#define BG     ILI9341_COLOR565(12, 18, 28)
#define CARD   ILI9341_COLOR565(24, 36, 54)
#define ACCENT ILI9341_COLOR565(80, 200, 255)
#define DIM    ILI9341_COLOR565(120, 130, 146)
#define OK     ILI9341_COLOR565(90, 220, 120)
#define BAD    ILI9341_COLOR565(255, 100, 90)

static bool s_guide, s_start_failed;
static char s_sig[96];                 // what is on screen, to redraw only on change
static int64_t s_checked;

static void line(int x, int y, const char *s, FontDef f, uint16_t fg, uint16_t bg)
{
    char buf[40];
    snprintf(buf, sizeof(buf), "%.*s", (ili9341_width() - x - 6) / f.width, s);
    ili9341_write_string(x, y, buf, f, fg, bg);
}

// Snapshot of everything the status page shows.
static void signature(char *out, size_t cap)
{
    wifi_app_link_t link = {0};
    wifi_app_state_t st = wifi_app_state();
    if (st == WIFI_APP_CONNECTED) wifi_app_link_info(&link);
    unsigned seq = 0;
    wifi_app_last_error(NULL, 0, &seq);
    snprintf(out, cap, "%d|%s|%s|%d|%d|%u", st, wifi_app_ssid(), link.ip, link.rssi / 4,
             wifi_app_saved_count(), seq);
}

static void draw_status(void)
{
    int w = ili9341_width(), y = UI_TOP_BAR_H + 10;
    gfx_fill_rect(0, UI_TOP_BAR_H, w, ili9341_height() - UI_TOP_BAR_H, BG);

    // Current network card
    gfx_fill_rect(8, y, w - 16, 86, CARD);
    wifi_app_state_t st = wifi_app_state();
    wifi_app_link_t link;
    char buf[48], err_ssid[33] = "";
    wifi_app_error_t err = wifi_app_last_error(err_ssid, sizeof(err_ssid), NULL);
    if (st == WIFI_APP_CONNECTED && wifi_app_link_info(&link)) {
        line(16, y + 8, "Connected", Font_7x10, OK, CARD);
        line(16, y + 24, link.ssid, Font_11x18, ILI9341_WHITE, CARD);
        snprintf(buf, sizeof(buf), "IP %s", link.ip);
        line(16, y + 50, buf, Font_7x10, DIM, CARD);
        snprintf(buf, sizeof(buf), "Signal %d dBm  Ch %d", link.rssi, link.channel);
        line(16, y + 66, buf, Font_7x10, DIM, CARD);
    } else if (st == WIFI_APP_CONNECTING) {
        line(16, y + 8, "Connecting...", Font_7x10, ACCENT, CARD);
        line(16, y + 24, wifi_app_ssid(), Font_11x18, ILI9341_WHITE, CARD);
    } else {
        line(16, y + 8, "Not connected", Font_7x10, BAD, CARD);
        const char *why = err == WIFI_APP_ERR_WRONG_PASSWORD ? "Incorrect password"
                        : err == WIFI_APP_ERR_NOT_FOUND ? "Network not found"
                        : err == WIFI_APP_ERR_OTHER ? "Could not connect" : NULL;
        if (why) {
            line(16, y + 24, err_ssid, Font_11x18, ILI9341_WHITE, CARD);
            line(16, y + 50, why, Font_7x10, BAD, CARD);
        }
        line(16, y + 66, "Retrying saved networks", Font_7x10, DIM, CARD);
    }

    // Saved networks
    y += 100;
    line(10, y, "SAVED NETWORKS", Font_7x10, DIM, BG);
    y += 16;
    int n = wifi_app_saved_count();
    if (!n) line(10, y, "None", Font_7x10, ILI9341_WHITE, BG);
    for (int i = 0; i < n; i++, y += 22) {
        char ssid[33];
        if (!wifi_app_saved_ssid(i, ssid, sizeof(ssid))) continue;
        bool cur = st == WIFI_APP_CONNECTED && !strcmp(ssid, wifi_app_ssid());
        line(10, y, cur ? ">" : "-", Font_11x18, cur ? OK : DIM, BG);
        line(26, y, ssid, Font_11x18, ILI9341_WHITE, BG);
    }

    int hy = ili9341_height() - 44;
    gfx_text_center(w / 2, hy, "Add or change network:", Font_7x10, DIM, BG);
    gfx_text_center(w / 2, hy + 14, "select SETUP, use your phone", Font_7x10, ACCENT, BG);
    if (s_start_failed) gfx_text_center(w / 2, hy + 28, "Phone Wi-Fi failed. Retry.", Font_7x10, BAD, BG);
}

static void render(void)
{
    ili9341_fill_rectangle(0, 0, ili9341_width(), UI_TOP_BAR_H, BG);
    ui_draw_back_button();
    ui_draw_action_button();
    if (s_guide) portal_ui_draw(UI_TOP_BAR_H, PORTAL_URL_WIFI, "3. Pick network, enter password");
    else draw_status();
    signature(s_sig, sizeof(s_sig));
}

static void enter(void)
{
    s_guide = false;
    render();
}

static void update(void)
{
    int64_t now = esp_timer_get_time();
    if (s_guide || now - s_checked < 500000) return;
    s_checked = now;
    char sig[sizeof(s_sig)];
    signature(sig, sizeof(sig));
    if (strcmp(sig, s_sig)) { draw_status(); strcpy(s_sig, sig); }
}

static const char *action(void) { return s_guide ? "STATUS" : "SETUP"; }

static void activate(void)
{
    if (s_guide) s_guide = false;
    else s_guide = !(s_start_failed = web_portal_start() != ESP_OK);
    render();
}

const app_t app_wifi = { "Wi-Fi", enter, update, NULL, action, activate };
