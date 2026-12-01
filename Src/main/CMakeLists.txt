idf_component_register(SRCS "main.c" "menu.c" "gfx.c" "ui_font.c" "ui_assets.c" "qr.c"
                            "portal_ui.c" "power_monitor.c"
                            "apps/app_images.c" "apps/app_letter.c" "apps/app_clock.c" "apps/app_weather.c"
                            "apps/app_tetris.c" "apps/tetris.c"
                            "apps/app_wifi.c" "apps/app_brightness.c"
                       INCLUDE_DIRS "." "apps"
                       PRIV_REQUIRES ili9341 buttons wifi_manager web_portal
                                     esp_driver_gpio esp_adc esp_timer nvs_flash ulp)
