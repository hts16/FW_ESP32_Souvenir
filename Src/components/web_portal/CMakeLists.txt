idf_component_register(SRCS "web_portal.c" "image_store.c"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_partition freertos
                       PRIV_REQUIRES esp_http_server esp_timer wifi_manager
                       EMBED_TXTFILES "web/index.html" "web/wifi.html")
