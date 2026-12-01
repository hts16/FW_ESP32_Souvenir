/**
 * board_pins.h - Gán chân board Souvenir (ESP32-WROOM-32)
 * Theo schematic Souvenir.PrjPcb: Power.SchDoc (trang 1), MCU.SchDoc (trang 2)
 */
#pragma once
#include "sdkconfig.h"

#if !CONFIG_IDF_TARGET_ESP32
#error "Project dành cho ESP32-WROOM-32: idf.py set-target esp32"
#endif

/* Màn ER-TFT022-1 (ILI9341), VSPI qua IO MUX -> chạy được tới 80 MHz */
#define LCD_HOST        SPI3_HOST
#define LCD_SPI_HZ      (10 * 1000 * 1000)   /* 10 MHz đã chạy ổn; thử 20/40 MHz để vẽ nhanh hơn */
#define PIN_LCD_SCK     18     /* LCD_SCK   -> J2 37 */
#define PIN_LCD_MOSI    23     /* LCD_MOSI  -> J2 34 */
#define PIN_LCD_CS      5      /* LCD_CS    -> J2 38 */
#define PIN_LCD_DC      21     /* LCD_DC    -> J2 36 */
#define PIN_LCD_RST     22     /* LCD_RESET -> J2 10 */
#define PIN_LCD_BL      4      /* LCD_PWM   -> R15 -> Q2 AO3400A (mức 1 = sáng, R16 kéo xuống) */

/* Nút: kéo lên 4.7k + tụ 0.1uF ngoài, nhấn = 0 */
#define PIN_BTN1        32     /* BTN_1, SW2 - PREVIOUS */
#define PIN_BTN2        33     /* BTN_2, SW1 - SELECT (giữ 3 s = thoát/ngủ), đánh thức deep sleep (ext0) */
#define PIN_BTN3        25     /* BTN_3, SW5 - NEXT */

/* LED xanh dương D8 (R19 1k xuống GND), mức 1 = sáng */
#define PIN_LED         14     /* LED_1 */

/* Giám sát nguồn - toàn chân chỉ-vào, ADC1 */
#define PIN_VBAT_ADC    34     /* VBAT_ADC: R2/R4 470k/470k -> x2 */
#define PIN_VBUS_DET    39     /* VBUS_DET: R3/R5 100k/100k -> x2 (SENSOR_VN) */
#define PIN_CHRG        35     /* nCHRG : TP4056 qua D6, R8 kéo lên; 0 = đang sạc */
#define PIN_STDBY       36     /* nSTDBY: TP4056 qua D5, R7 kéo lên; 0 = sạc đầy (SENSOR_VP) */
