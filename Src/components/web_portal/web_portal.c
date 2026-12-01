/**
 * web_portal.c - HTTP server trên AP của board: trang gửi ảnh và trang cài Wi-Fi.
 * Mọi POST phải có header X-Portal: 1 (không bật CORS) để trang lạ không gửi hộ được.
 */
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include "web_portal.h"
#include "image_store.h"
#include "wifi_app.h"
#include "cJSON.h"
#include "esp_http_server.h"
#include "esp_timer.h"

extern const char images_html[] asm("_binary_index_html_start");
extern const char images_end[]  asm("_binary_index_html_end");
extern const char wifi_html[]   asm("_binary_wifi_html_start");
extern const char wifi_end[]    asm("_binary_wifi_html_end");

static httpd_handle_t s_server;
static atomic_int     s_progress = -1;
static atomic_int     s_target = -1;
static uint8_t        s_buf[1024];              /* handler chạy tuần tự, để ngoài stack task */

/* ------------------------------------------------------------- tiện ích */

static esp_err_t send_json(httpd_req_t *req, cJSON *root);

static bool trusted(httpd_req_t *req)
{
    char v[4];
    return httpd_req_get_hdr_value_str(req, "X-Portal", v, sizeof(v)) == ESP_OK && !strcmp(v, "1");
}

static esp_err_t send_page(httpd_req_t *req, const char *start, const char *end)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, start, end - start - 1);
}

static esp_err_t fail(httpd_req_t *req, const char *status, const char *msg)
{
    httpd_resp_set_status(req, status);
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_send(req, msg, HTTPD_RESP_USE_STRLEN);
    return ESP_FAIL;                             /* đóng socket, không đọc tiếp body */
}

static bool receive(httpd_req_t *req, uint8_t *dst, size_t n, int64_t deadline)
{
    while (n) {
        if (esp_timer_get_time() >= deadline) return false;
        int got = httpd_req_recv(req, (char *)dst, n);
        if (got <= 0) return false;
        dst += got;
        n -= got;
    }
    return true;
}

static uint32_t le32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ----------------------------------------------------------------- ảnh */

static esp_err_t images_get(httpd_req_t *req) { return send_page(req, images_html, images_end); }

static esp_err_t upload_fail(httpd_req_t *req, const char *status, const char *msg)
{
    image_store_abort();
    atomic_store(&s_progress, -2);
    return fail(req, status, msg);
}

/* Giải mã %XX (encodeURIComponent) vào dst, cắt theo ký tự UTF-8 trọn vẹn */
static void url_decode(const char *src, char *dst, size_t cap)
{
    size_t n = 0;
    while (*src && n + 1 < cap) {
        unsigned c = (unsigned char)*src++;
        if (c == '%' && src[0] && src[1]) {
            char hex[3] = { src[0], src[1], 0 };
            c = (unsigned)strtoul(hex, NULL, 16);
            src += 2;
        }
        if (c >= 0x20) dst[n++] = (char)c;               /* bỏ ký tự điều khiển */
    }
    while (n && ((unsigned char)dst[n - 1] & 0xC0) == 0x80) n--;   /* không để dở ký tự nhiều byte */
    if (n && ((unsigned char)dst[n - 1] & 0xC0) == 0xC0) n--;
    dst[n] = 0;
}

/* Body: "IMG1", w, h (u16 LE), độ dài pixel (u32 LE), CRC32 (u32 LE), pixel RGB565 LE.
 * Header X-Image-Name: tên ảnh (encodeURIComponent). Ghi vào vị trí board đang chờ. */
