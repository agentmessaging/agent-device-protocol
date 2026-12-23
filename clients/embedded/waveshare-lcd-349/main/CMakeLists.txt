# This device's own hardware: device.c, face.c, check.c. The rest is shared with the other devices
set(shared "../../esp32/main")
set(eyes "../../esp32-eyes/main")
set(srcs "device.c" "face.c" "check.c")
foreach(f main adp nets networks board_sign board_audio vad board_eyes board_debug)
  list(APPEND srcs "${shared}/${f}.c")
endforeach()
foreach(f eyes draw expressions icons text font motion picture fire)
  list(APPEND srcs "${eyes}/${f}.c")
endforeach()
set(embed "${eyes}/showcase.jpg")
if(CONFIG_ADP_LISTEN)
  if(NOT EXISTS "${CONFIG_ADP_WAKE_MODEL}")
    message(FATAL_ERROR "ADP_LISTEN needs ADP_WAKE_MODEL, the path to a .tflite model")
  endif()
  list(APPEND srcs "${shared}/wake.cc")
  configure_file("${CONFIG_ADP_WAKE_MODEL}" "${CMAKE_CURRENT_BINARY_DIR}/wake_model.tflite" COPYONLY)
  list(APPEND embed "${CMAKE_CURRENT_BINARY_DIR}/wake_model.tflite")
endif()
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "." "${shared}" "${eyes}"
                       PRIV_REQUIRES nvs_flash esp_wifi esp_netif esp_event esp_timer esp_driver_i2s esp_driver_i2c esp_driver_spi
                                     esp_driver_gpio esp_driver_usb_serial_jtag esp_lcd esp_psram spi_flash lwip mbedtls
                                     esp_https_ota app_update esp_app_format protocomm espressif__network_provisioning
                                     espressif__esp-tflite-micro esphome__esp-micro-speech-features
                                     espressif__esp_lcd_axs15231b espressif__esp_codec_dev
                       EMBED_FILES ${embed})
# display.video carries up to 1 MiB of MJPEG: about 1.9 MB as a signed frame (in PSRAM)
target_compile_definitions(${COMPONENT_LIB} PRIVATE ADP_MAX_FRAME=2100000)
