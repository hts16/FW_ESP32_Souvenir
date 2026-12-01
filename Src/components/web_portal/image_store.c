#include "image_store.h"
#include <string.h>
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define RECORD_MAGIC 0x31474d49u
#define COMMIT_MAGIC 0x454e4f44u
static const esp_partition_t *partition;
static SemaphoreHandle_t mutex;
static image_record_t current, pending;
static int active = -1, target = -1;
static size_t received;
static uint32_t running_crc;

uint32_t image_crc32(uint32_t crc, const void *data, size_t length)
{
    const uint8_t *p = data;
    crc = ~crc;
    while (length--) {
        crc ^= *p++;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

bool image_dimensions_valid(uint32_t width, uint32_t height)
{
    return width && height && width <= 320 && height <= 320 &&
           width * height <= IMAGE_MAX_PIXELS;
}

static bool valid_slot(int slot, image_record_t *record)
{
    size_t base = (size_t)slot * IMAGE_SLOT_SIZE;
    if (esp_partition_read(partition, base, record, sizeof(*record)) != ESP_OK ||
        record->magic != RECORD_MAGIC || record->commit != COMMIT_MAGIC ||
        !image_dimensions_valid(record->width, record->height) ||
        record->length != record->width * record->height * 2 ||
        record->header_crc != image_crc32(0, record, offsetof(image_record_t, header_crc)))
        return false;
    uint8_t buffer[512];
    uint32_t crc = 0;
    for (size_t off = 0; off < record->length;) {
        size_t n = record->length - off;
        if (n > sizeof(buffer)) n = sizeof(buffer);
        if (esp_partition_read(partition, base + IMAGE_DATA_OFFSET + off, buffer, n) != ESP_OK)
            return false;
        crc = image_crc32(crc, buffer, n);
        off += n;
    }
    return crc == record->crc;
}

esp_err_t image_store_init(void)
{
    if (partition) return ESP_OK;
    if (!mutex) mutex = xSemaphoreCreateMutex();
    if (!mutex) return ESP_ERR_NO_MEM;
    partition = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "images");
    if (!partition) return ESP_ERR_NOT_FOUND;
    if (partition->size < 2 * IMAGE_SLOT_SIZE) {
        partition = NULL;
        return ESP_ERR_INVALID_SIZE;
    }
    active = target = -1;
    memset(&current, 0, sizeof(current));
    for (int slot = 0; slot < 2; ++slot) {
        image_record_t record;
        if (valid_slot(slot, &record) &&
            (active < 0 || (int32_t)(record.sequence - current.sequence) > 0)) {
            active = slot;
            current = record;
        }
    }
    return ESP_OK;
}

esp_err_t image_store_begin(uint32_t width, uint32_t height, uint32_t crc)
{
    if (!partition || target >= 0) return ESP_ERR_INVALID_STATE;
    if (!image_dimensions_valid(width, height)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(mutex, portMAX_DELAY);
    target = active == 0 ? 1 : 0;
    pending = (image_record_t){.magic = RECORD_MAGIC, .width = width, .height = height,
        .length = width * height * 2, .crc = crc, .sequence = current.sequence + 1,
        .commit = COMMIT_MAGIC};
    xSemaphoreGive(mutex);
    pending.header_crc = image_crc32(0, &pending, offsetof(image_record_t, header_crc));
    received = 0;
    running_crc = 0;
    esp_err_t err = esp_partition_erase_range(partition, target * IMAGE_SLOT_SIZE, IMAGE_SLOT_SIZE);
    if (err != ESP_OK) target = -1;
    return err;
}

esp_err_t image_store_write(const void *data, size_t length)
{
    if (target < 0) return ESP_ERR_INVALID_STATE;
    if (!data || !length || length > pending.length - received) return ESP_ERR_INVALID_SIZE;
    esp_err_t err = esp_partition_write(partition,
        target * IMAGE_SLOT_SIZE + IMAGE_DATA_OFFSET + received, data, length);
    if (err != ESP_OK) { image_store_abort(); return err; }
    running_crc = image_crc32(running_crc, data, length);
    received += length;
    return ESP_OK;
}

esp_err_t image_store_finish(void)
{
    if (target < 0) return ESP_ERR_INVALID_STATE;
    if (received != pending.length || running_crc != pending.crc) {
        image_store_abort();
        return ESP_ERR_INVALID_CRC;
    }
    size_t base = target * IMAGE_SLOT_SIZE;
    // Commit marker is written last. Boot also verifies header and pixel CRCs.
    esp_err_t err = esp_partition_write(partition, base, &pending, offsetof(image_record_t, commit));
    if (err == ESP_OK) err = esp_partition_write(partition,
        base + offsetof(image_record_t, commit), &pending.commit, sizeof(pending.commit));
    image_record_t verified;
    if (err == ESP_OK && !valid_slot(target, &verified)) err = ESP_ERR_INVALID_CRC;
    if (err == ESP_OK) {
        xSemaphoreTake(mutex, portMAX_DELAY);
        current = pending;
        active = target;
        xSemaphoreGive(mutex);
    }
    image_store_abort();
    return err;
}

void image_store_abort(void) { target = -1; }

bool image_store_lock(image_record_t *record)
{
    if (!partition) return false;
    xSemaphoreTake(mutex, portMAX_DELAY);
    if (active < 0) { xSemaphoreGive(mutex); return false; }
    *record = current;
    return true;
}

esp_err_t image_store_read(size_t offset, void *data, size_t length)
{
    if (active < 0 || offset > current.length || length > current.length - offset)
        return ESP_ERR_INVALID_SIZE;
    return esp_partition_read(partition, active * IMAGE_SLOT_SIZE + IMAGE_DATA_OFFSET + offset, data, length);
}

void image_store_unlock(void) { xSemaphoreGive(mutex); }
