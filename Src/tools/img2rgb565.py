#!/usr/bin/env python3
"""
img2rgb565.py - Chuyển ảnh (PNG/JPG...) thành file RAW RGB565 big-endian
cho màn ILI9341 240x320, đúng định dạng driver ili9341_draw_bitmap() cần.

Cài:   pip install pillow
Dùng:  python tools/img2rgb565.py anh.jpg assets/image.rgb565
       python tools/img2rgb565.py anh.jpg assets/image.rgb565 --fit contain --preview xem_truoc.png
       python tools/img2rgb565.py anh.jpg assets/image.rgb565 --landscape

  --fit cover   : phóng to + cắt cho kín màn (mặc định)
  --fit contain : thu nhỏ vừa màn, chèn viền đen
  --landscape   : xuất 320x240 (dùng với ILI9341_ROT_90)
  --preview     : lưu ảnh PNG đúng như sẽ hiển thị (đã giảm về 16-bit màu)
"""
import argparse
import sys

from PIL import Image, ImageOps


def to_rgb565_be(img: Image.Image) -> bytes:
    raw = img.tobytes()
    out = bytearray()
    for i in range(0, len(raw), 3):
        r, g, b = raw[i], raw[i + 1], raw[i + 2]
        v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
        out += bytes((v >> 8, v & 0xFF))      # byte cao trước (thứ tự bus SPI)
    return bytes(out)


def rgb565_preview(img: Image.Image) -> Image.Image:
    raw = bytearray(img.tobytes())
    for i in range(0, len(raw), 3):
        r, g, b = raw[i], raw[i + 1], raw[i + 2]
        raw[i], raw[i + 1], raw[i + 2] = (r & 0xF8) | (r >> 5), (g & 0xFC) | (g >> 6), (b & 0xF8) | (b >> 5)
    return Image.frombytes("RGB", img.size, bytes(raw))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("input")
    ap.add_argument("output")
    ap.add_argument("--fit", choices=["cover", "contain"], default="cover")
    ap.add_argument("--landscape", action="store_true")
    ap.add_argument("--preview")
    a = ap.parse_args()

    size = (320, 240) if a.landscape else (240, 320)
    img = Image.open(a.input)
    img = ImageOps.exif_transpose(img).convert("RGB")
    if a.fit == "cover":
        img = ImageOps.fit(img, size, Image.LANCZOS)
    else:
        img = ImageOps.pad(img, size, Image.LANCZOS, color=(0, 0, 0))

    data = to_rgb565_be(img)
    with open(a.output, "wb") as f:
        f.write(data)
    print(f"Đã ghi {a.output}: {size[0]}x{size[1]}, {len(data)} byte")

    if a.preview:
        rgb565_preview(img).save(a.preview)
        print(f"Ảnh xem trước: {a.preview}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
