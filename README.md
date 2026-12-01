# Souvenir

**Board lưu niệm hiển thị ảnh dùng ESP32**: màn 2.2" 240×320, 3 nút nhấn, pin LiPo 800 mAh. Ngoài khung ảnh còn có thư theo trang, đồng hồ, thời tiết, Tetris, và cài Wi-Fi / gửi ảnh từ điện thoại qua mã QR.

![Souvenir UI](Docs/screenshots/hero.png)

<p align="center">
  <img alt="ESP32" src="https://img.shields.io/badge/MCU-ESP32--WROOM--32-E7352C">
  <img alt="ESP-IDF" src="https://img.shields.io/badge/ESP--IDF-v6.0-blue">
  <img alt="Display" src="https://img.shields.io/badge/LCD-ILI9341%20240%C3%97320-2ea44f">
  <img alt="Battery" src="https://img.shields.io/badge/Power-LiPo%20800%20mAh-yellow">
</p>

## Điểm nổi bật

- **Khung ảnh 10 vị trí**: ảnh toàn màn 240×320, hiển thị 1:1, có tên, lưu trong flash và giữ qua tắt nguồn. Chọn vị trí trên board rồi đặt tên và gửi ảnh từ điện thoại, không cần cài app. Thay hoặc xóa từng ảnh.
- **Letter**: thư nhiều trang, chữ tiếng Việt có dấu, tự xuống dòng.
- **Clock / Weather**: đồng hồ kim lấy giờ qua SNTP; thời tiết hiện tại, dự báo 4 ngày, mặt trời và mặt trăng (Open-Meteo, không cần API key).
- **Tetris**: chơi bằng 3 nút.
- **Wi-Fi qua điện thoại**: quét QR để vào Wi-Fi của board, chọn mạng và nhập mật khẩu trên trang web. Lưu tối đa 5 mạng.
- **Tiết kiệm pin**: tự ngủ sâu sau 120 s không bấm nút; khi ngủ đèn nền tắt hẳn; **nút nào cũng đánh thức** nhờ lõi ULP. Thanh trạng thái hiện mức pin, LED nháy khi pin yếu.
- **Giao diện mượt**: font Inter khử răng cưa (có tiếng Việt), icon vẽ vector, driver SPI dùng 2 buffer DMA.

## Giao diện

| Menu | Images | Images + thanh nút |
|:---:|:---:|:---:|
| <img src="Docs/screenshots/menu.png" width="240"> | <img src="Docs/screenshots/images.png" width="240"> | <img src="Docs/screenshots/images_bar.png" width="240"> |
| Lưới 2×4, giờ, sóng Wi-Fi, pin | Ảnh toàn màn, không viền | Bấm nút bất kỳ: hiện `<MENU` `PRE` `NEXT` `UPDATE`, tự ẩn sau 5 s |

| UPDATE: 10 vị trí | Cancel / Replace / Delete | Nhận ảnh (Replace) |
|:---:|:---:|:---:|
| <img src="Docs/screenshots/images_list.png" width="240"> | <img src="Docs/screenshots/images_popup.png" width="240"> | <img src="Docs/screenshots/images_update.png" width="240"> |
| Ảnh nhỏ + tên, vị trí trống là `<NULL>` | Mặc định Cancel; Delete làm vị trí về `<NULL>`; vị trí trống chỉ có Cancel / Add | QR 1: vào Wi-Fi `SOUVENIR` · QR 2: mở trang gửi ảnh |

| Letter | Clock | Weather |
|:---:|:---:|:---:|
| <img src="Docs/screenshots/letter.png" width="240"> | <img src="Docs/screenshots/clock.png" width="240"> | <img src="Docs/screenshots/weather.png" width="240"> |
| Đọc thư theo trang: `<MENU` · `PRE` · `NEXT` | Mặt đồng hồ kim + giờ số, ngày tháng | Nhiệt độ, độ ẩm, gió, áp suất, dự báo 4 ngày |

| Tetris | Wi-Fi | Cài Wi-Fi (SETUP) |
|:---:|:---:|:---:|
| <img src="Docs/screenshots/tetris.png" width="240"> | <img src="Docs/screenshots/wifi.png" width="240"> | <img src="Docs/screenshots/wifi_setup.png" width="240"> |
| PREV/NEXT di chuyển, SELECT xoay, PREV+NEXT thả | Trạng thái, IP, tín hiệu, mạng đã lưu | Chọn mạng, nhập mật khẩu trên điện thoại |

| Brightness | | |
|:---:|:---:|:---:|
| <img src="Docs/screenshots/brightness.png" width="240"> | | |
| 10–100 %, lưu qua tắt nguồn | | |

> Ảnh chụp màn hình được vẽ trên máy tính bằng chính code giao diện của firmware, với dữ liệu mẫu.

## Điều khiển

Board có 3 nút: **BTN1 = PREV**, **BTN2 = SELECT**, **BTN3 = NEXT**.

