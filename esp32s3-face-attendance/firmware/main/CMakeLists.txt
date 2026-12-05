idf_component_register(
    SRCS "app_main.cpp" "camera.cpp" "frame_hub.cpp" "face_store.cpp" "face_engine.cpp" "rfid.cpp"
         "status.cpp" "wifi.cpp" "web_view.cpp" "gfx.cpp" "tft.cpp" "sheets.cpp" "wall_clock.cpp" "sdcard.cpp"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "web/index.html"
    REQUIRES console driver fatfs wear_levelling esp_timer esp_http_server esp_http_client esp_wifi esp_netif
             esp_event nvs_flash esp_lcd mbedtls esp-tls sdmmc)
