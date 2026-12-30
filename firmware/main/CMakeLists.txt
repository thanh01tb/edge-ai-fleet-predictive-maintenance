idf_component_register(
    SRCS "main.c" "spectrum.c" "fan.c"
    INCLUDE_DIRS "."
    REQUIRES adxl345 sample_ring esp_driver_gpio esp_timer esp_psram esp_partition esp_driver_ledc esp_driver_pcnt 
)
