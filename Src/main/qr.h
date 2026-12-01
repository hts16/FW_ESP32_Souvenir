#ifndef QR_H
#define QR_H

#include <stdint.h>

// Minimal QR Code encoder: byte mode, error correction level M, versions 1-3
// (up to 42 bytes, e.g. a URL or a "WIFI:...;;" string).
#define QR_MAX_SIZE 29
#define QR_QUIET    4     // light border (modules) required around the code

// Writes 1 = dark, 0 = light into out[row][col].
// Returns the side length in modules (21, 25 or 29), or 0 when text is too long.
int qr_encode(const char *text, uint8_t out[QR_MAX_SIZE][QR_MAX_SIZE]);

#endif // QR_H
