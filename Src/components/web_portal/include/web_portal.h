/**
 * web_portal.h - Wi-Fi riêng của board (AP) + trang web cho điện thoại:
 *   http://192.168.4.1/      gửi ảnh cho ứng dụng Images
 *   http://192.168.4.1/wifi  chọn mạng Wi-Fi, nhập mật khẩu, quên mạng
 * Bật khi người dùng chọn UPDATE (Images) hoặc SETUP (Wi-Fi), chạy đến khi khởi động lại.
 */
#pragma once
#include <stdbool.h>
#include "esp_err.h"

#define PORTAL_SSID       "SOUVENIR"
#define PORTAL_PASS       "12345678"
#define PORTAL_HOST       "192.168.4.1"            /* địa chỉ mặc định của AP ESP-IDF */
#define PORTAL_URL_IMAGES "http://" PORTAL_HOST "/"
#define PORTAL_URL_WIFI   "http://" PORTAL_HOST "/wifi"
/* Mã QR để điện thoại tự kết nối Wi-Fi của board */
#define PORTAL_QR_JOIN    "WIFI:T:WPA;S:" PORTAL_SSID ";P:" PORTAL_PASS ";;"

esp_err_t web_portal_start(void);
bool      web_portal_started(void);
/* -2: lần gửi ảnh gần nhất lỗi, -1: chưa gửi, 0..99: đang nhận, 100: đã lưu */
int       web_portal_image_progress(void);
/* Vị trí ảnh (0..IMAGE_COUNT-1) mà lần gửi tới sẽ ghi vào; -1 = không nhận ảnh.
 * Đặt khi người dùng chọn Replace trên board; tự về -1 sau khi lưu xong. */
void      web_portal_set_target(int index);
int       web_portal_target(void);