| Ở đâu | PREV | SELECT | NEXT |
|---|---|---|---|
| Menu | Ô trước | Mở ô đang chọn · giữ 3 s: ngủ sâu | Ô sau |
| Images (xem ảnh) | Chọn nút bên trái | Bấm nút đang chọn (`PRE`/`NEXT` đổi ảnh, `UPDATE` vào danh sách) | Chọn nút bên phải |
| Images (danh sách / hộp chọn) | Lên | Chọn | Xuống |
| Trong app | Chọn `< Menu` / nút góc phải | Bấm nút đang chọn · giữ 3 s: về menu | như PREV |
| Letter | Chọn nút bên trái | Bấm nút đang chọn | Chọn nút bên phải |
| Tetris | Sang trái | Xoay (hết ván: chơi lại) | Sang phải · PREV+NEXT: thả rơi |
| Brightness | Tối hơn | Về menu | Sáng hơn |
| Đang ngủ | Đánh thức | Đánh thức | Đánh thức |

## Dùng với điện thoại

1. **Gửi ảnh:** trên board vào **Images → UPDATE**, chọn vị trí (1–10) rồi chọn **Replace** (vị trí trống: **Add**). **Cài Wi-Fi:** vào **Wi-Fi → SETUP**. Board phát Wi-Fi `SOUVENIR`, mật khẩu `12345678`.
2. Quét **QR 1** để điện thoại vào Wi-Fi của board, rồi quét **QR 2** để mở trang web.
3. **Gửi ảnh** (`192.168.4.1`): trang cho biết vị trí đang chờ. **Nhập tên ảnh** (bắt buộc, có dấu được, tối đa 31 byte), chọn ảnh rồi Send. Ảnh được thu nhỏ chất lượng cao về 240×320 ngay trên điện thoại (tùy chọn *Fill* cắt cho kín màn, *Sharpen* làm nét, dither RGB565). Lưu xong, board quay về danh sách.
4. **Cài Wi-Fi** (`192.168.4.1/wifi`): quét mạng, Join, nhập mật khẩu, quên mạng cũ.

## Phần cứng

| Khối | Linh kiện |
|---|---|
| MCU | ESP32-WROOM-32 (flash 4 MB) |
| Màn hình | ER-TFT022-1, 2.2" TFT 240×320, ILI9341, SPI 4 dây, đèn nền qua MOSFET AO3400A |
| Nguồn | LiPo 800 mAh · sạc TP4056 qua Micro-USB · LDO RT9013-33 |
| Giao tiếp | 3 nút (kéo lên 4.7k + tụ 0.1 µF) · LED xanh dương · UART J3 để nạp code + nút EN/BOOT |

| Chức năng | GPIO |
|---|---|
| LCD SCK / MOSI / CS / D/C / RESET | IO18 / IO23 / IO5 / IO21 / IO22 |
| Đèn nền PWM | IO4 |
| BTN1 / BTN2 / BTN3 | IO32 / IO33 / IO25 |
| LED | IO14 |
| Đo pin / USB / đang sạc / sạc đầy | IO34 / IO39 / IO35 / IO36 |

Schematic và sơ đồ khối nằm trong [`Docs/`](Docs/).

## Build & nạp

Cần **ESP-IDF v6.0**. Lần build đầu cần Internet để tải `espressif/cjson`.

```powershell
. C:\esp\v6.0.3\esp-idf\export.ps1
cd Src
idf.py set-target esp32          # chỉ lần đầu
idf.py -p COM19 -b 115200 flash monitor
```

Board không có mạch tự reset. Để vào chế độ nạp: giữ **BOOT (SW4)**, nhấn **EN (SW3)**, rồi thả BOOT. Nạp xong nhấn EN một lần để chạy firmware.

## Cấu trúc

```
FW_ESP32_Souvenir/
├── Docs/                  Schematic, sơ đồ khối, ảnh chụp màn hình
├── Ref/                   Datasheet màn hình
└── Src/                   Firmware ESP-IDF (chi tiết: Src/README.md)
    ├── main/              Vòng lặp UI, menu, các app, nguồn và ngủ sâu
    │   └── apps/          images, letter, clock, weather, tetris, wifi, brightness
    ├── components/
    │   ├── ili9341/       Driver màn SPI + DMA + PWM đèn nền
    │   ├── buttons/       3 nút: nhấn ngắn, giữ 3 s, PREV+NEXT
    │   ├── wifi_manager/  Kết nối Wi-Fi, mạng đã lưu, SNTP, thời tiết
    │   └── web_portal/    Wi-Fi riêng của board + trang web gửi ảnh / cài Wi-Fi
    └── tools/             Sinh font + icon (gen_ui_assets.py)
```

## Tùy chỉnh nhanh

| Muốn đổi | Sửa ở |
|---|---|
| Nội dung thư | `Src/main/apps/letter_content.h` (mỗi chuỗi là một trang) |
| Thành phố thời tiết | `WEATHER_CITY/LAT/LON` trong `Src/components/wifi_manager/weather.h` |
| Múi giờ | `WIFI_APP_TIMEZONE` trong `Src/components/wifi_manager/wifi_app.h` |
| Tên / mật khẩu Wi-Fi của board | `PORTAL_SSID/PASS` trong `Src/components/web_portal/include/web_portal.h` |
| Thời gian tự ngủ | `AUTO_SLEEP_S` trong `Src/main/main.c` |
| Tốc độ SPI màn | `LCD_SPI_HZ` trong `Src/main/board_pins.h` |
