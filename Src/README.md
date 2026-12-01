# Firmware Souvenir

Board lưu niệm: **ESP32-WROOM-32**, màn ER-TFT022-1 (2.2", 240x320 dọc, ILI9341, SPI 4 dây),
3 nút, LED xanh dương, pin LiPo 800 mAh sạc TP4056 qua Micro-USB, LDO RT9013-33.
Giao diện và các ứng dụng chuyển từ project `FW_ESP32_ILI9341`, bỏ cảm ứng, MPU6050, xoay màn, Draw và 3D Cube.

> Ảnh giao diện, cách dùng và phần cứng: xem [README chính](../README.md). File này ghi chi tiết kỹ thuật của firmware.

## Cấu trúc thư mục

```
Src/
├── CMakeLists.txt, sdkconfig.defaults, partitions.csv
├── main/
│   ├── main.c              Vòng lặp UI, điều hướng nút, pin, độ sáng, ngủ sâu
│   ├── board_pins.h        Gán chân theo schematic
│   ├── menu.c              Lưới icon 2x4 + thanh trạng thái (giờ, Wi-Fi, pin)
│   ├── ui.h                Khung ứng dụng (app_t), API dùng chung
│   ├── gfx.c, ui_font.c    Vẽ hình, chữ khử răng cưa (font Inter)
│   ├── ui_assets.c         Font + icon sinh bằng tools/gen_ui_assets.py
│   ├── qr.c, portal_ui.c   Mã QR, màn hướng dẫn kết nối điện thoại
│   ├── power_monitor.c     Đo pin, phát hiện USB, trạng thái sạc
│   └── apps/               images, letter, clock, weather, tetris, wifi, brightness (+ sleep)
├── components/
│   ├── ili9341/            Driver màn SPI + 2 buffer DMA + PWM đèn nền, font bitmap
│   ├── buttons/            3 nút: PREV / SELECT (giữ 3 s) / NEXT, PREV+NEXT
│   ├── wifi_manager/       Kết nối Wi-Fi, mạng đã lưu (NVS), SNTP, thời tiết Open-Meteo
│   └── web_portal/         Wi-Fi riêng của board + trang web gửi ảnh / cài Wi-Fi, lưu ảnh trong flash
└── tools/gen_ui_assets.py  Sinh lại ui_assets.c (cần Pillow + font Inter)
```

## Gán chân chính

| Chức năng | GPIO |
|---|---|
| LCD SCK / MOSI / CS (VSPI) | IO18 / IO23 / IO5 |
| LCD D/CX / RESET / đèn nền PWM | IO21 / IO22 / IO4 |
| BTN1 PREV / BTN2 SELECT / BTN3 NEXT | IO32 / IO33 / IO25 |
| LED xanh dương | IO14 |
| Đo pin / USB / đang sạc / sạc đầy | IO34 / IO39 / IO35 / IO36 |
| UART0 debug (J3) | IO1 TX / IO3 RX |

## Build & nạp (ESP-IDF v6.0)

Lần đầu sau khi đổi sang bản này (bảng phân vùng mới): **xóa `Src/sdkconfig`** để nhận `sdkconfig.defaults`.

```powershell
. C:\esp\v6.0.3\esp-idf\export.ps1
cd D:\ESP32_ws\FW_ESP32_Souvenir\Src
idf.py set-target esp32           # chỉ lần đầu / sau khi xóa sdkconfig
idf.py -p COMx -b 115200 flash monitor
```

Lần build đầu cần Internet để tải `espressif/cjson`. Vào chế độ nạp: giữ BOOT (SW4), nhấn EN (SW3), thả BOOT;
nạp xong nhấn EN. Dùng `flash` (không chỉ `app-flash`) để cập nhật bảng phân vùng.

Phân vùng (flash 4 MB): app `factory` 2 MB ở 0x10000; ảnh `images` 0x1B8000 (1.72 MB) ở 0x210000.
Vùng ảnh chia 11 ô x 160 KB: 10 vị trí ảnh + 1 ô trống. Ảnh mới luôn ghi vào ô trống, kiểm tra CRC xong
mới thay ảnh cũ cùng vị trí (mất điện giữa chừng vẫn còn ảnh cũ). Mỗi ô: header 4 KB (vị trí, tên UTF-8
tối đa 31 byte, kích thước, CRC, sequence) + pixel RGB565. Đổi bảng phân vùng thì vùng ảnh cũ bị bỏ, cần gửi lại ảnh.

## Sử dụng

Bật nguồn vào thẳng **Images**. Giữ SELECT 3 s để về menu.

| Ở đâu | PREV (BTN1) | SELECT (BTN2) | NEXT (BTN3) |
|---|---|---|---|
| Menu | Ô trước | Mở ô đang chọn; giữ 3 s: ngủ sâu | Ô sau |
| Trong app | Chọn `< Menu` / nút góc phải | Bấm nút đang chọn; giữ 3 s: về menu | như PREV |
| Letter | Chọn nút bên trái | Bấm nút đang chọn | Chọn nút bên phải |
| Tetris | Sang trái | Xoay (hết ván: chơi lại) | Sang phải; PREV+NEXT cùng lúc: thả rơi |
| Brightness | Tối hơn | Về menu | Sáng hơn |

- **Images**: 10 vị trí ảnh, ảnh toàn màn 1:1. Bấm nút bất kỳ để hiện thanh dưới
  `<MENU` `PRE` `NEXT` `UPDATE` (tự ẩn sau 5 s). `UPDATE` mở danh sách 10 vị trí (ảnh nhỏ + tên, trống là
  `<NULL>`) và `< Back`. Chọn vị trí → hộp `Cancel` (mặc định) / `Replace` / `Delete`; vị trí trống:
  `Cancel` / `Add`. `Replace`/`Add` bật Wi-Fi
  `SOUVENIR` + 2 mã QR; trên điện thoại **nhập tên ảnh** rồi gửi, ảnh ghi đúng vào vị trí đã chọn.
- **Letter**: đọc thư theo trang. Ba nút dưới màn `<MENU` / `PRE` / `NEXT`:
  PREV/NEXT chọn nút, SELECT để bấm. Nội dung sửa trong `main/apps/letter_content.h` (UTF-8 có dấu,
  mỗi chuỗi một trang, khoảng 9 dòng/trang).
- **Wi-Fi**: trạng thái kết nối, IP, tín hiệu, mạng đã lưu. `SETUP` hiện QR tới `192.168.4.1/wifi`: chọn mạng,
  nhập mật khẩu, quét lại, quên mạng ngay trên điện thoại. Tối đa 5 mạng lưu, tự thử lại mỗi 60 s khi mất mạng.
  Khi board vào mạng ở kênh khác, trang có thể mất kết nối vài giây.
- **Clock**: mặt đồng hồ kim + số, giờ lấy từ SNTP (múi giờ `WIFI_APP_TIMEZONE` trong `wifi_app.h`).
- **Weather**: thời tiết và dự báo 4 ngày (Open-Meteo, thành phố trong `weather.h`). SELECT: tải lại.
- **Brightness**: 10–100 %, lưu NVS. **Sleep**: ngủ sâu ngay.

Thanh trạng thái hiện giờ, sóng Wi-Fi và pin (xanh lá khi cắm USB, đỏ dưới 20 %; ẩn khi không có pin).
Chạy pin, 120 s không bấm nút thì tự ngủ sâu (`AUTO_SLEEP_S` trong `main.c`, không ngủ khi Wi-Fi điện thoại
đang bật). LED xanh nháy khi pin ≤ 10 %. Khi ngủ sâu: tắt đèn nền (chân PWM bị khóa ở mức 0), màn vào SLPIN,
CPU và Wi-Fi tắt; lõi ULP đọc 3 nút mỗi 20 ms nên **nút nào cũng đánh thức**. Cần
`CONFIG_ULP_COPROC_ENABLED=y` (đã có trong `sdkconfig.defaults`); thiếu thì chỉ BTN2 đánh thức.

## Tùy chỉnh / sự cố

| Việc | Ở đâu |
|---|---|
| Mạng Wi-Fi mặc định | `WIFI_APP_DEFAULT_SSID/PASS` trong `components/wifi_manager/wifi_app.h` |
| Tên/mật khẩu Wi-Fi của board | `PORTAL_SSID/PASS` trong `components/web_portal/include/web_portal.h` |
| Tốc độ SPI màn | `LCD_SPI_HZ` trong `board_pins.h` (đang 10 MHz; thử 20/40 MHz để vẽ nhanh hơn) |
| Đỏ ↔ xanh dương / âm bản | `.bgr` / `.invert` trong `main.c` |
| Ảnh lật | `madctl` trong `ili9341_init()` (0x40 → 0x80) |
| Images báo "storage unavailable" | Nạp lại bằng `flash` để ghi bảng phân vùng |
