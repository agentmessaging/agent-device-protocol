idf_component_register(SRCS "eyes.c" "draw.c" "expressions.c" "icons.c" "text.c" "font.c" "motion.c" "picture.c" "fire.c"
                            "face_gc9a01.c" "link_uart.c"
                       INCLUDE_DIRS "."
                       EMBED_FILES "showcase.jpg"
                       PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_driver_uart esp_timer)
