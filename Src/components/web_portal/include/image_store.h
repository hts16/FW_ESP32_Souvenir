/**
 * image_store.h - Lưu tối đa IMAGE_COUNT ảnh RGB565 (kèm tên) trong phân vùng "images".
 *
 * Phân vùng chia IMAGE_COUNT + 1 ô. Ảnh mới luôn ghi vào một ô trống, kiểm tra CRC xong
 * mới thay ảnh cũ ở cùng vị trí, nên mất điện giữa chừng vẫn còn ảnh cũ.
 * Pixel lưu RGB565 little-endian (= uint16_t native trên ESP32).
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define IMAGE_COUNT       10                  /* số vị trí ảnh người dùng thấy */
#define IMAGE_SLOTS       (IMAGE_COUNT + 1)   /* + 1 ô trống để ghi an toàn */
#define IMAGE_MAX_PIXELS  (240u * 320u)
#define IMAGE_SLOT_SIZE   0x28000u            /* 4 KB header + 150 KB pixel, làm tròn sector */
#define IMAGE_DATA_OFFSET 0x1000u
#define IMAGE_NAME_MAX    32                  /* byte UTF-8 kể cả '\0' */

typedef struct {
    uint32_t magic, width, height, length, crc, sequence, index;
    char     name[IMAGE_NAME_MAX];
    uint32_t header_crc, commit;              /* commit ghi cuối cùng */
} image_record_t;

uint32_t  image_crc32(uint32_t crc, const void *data, size_t length);
bool      image_dimensions_valid(uint32_t width, uint32_t height);
esp_err_t image_store_init(void);             /* gọi lại nhiều lần được */
uint32_t  image_store_version(void);          /* tăng mỗi khi có ảnh được thêm / thay / xóa */

/* Thông tin vị trí `index` (0..IMAGE_COUNT-1); false = trống */
bool      image_store_info(int index, image_record_t *out);

/* Ghi ảnh (một luồng ghi: HTTP server). Lỗi giữa chừng không làm mất ảnh cũ. */
esp_err_t image_store_begin(int index, uint32_t width, uint32_t height, uint32_t crc, const char *name);
esp_err_t image_store_write(const void *data, size_t length);
esp_err_t image_store_finish(void);
void      image_store_abort(void);

esp_err_t image_store_delete(int index);

/* Đọc pixel: lock giữ ảnh ở `index` không đổi cho tới unlock */
bool      image_store_lock(int index, image_record_t *record);
esp_err_t image_store_read(size_t offset, void *data, size_t length);
void      image_store_unlock(void);
