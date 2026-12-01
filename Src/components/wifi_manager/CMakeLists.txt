idf_component_register(SRCS "wifi_app.c" "wifi_saved.c" "weather.c" "weather_parse.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_wifi esp_netif esp_event esp_timer nvs_flash esp_http_client esp-tls freertos)
