idf_component_register(SRCS "ili9341.c" "fonts.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_driver_spi
                       PRIV_REQUIRES esp_driver_gpio esp_driver_ledc)
