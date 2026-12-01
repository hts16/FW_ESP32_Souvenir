#pragma once
#include <stdbool.h>
#include "esp_err.h"

typedef struct {
    int  vbat_mv;      /* điện áp pin (mV), -1 nếu lỗi */
    bool usb;          /* đang cắm USB */
    bool charging;     /* TP4056 đang sạc */
    bool full;         /* TP4056 báo sạc đầy */
} power_status_t;

esp_err_t power_monitor_init(void);
void      power_monitor_read(power_status_t *st);
