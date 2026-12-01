/**
 * image_store.c - IMAGE_SLOTS ô trong phân vùng "images", mỗi ô: header 4 KB + pixel.
 * Mỗi ô hợp lệ ghi vị trí (index) của ảnh; cùng một vị trí thì sequence lớn hơn thắng.
 */
#include "image_store.h"
#include <string.h>
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define RECORD_MAGIC 0x32474d49u               /* "IMG2" */
#define COMMIT_MAGIC 0x454e4f44u               /* "DONE" */

static const esp_partition_t *s_part;
static SemaphoreHandle_t s_mutex;
static int            s_slot_of[IMAGE_COUNT];  /* vị trí -> ô, -1 = trống */
static image_record_t s_rec[IMAGE_COUNT];
static uint32_t       s_seq, s_version;
static int            s_locked = -1;           /* ô đang được đọc giữa lock/unlock */

/* Ghi đang chạy */
static image_record_t s_pending;
static int            s_target = -1;
static size_t         s_received;
static uint32_t       s_running_crc;

#define LOCK()   xSemaphoreTake(s_mutex, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_mutex)

uint32_t image_crc32(uint32_t crc, const void *data, size_t length)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
            table[i] = c;
        }
    const uint8_t *p = data;
    crc = ~crc;
    while (length--) crc = (crc >> 8) ^ table[(crc ^ *p++) & 0xFF];
    return ~crc;
}

bool image_dimensions_valid(uint32_t width, uint32_t height)
{
    return width && height && width <= 320 && height <= 320 && width * height <= IMAGE_MAX_PIXELS;
}

static size_t slot_base(int slot) { return (size_t)slot * IMAGE_SLOT_SIZE; }

static bool read_slot(int slot, image_record_t *r, bool check_pixels)
{
    if (esp_partition_read(s_part, slot_base(slot), r, sizeof(*r)) != ESP_OK ||
        r->magic != RECORD_MAGIC || r->commit != COMMIT_MAGIC || r->index >= IMAGE_COUNT ||
        !image_dimensions_valid(r->width, r->height) || r->length != r->width * r->height * 2 ||
        r->header_crc != image_crc32(0, r, offsetof(image_record_t, header_crc)))
        return false;
    r->name[IMAGE_NAME_MAX - 1] = 0;
    if (!check_pixels) return true;
    uint8_t buf[1024];
    uint32_t crc = 0;
    for (size_t off = 0; off < r->length;) {
        size_t n = r->length - off > sizeof(buf) ? sizeof(buf) : r->length - off;
        if (esp_partition_read(s_part, slot_base(slot) + IMAGE_DATA_OFFSET + off, buf, n) != ESP_OK) return false;
        crc = image_crc32(crc, buf, n);
        off += n;
    }
    return crc == r->crc;
}

/* Xóa header 4 KB là đủ làm ô mất hiệu lực */
static void erase_header(int slot)
{
    esp_partition_erase_range(s_part, slot_base(slot), IMAGE_DATA_OFFSET);
}

esp_err_t image_store_init(void)
{
    if (s_part) return ESP_OK;
    if (!s_mutex && !(s_mutex = xSemaphoreCreateMutex())) return ESP_ERR_NO_MEM;
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "images");
    if (!p) return ESP_ERR_NOT_FOUND;
    if (p->size < IMAGE_SLOTS * IMAGE_SLOT_SIZE) return ESP_ERR_INVALID_SIZE;
    s_part = p;

    for (int i = 0; i < IMAGE_COUNT; i++) s_slot_of[i] = -1;
    s_seq = 0;
    for (int slot = 0; slot < IMAGE_SLOTS; slot++) {
        image_record_t r;
        if (!read_slot(slot, &r, true)) continue;
        if ((int32_t)(r.sequence - s_seq) > 0) s_seq = r.sequence;
        int old = s_slot_of[r.index];
        if (old >= 0 && (int32_t)(r.sequence - s_rec[r.index].sequence) <= 0) {
            erase_header(slot);                        /* bản cũ hơn của cùng vị trí */
            continue;
        }
        if (old >= 0) erase_header(old);
        s_slot_of[r.index] = slot;
        s_rec[r.index] = r;
    }
    s_version++;
    return ESP_OK;
}

uint32_t image_store_version(void) { return s_version; }

bool image_store_info(int index, image_record_t *out)
{
    if (!s_part || index < 0 || index >= IMAGE_COUNT) return false;
    LOCK();
    bool ok = s_slot_of[index] >= 0;
    if (ok && out) *out = s_rec[index];
    UNLOCK();
    return ok;
}

