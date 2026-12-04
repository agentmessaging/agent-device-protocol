idf_component_register(SRCS "eyes.c" "draw.c" "expressions.c" "icons.c" "text.c" "font.c" "motion.c"
                       INCLUDE_DIRS "."
                       PRIV_REQUIRES esp_lcd esp_driver_spi esp_driver_gpio esp_driver_uart esp_timer)
