# FW_ESP32_Souvenir

Board lưu niệm hiển thị ảnh: **ESP32-WROOM-32**, màn ER-TFT022-1 (2.2", 240x320, ILI9341, SPI 4 dây),
3 nút nhấn, LED xanh dương, pin LiPo 800 mAh sạc bằng TP4056 qua Micro-USB, LDO RT9013-33.
Nạp code qua header UART J3 (DBG_TX/DBG_RX) + nút EN (SW3) / BOOT (SW4, IO0).

## Cấu trúc thư mục

```
FW_ESP32_Souvenir/
├── Docs/   Schematic, sơ đồ khối
├── Ref/    Datasheet tham khảo
└── Src/    Toàn bộ firmware (ESP-IDF) - xem Src/README.md
```
