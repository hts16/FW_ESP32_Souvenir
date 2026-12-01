#ifndef IMAGE_STORE_H
#define IMAGE_STORE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define IMAGE_MAX_PIXELS (240u * 320u)
#define IMAGE_SLOT_SIZE 0x28000u
#define IMAGE_DATA_OFFSET 0x1000u

typedef struct {
    uint32_t magic, width, height, length, crc, sequence, header_crc, commit;
} image_record_t;

uint32_t image_crc32(uint32_t crc, const void *data, size_t length);
bool image_dimensions_valid(uint32_t width, uint32_t height);
esp_err_t image_store_init(void);
// One writer (HTTP server task). Failed uploads never publish the inactive slot.
esp_err_t image_store_begin(uint32_t width, uint32_t height, uint32_t crc);
esp_err_t image_store_write(const void *data, size_t length);
esp_err_t image_store_finish(void);
void image_store_abort(void);
// Lock around the entire UI render to keep its selected slot stable.
bool image_store_lock(image_record_t *record);
esp_err_t image_store_read(size_t offset, void *data, size_t length);
void image_store_unlock(void);
#endif
