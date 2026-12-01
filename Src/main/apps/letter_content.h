// Nội dung thư (Letter). Mỗi chuỗi là một trang, viết UTF-8 có dấu bình thường.
//  - Thêm trang: thêm một chuỗi vào mảng (nhớ dấu phẩy cuối dòng).
//  - Xuống dòng: "\n"; cách đoạn: "\n\n". Chữ tự xuống dòng theo bề ngang màn hình.
//  - Mỗi trang chứa khoảng 9 dòng; phần dư bị cắt và log cảnh báo trên UART.
//  - Hỗ trợ chữ Việt và “ ” ‘ ’ … – — •; ký tự khác (emoji...) hiện thành '?'.
#pragma once

#define LETTER_TITLE "Letter"

static const char *const k_letter_pages[] = {
    "Trang 1",
    "Trang 2",
};