static esp_err_t upload_post(httpd_req_t *req)
{
    if (!trusted(req)) return upload_fail(req, "403 Forbidden", "Open the upload page on this board.");
    int index = atomic_load(&s_target);
    if (index < 0)
        return upload_fail(req, "409 Conflict", "On the board: Images > UPDATE > pick a slot > Replace.");
    char raw[3 * IMAGE_NAME_MAX], name[IMAGE_NAME_MAX];
    if (httpd_req_get_hdr_value_str(req, "X-Image-Name", raw, sizeof(raw)) != ESP_OK) raw[0] = 0;
    url_decode(raw, name, sizeof(name));
    if (!name[0]) return upload_fail(req, "400 Bad Request", "Enter a name for the image.");
    if (req->content_len < 18 || req->content_len > 16 + IMAGE_MAX_PIXELS * 2)
        return upload_fail(req, "400 Bad Request", "Invalid image size.");
    int64_t deadline = esp_timer_get_time() + 60000000;
    uint8_t hdr[16];
    if (!receive(req, hdr, sizeof(hdr), deadline))
        return upload_fail(req, "408 Request Timeout", "Upload interrupted. Send again.");
    uint32_t w = hdr[4] | (uint32_t)hdr[5] << 8, h = hdr[6] | (uint32_t)hdr[7] << 8;
    uint32_t len = le32(hdr + 8), crc = le32(hdr + 12);
    if (memcmp(hdr, "IMG1", 4) || !image_dimensions_valid(w, h) || len != w * h * 2 ||
        len != req->content_len - 16)
        return upload_fail(req, "400 Bad Request", "Invalid image format.");
    atomic_store(&s_progress, 0);
    if (image_store_begin(index, w, h, crc, name) != ESP_OK)
        return upload_fail(req, "500 Internal Server Error", "Cannot prepare image storage.");
    for (size_t got = 0; got < len;) {
        size_t n = len - got > sizeof(s_buf) ? sizeof(s_buf) : len - got;
        if (!receive(req, s_buf, n, deadline))
            return upload_fail(req, "408 Request Timeout", "Upload interrupted. Old image kept.");
        if (image_store_write(s_buf, n) != ESP_OK)
            return upload_fail(req, "500 Internal Server Error", "Flash write failed. Old image kept.");
        got += n;
        atomic_store(&s_progress, (int)(got * 99 / len));
    }
    if (image_store_finish() != ESP_OK)
        return upload_fail(req, "500 Internal Server Error", "Image verification failed. Send again.");
    atomic_store(&s_progress, 100);
    atomic_store(&s_target, -1);
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, "Saved to the board.");
}

/* Danh sách ảnh và vị trí board đang chờ nhận */
static esp_err_t images_api_get(httpd_req_t *req)
{
    cJSON *root = cJSON_CreateObject();
    int target = atomic_load(&s_target);
    cJSON_AddNumberToObject(root, "target", target);
    cJSON *list = cJSON_AddArrayToObject(root, "images");
    for (int i = 0; i < IMAGE_COUNT; i++) {
        image_record_t r;
        cJSON_AddItemToArray(list, image_store_info(i, &r) ? cJSON_CreateString(r.name) : cJSON_CreateNull());
    }
    return send_json(req, root);
}

/* -------------------------------------------------------------- Wi-Fi */

static esp_err_t wifi_get(httpd_req_t *req) { return send_page(req, wifi_html, wifi_end); }

static const char *state_name(wifi_app_state_t s)
{
    static const char *k[] = { "idle", "connecting", "connected", "failed" };
    return (unsigned)s < 4 ? k[s] : "idle";
}

static esp_err_t send_json(httpd_req_t *req, cJSON *root)
{
    char *txt = root ? cJSON_PrintUnformatted(root) : NULL;
    cJSON_Delete(root);
    if (!txt) return fail(req, "500 Internal Server Error", "Out of memory");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, txt);
    cJSON_free(txt);
    return err;
}

/* Trạng thái, mạng đã lưu, kết quả quét gần nhất */
static esp_err_t status_get(httpd_req_t *req)
{
    static const char *errs[] = { "", "wrong_password", "not_found", "other" };
    cJSON *root = cJSON_CreateObject();
    wifi_app_state_t st = wifi_app_state();
    cJSON_AddStringToObject(root, "state", state_name(st));
    cJSON_AddStringToObject(root, "ssid", wifi_app_ssid());
    wifi_app_link_t link;
    if (st == WIFI_APP_CONNECTED && wifi_app_link_info(&link)) {
        cJSON_AddStringToObject(root, "ip", link.ip);
        cJSON_AddNumberToObject(root, "rssi", link.rssi);
    }
    char ssid[33] = "";
    wifi_app_error_t e = wifi_app_last_error(ssid, sizeof(ssid), NULL);
    cJSON_AddStringToObject(root, "error", (unsigned)e < 4 ? errs[e] : "other");
    cJSON_AddStringToObject(root, "error_ssid", ssid);
    cJSON_AddBoolToObject(root, "scanning", wifi_app_scanning());

    cJSON *saved = cJSON_AddArrayToObject(root, "saved");
    for (int i = 0; i < wifi_app_saved_count(); i++)
        if (wifi_app_saved_ssid(i, ssid, sizeof(ssid))) cJSON_AddItemToArray(saved, cJSON_CreateString(ssid));

    static wifi_ap_t aps[20];                     /* handler tuần tự, để ngoài stack */
    int n = wifi_app_scan_results(aps, 20);
    cJSON *list = cJSON_AddArrayToObject(root, "aps");
    for (int i = 0; i < n; i++) {
        cJSON *ap = cJSON_CreateObject();
        cJSON_AddStringToObject(ap, "ssid", aps[i].ssid);
        cJSON_AddNumberToObject(ap, "rssi", aps[i].rssi);
        cJSON_AddBoolToObject(ap, "lock", aps[i].secured);
        cJSON_AddBoolToObject(ap, "saved", wifi_app_is_saved(aps[i].ssid));
        cJSON_AddItemToArray(list, ap);
    }
    return send_json(req, root);
}

