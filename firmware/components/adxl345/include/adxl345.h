#pragma once
/*
 * Minimal ADXL345 driver over SPI with FIFO stream mode.
 *
 * SPI wiring is chosen in menuconfig (Edge AI node -> ADXL345 SPI wiring):
 *   - 4-wire (default): SDA = MOSI, SDO = MISO
 *   - 3-wire          : SDA bidirectional, SDO unused (pin_miso is ignored)
 *
 * Fixed configuration for this project:
 *   - Output data rate 1600 Hz
 *   - Range +-4 g, full resolution (3.9 mg/LSB)
 *   - FIFO in stream mode, watermark interrupt routed to INT1 (active high)
 */
#include <stdint.h>
#include "esp_err.h"
#include "driver/spi_master.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ADXL345_DEVID_EXPECTED  0xE5
#define ADXL345_MG_PER_LSB      3.9f   /* full resolution, nominal */
#define ADXL345_FIFO_DEPTH      32
#define ADXL345_ODR_HZ          1600

typedef struct {
    int16_t x;
    int16_t y;
    int16_t z;
} adxl345_sample_t;

typedef struct {
    spi_host_device_t host;
    int pin_mosi;
    int pin_miso;         /* ignored in 3-wire mode */
    int pin_sclk;
    int pin_cs;
    int clock_hz;         /* ADXL345 max is 5 MHz; >= 2 MHz recommended at 1600 Hz ODR */
    uint8_t fifo_watermark; /* 1..31 samples */
} adxl345_config_t;

/* Initialise the SPI bus + device and check DEVID. Returns ESP_ERR_NOT_FOUND on wrong DEVID. */
esp_err_t adxl345_init(const adxl345_config_t *cfg);

/* Read the DEVID register (should be 0xE5). */
esp_err_t adxl345_read_devid(uint8_t *devid);

/* Put the sensor in 1600 Hz / +-4 g / FIFO stream mode and start measuring. */
esp_err_t adxl345_start_stream(void);

/* Number of samples currently waiting in the FIFO (0..33). */
esp_err_t adxl345_fifo_entries(uint8_t *entries);

/*
 * Drain up to max_samples from the FIFO into out[].
 * Returns the number of samples read (>= 0), or -1 on SPI error.
 */
int adxl345_read_fifo(adxl345_sample_t *out, int max_samples);

/* Low-level register access, exposed for debugging. */
esp_err_t adxl345_write_reg(uint8_t reg, uint8_t value);
esp_err_t adxl345_read_regs(uint8_t reg, uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
