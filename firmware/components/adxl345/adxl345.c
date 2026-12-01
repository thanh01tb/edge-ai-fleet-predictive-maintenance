#include "adxl345.h"

#include <string.h>
#include "esp_log.h"
#include "esp_rom_sys.h"

static const char *TAG = "adxl345";

/* Register map (datasheet Rev. G, table 19) */
#define REG_DEVID        0x00
#define REG_BW_RATE      0x2C
#define REG_POWER_CTL    0x2D
#define REG_INT_ENABLE   0x2E
#define REG_INT_MAP      0x2F
#define REG_INT_SOURCE   0x30
#define REG_DATA_FORMAT  0x31
#define REG_DATAX0       0x32
#define REG_FIFO_CTL     0x38
#define REG_FIFO_STATUS  0x39

/* SPI address byte flags */
#define SPI_READ         0x80
#define SPI_MULTIBYTE    0x40

/* Field values */
#define BW_RATE_1600HZ       0x0E
#define POWER_CTL_MEASURE    0x08
#define DATA_FORMAT_FULLRES  0x08
#define DATA_FORMAT_RANGE_4G 0x01
#define INT_WATERMARK        0x02
#define FIFO_MODE_BYPASS     0x00
#define FIFO_MODE_STREAM     0x80

static spi_device_handle_t s_dev;
static uint8_t s_watermark = 16;

esp_err_t adxl345_write_reg(uint8_t reg, uint8_t value)
{
    spi_transaction_t t = {
        .flags = SPI_TRANS_USE_TXDATA,
        .length = 16,
        .tx_data = { reg & 0x3F, value },
    };
    return spi_device_polling_transmit(s_dev, &t);
}

esp_err_t adxl345_read_regs(uint8_t reg, uint8_t *buf, size_t len)
{
    /* 1 address byte + up to 7 data bytes is all we ever need */
    if (len == 0 || len > 7) {
        return ESP_ERR_INVALID_ARG;
    }
    uint8_t tx[8] = {0};
    uint8_t rx[8] = {0};
    tx[0] = (reg & 0x3F) | SPI_READ | (len > 1 ? SPI_MULTIBYTE : 0);

    spi_transaction_t t = {
        .length = (len + 1) * 8,
        .tx_buffer = tx,
        .rx_buffer = rx,
    };
    esp_err_t err = spi_device_polling_transmit(s_dev, &t);
    if (err == ESP_OK) {
        memcpy(buf, &rx[1], len);
    }
    return err;
}

esp_err_t adxl345_read_devid(uint8_t *devid)
{
    return adxl345_read_regs(REG_DEVID, devid, 1);
}

esp_err_t adxl345_init(const adxl345_config_t *cfg)
{
    spi_bus_config_t bus = {
        .mosi_io_num = cfg->pin_mosi,
        .miso_io_num = cfg->pin_miso,
        .sclk_io_num = cfg->pin_sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64,
    };
    /* Transfers are <= 8 bytes, so no DMA needed */
    esp_err_t err = spi_bus_initialize(cfg->host, &bus, SPI_DMA_DISABLED);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
        return err;
    }

    spi_device_interface_config_t dev = {
        .mode = 3,                      /* CPOL=1, CPHA=1 */
        .clock_speed_hz = cfg->clock_hz,
        .spics_io_num = cfg->pin_cs,
        .queue_size = 2,
        .cs_ena_pretrans = 1,
        .cs_ena_posttrans = 1,
    };
    err = spi_bus_add_device(cfg->host, &dev, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %s", esp_err_to_name(err));
        return err;
    }

    if (cfg->fifo_watermark >= 1 && cfg->fifo_watermark <= 31) {
        s_watermark = cfg->fifo_watermark;
    }

    uint8_t id = 0;
    err = adxl345_read_devid(&id);
    if (err != ESP_OK) {
        return err;
    }
    if (id != ADXL345_DEVID_EXPECTED) {
        ESP_LOGE(TAG, "DEVID = 0x%02X, expected 0xE5. Check: VCC on 3V3, CS wiring, "
                      "SDO->MISO, SDA->MOSI, SCL->SCLK, common GND. "
                      "0x00/0xFF usually means MISO not connected or no power.", id);
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "ADXL345 found (DEVID 0x%02X) @ %d Hz SPI", id, cfg->clock_hz);
    return ESP_OK;
}

