if(CONFIG_EYES_BOARD_WAVESHARE_349)
  set(face "face_axs15231b.c")
else()
  set(face "face_gc9a01.c")
endif()
idf_component_register(SRCS "eyes.c" "draw.c" "expressions.c" "icons.c" "text.c" "font.c" "motion.c" "picture.c" "fire.c" ${face}
                       INCLUDE_DIRS "."
                       EMBED_FILES "showcase.jpg"
                       PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_driver_uart esp_driver_usb_serial_jtag
                                     esp_driver_i2c esp_timer)