/* Đọc body JSON nhỏ (<= 512 byte) */
static cJSON *read_json(httpd_req_t *req)
{
    if (req->content_len == 0 || req->content_len > 512) return NULL;
    char body[513];
    if (!receive(req, (uint8_t *)body, req->content_len, esp_timer_get_time() + 5000000)) return NULL;
    body[req->content_len] = 0;
    return cJSON_Parse(body);
}

static const char *json_str(cJSON *o, const char *key)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(o, key));
    return s ? s : "";
}

static esp_err_t ok(httpd_req_t *req, const char *msg)
{
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_sendstr(req, msg);
}

static esp_err_t scan_post(httpd_req_t *req)
{
    if (!trusted(req)) return fail(req, "403 Forbidden", "Forbidden");
    if (wifi_app_scan_start() != ESP_OK) return fail(req, "409 Conflict", "Busy connecting, try again.");
    return ok(req, "Scanning...");
}

static esp_err_t connect_post(httpd_req_t *req)
{
    if (!trusted(req)) return fail(req, "403 Forbidden", "Forbidden");
    cJSON *j = read_json(req);
    const char *ssid = json_str(j, "ssid"), *pass = json_str(j, "pass");
    esp_err_t err = ESP_ERR_INVALID_ARG;
    size_t pl = strlen(pass);
    if (*ssid && strlen(ssid) <= 32 && pl <= 63 && (pl == 0 || pl >= 8))
        /* Bỏ trống mật khẩu: mạng đã lưu dùng mật khẩu cũ, mạng mở thì không cần */
        err = wifi_app_connect(ssid, pl ? pass : (wifi_app_is_saved(ssid) ? NULL : ""));
    cJSON_Delete(j);
    if (err != ESP_OK) return fail(req, "400 Bad Request", "Invalid network or password (8-63 characters).");
    return ok(req, "Connecting...");
}

static esp_err_t forget_post(httpd_req_t *req)
{
    if (!trusted(req)) return fail(req, "403 Forbidden", "Forbidden");
    cJSON *j = read_json(req);
    esp_err_t err = *json_str(j, "ssid") ? wifi_app_forget(json_str(j, "ssid")) : ESP_ERR_INVALID_ARG;
    cJSON_Delete(j);
    if (err != ESP_OK) return fail(req, "400 Bad Request", "Network not saved.");
    return ok(req, "Forgotten.");
}

/* ----------------------------------------------------------------- API */

esp_err_t web_portal_start(void)
{
    if (s_server) return ESP_OK;
    esp_err_t err = image_store_init();          /* lỗi phân vùng ảnh không chặn trang Wi-Fi */
    (void)err;
    err = wifi_app_start_ap(PORTAL_SSID, PORTAL_PASS);
    if (err != ESP_OK) return err;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 6144;
    cfg.max_open_sockets = 3;
    cfg.max_uri_handlers = 10;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 5;
    cfg.send_wait_timeout = 5;
    err = httpd_start(&s_server, &cfg);
    if (err != ESP_OK) { s_server = NULL; return err; }

    static const httpd_uri_t uris[] = {
        { .uri = "/",                 .method = HTTP_GET,  .handler = images_get },
        { .uri = "/upload",           .method = HTTP_POST, .handler = upload_post },
        { .uri = "/api/images",       .method = HTTP_GET,  .handler = images_api_get },
        { .uri = "/wifi",             .method = HTTP_GET,  .handler = wifi_get },
        { .uri = "/api/wifi",         .method = HTTP_GET,  .handler = status_get },
        { .uri = "/api/wifi/scan",    .method = HTTP_POST, .handler = scan_post },
        { .uri = "/api/wifi/connect", .method = HTTP_POST, .handler = connect_post },
        { .uri = "/api/wifi/forget",  .method = HTTP_POST, .handler = forget_post },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]) && err == ESP_OK; i++)
        err = httpd_register_uri_handler(s_server, &uris[i]);
    if (err != ESP_OK) { httpd_stop(s_server); s_server = NULL; }
    return err;
}

bool web_portal_started(void)        { return s_server != NULL; }
int  web_portal_image_progress(void) { return atomic_load(&s_progress); }
int  web_portal_target(void)         { return atomic_load(&s_target); }

void web_portal_set_target(int index)
{
    atomic_store(&s_target, index >= 0 && index < IMAGE_COUNT ? index : -1);
    if (index >= 0) atomic_store(&s_progress, -1);       /* trạng thái mới cho lần nhận này */
}