esp_err_t image_store_begin(int index, uint32_t width, uint32_t height, uint32_t crc, const char *name)
{
    if (!s_part || s_target >= 0) return ESP_ERR_INVALID_STATE;
    if (index < 0 || index >= IMAGE_COUNT || !image_dimensions_valid(width, height)) return ESP_ERR_INVALID_ARG;
    LOCK();
    int target = -1;
    for (int slot = 0; slot < IMAGE_SLOTS && target < 0; slot++) {   /* ô không vị trí nào dùng */
        bool used = false;
        for (int i = 0; i < IMAGE_COUNT; i++) used |= s_slot_of[i] == slot;
        if (!used) target = slot;
    }
    s_pending = (image_record_t){ .magic = RECORD_MAGIC, .width = width, .height = height,
        .length = width * height * 2, .crc = crc, .sequence = s_seq + 1, .index = index,
        .commit = COMMIT_MAGIC };
    UNLOCK();
    if (target < 0) return ESP_ERR_NO_MEM;
    strncpy(s_pending.name, name ? name : "", IMAGE_NAME_MAX - 1);
    s_pending.header_crc = image_crc32(0, &s_pending, offsetof(image_record_t, header_crc));
    s_received = 0;
    s_running_crc = 0;
    esp_err_t err = esp_partition_erase_range(s_part, slot_base(target), IMAGE_SLOT_SIZE);
    if (err == ESP_OK) s_target = target;
    return err;
}

esp_err_t image_store_write(const void *data, size_t length)
{
    if (s_target < 0) return ESP_ERR_INVALID_STATE;
    if (!data || !length || length > s_pending.length - s_received) return ESP_ERR_INVALID_SIZE;
    esp_err_t err = esp_partition_write(s_part, slot_base(s_target) + IMAGE_DATA_OFFSET + s_received, data, length);
    if (err != ESP_OK) { image_store_abort(); return err; }
    s_running_crc = image_crc32(s_running_crc, data, length);
    s_received += length;
    return ESP_OK;
}

esp_err_t image_store_finish(void)
{
    if (s_target < 0) return ESP_ERR_INVALID_STATE;
    esp_err_t err = ESP_ERR_INVALID_CRC;
    image_record_t check;
    if (s_received == s_pending.length && s_running_crc == s_pending.crc) {
        size_t base = slot_base(s_target);
        err = esp_partition_write(s_part, base, &s_pending, offsetof(image_record_t, commit));
        if (err == ESP_OK)
            err = esp_partition_write(s_part, base + offsetof(image_record_t, commit),
                                      &s_pending.commit, sizeof(s_pending.commit));
        if (err == ESP_OK && !read_slot(s_target, &check, true)) err = ESP_ERR_INVALID_CRC;
    }
    if (err == ESP_OK) {
        LOCK();
        int idx = s_pending.index, old = s_slot_of[idx];
        s_slot_of[idx] = s_target;
        s_rec[idx] = s_pending;
        s_seq = s_pending.sequence;
        s_version++;
        if (old >= 0) erase_header(old);               /* ảnh cũ ở vị trí này */
        UNLOCK();
    }
    image_store_abort();
    return err;
}

void image_store_abort(void) { s_target = -1; }

esp_err_t image_store_delete(int index)
{
    if (!s_part || index < 0 || index >= IMAGE_COUNT) return ESP_ERR_INVALID_ARG;
    LOCK();
    int slot = s_slot_of[index];
    if (slot >= 0) {
        s_slot_of[index] = -1;
        erase_header(slot);
        s_version++;
    }
    UNLOCK();
    return slot >= 0 ? ESP_OK : ESP_ERR_NOT_FOUND;
}

bool image_store_lock(int index, image_record_t *record)
{
    if (!s_part || index < 0 || index >= IMAGE_COUNT) return false;
    LOCK();
    if (s_slot_of[index] < 0) { UNLOCK(); return false; }
    s_locked = s_slot_of[index];
    *record = s_rec[index];
    return true;
}

esp_err_t image_store_read(size_t offset, void *data, size_t length)
{
    if (s_locked < 0) return ESP_ERR_INVALID_STATE;
    return esp_partition_read(s_part, slot_base(s_locked) + IMAGE_DATA_OFFSET + offset, data, length);
}

void image_store_unlock(void)
{
    s_locked = -1;
    UNLOCK();
}