esp_err_t adxl345_start_stream(void)
{
    esp_err_t err;
    /* Standby while configuring */
    if ((err = adxl345_write_reg(REG_POWER_CTL, 0x00)) != ESP_OK) return err;
    /* INT active high (INT_INVERT=0), 4-wire SPI (SPI=0), full-res, +-4 g */
    if ((err = adxl345_write_reg(REG_DATA_FORMAT, DATA_FORMAT_FULLRES | DATA_FORMAT_RANGE_4G)) != ESP_OK) return err;
    if ((err = adxl345_write_reg(REG_BW_RATE, BW_RATE_1600HZ)) != ESP_OK) return err;
    /* Bypass first to flush, then stream with watermark */
    if ((err = adxl345_write_reg(REG_FIFO_CTL, FIFO_MODE_BYPASS)) != ESP_OK) return err;
    if ((err = adxl345_write_reg(REG_FIFO_CTL, FIFO_MODE_STREAM | (s_watermark & 0x1F))) != ESP_OK) return err;
    /* All interrupts -> INT1, enable only watermark */
    if ((err = adxl345_write_reg(REG_INT_MAP, 0x00)) != ESP_OK) return err;
    if ((err = adxl345_write_reg(REG_INT_ENABLE, INT_WATERMARK)) != ESP_OK) return err;
    /* Start measuring */
    if ((err = adxl345_write_reg(REG_POWER_CTL, POWER_CTL_MEASURE)) != ESP_OK) return err;

    /* Read back to catch silent wiring problems (MOSI not connected, etc.) */
    uint8_t bw = 0, fmt = 0, fifo = 0;
    adxl345_read_regs(REG_BW_RATE, &bw, 1);
    adxl345_read_regs(REG_DATA_FORMAT, &fmt, 1);
    adxl345_read_regs(REG_FIFO_CTL, &fifo, 1);
    ESP_LOGI(TAG, "BW_RATE=0x%02X DATA_FORMAT=0x%02X FIFO_CTL=0x%02X", bw, fmt, fifo);
    if ((bw & 0x0F) != BW_RATE_1600HZ || (fmt & 0x0B) != (DATA_FORMAT_FULLRES | DATA_FORMAT_RANGE_4G)) {
        ESP_LOGE(TAG, "Register read-back mismatch: MOSI (SDA pin) is probably not connected");
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

esp_err_t adxl345_fifo_entries(uint8_t *entries)
{
    uint8_t status = 0;
    esp_err_t err = adxl345_read_regs(REG_FIFO_STATUS, &status, 1);
    *entries = status & 0x3F;
    return err;
}

int adxl345_read_fifo(adxl345_sample_t *out, int max_samples)
{
    uint8_t entries = 0;
    if (adxl345_fifo_entries(&entries) != ESP_OK) {
        return -1;
    }
    int n = entries < max_samples ? entries : max_samples;
    uint8_t raw[6];
    for (int i = 0; i < n; i++) {
        /* One 6-byte burst per FIFO entry; CS toggling between bursts pops the FIFO.
         * Datasheet needs >= 5 us between the end of one read and the next:
         * SPI driver overhead already exceeds that, the delay is a safety margin. */
        if (adxl345_read_regs(REG_DATAX0, raw, 6) != ESP_OK) {
            return -1;
        }
        out[i].x = (int16_t)((raw[1] << 8) | raw[0]);
        out[i].y = (int16_t)((raw[3] << 8) | raw[2]);
        out[i].z = (int16_t)((raw[5] << 8) | raw[4]);
        esp_rom_delay_us(5);
    }
    return n;
}
