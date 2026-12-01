#ifndef FONTS_H
#define FONTS_H

#include <stdint.h>

typedef struct {
    const uint8_t width;
    const uint8_t height;
    const uint16_t *data;
} FontDef;


extern const FontDef Font_7x10;
extern const FontDef Font_11x18;
extern const FontDef Font_16x26;

#endif // FONTS_H