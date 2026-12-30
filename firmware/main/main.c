/*
 * Edge AI node - week 1
 *
 * sensor_task : ADXL345 FIFO watermark IRQ -> SPI burst read -> ring buffer in PSRAM
 * stream_task : drains the ring, prints raw samples ("D,seq,x,y,z") + periodic stats
 *
 * Later weeks replace stream_task with dsp_task / infer_task / comm_task.
 */
#include <inttypes.h>
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_chip_info.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "sdkconfig.h"
//#include "esp_dsp.h"
#include "adxl345.h"
#include "sample_ring.h"
#include "spectrum.h"
#include "golden_spectrum.h"
#include "fan.h"
static const char *TAG = "node";

/* ---- Pin map (docs, section 5). Never use GPIO 26-37 on N16R8. ---- */
#define PIN_ADXL_CS 10
#define PIN_ADXL_MOSI 11 /* ADXL345 "SDA" */
#define PIN_ADXL_SCLK 12 /* ADXL345 "SCL" */
#define PIN_ADXL_MISO 13 /* ADXL345 "SDO" */
#define PIN_ADXL_INT1 9

#define RING_CAPACITY 16384 /* samples, ~10 s at 1600 Hz, 96 KB in PSRAM */
#define STATS_PERIOD_US (2 * 1000 * 1000)
#define SPEC_HOP (SPEC_N / 2) /* 75% overlap, 256 samples at 1600 Hz = 160 ms */
#define SPEC_FMIN 5.0f

_Static_assert(sizeof(sample_t) == sizeof(adxl345_sample_t), "sample layouts must match");

static sample_ring_t s_ring;
static TaskHandle_t s_sensor_task;

static float s_frame[3][SPEC_N]; /* x , y , z in g */
static float s_amp[3][SPEC_BINS]; 
static int s_fill = 0 ;
static float s_fs_hz = 1558.0f; /* ADXL345_ODR_HZ = 1600 Hz, minus SPI overhead */

/* Counters written by sensor_task, read by stream_task */
static _Atomic uint32_t s_total_samples;
static _Atomic uint32_t s_fifo_full_events; /* FIFO reached 32 -> sensor-side data loss likely */
static _Atomic uint32_t s_spi_errors;
static _Atomic uint32_t s_irq_timeouts;

static void IRAM_ATTR adxl_int1_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_sensor_task, &woken);
    portYIELD_FROM_ISR(woken);
}

static void sensor_task(void *arg)
{
    adxl345_sample_t burst[ADXL345_FIFO_DEPTH + 1];

    for (;;)
    {
        /* Watermark every ~10 ms. The 50 ms timeout guards against a missed edge:
         * if INT1 stayed high we would never see a new rising edge. */
        if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50)) == 0)
        {
            atomic_fetch_add(&s_irq_timeouts, 1);
        }

        uint8_t entries = 0;
        adxl345_fifo_entries(&entries);
        if (entries >= ADXL345_FIFO_DEPTH)
        {
            atomic_fetch_add(&s_fifo_full_events, 1);
        }

        int n = adxl345_read_fifo(burst, ADXL345_FIFO_DEPTH + 1);
        if (n < 0)
        {
            atomic_fetch_add(&s_spi_errors, 1);
            continue;
        }
        if (n > 0)
        {
            sample_ring_push(&s_ring, (const sample_t *)burst, (uint32_t)n);
            atomic_fetch_add(&s_total_samples, (uint32_t)n);
        }
    }
}

static void print_stats(uint32_t samples_now, uint32_t samples_prev, int64_t dt_us,
                        double mag_sum_g, uint32_t mag_count)
{
    double rate = (double)(samples_now - samples_prev) * 1e6 / (double)dt_us;
    if(rate > 1000.0){
        s_fs_hz = (float)rate;
    }
    double mean_g = mag_count ? mag_sum_g / mag_count : 0.0;
    ESP_LOGI(TAG, "rate=%.1f Hz |a|=%.3f g ring=%" PRIu32 " ring_overflow=%" PRIu32 " fifo_full=%" PRIu32 " spi_err=%" PRIu32 " irq_timeout=%" PRIu32 " heap_int=%u psram_free=%u",
             rate, mean_g, sample_ring_count(&s_ring),
             atomic_load(&s_ring.overflows), atomic_load(&s_fifo_full_events),
             atomic_load(&s_spi_errors), atomic_load(&s_irq_timeouts),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static int peak_bin(const float *amp, int k_min)
{
    int peak = k_min;
    for (int k = k_min + 1; k < SPEC_BINS; k++)
    {
        if (amp[k] > amp[peak])
        {
            peak = k;
        }
    }
    return peak;
}

static void dsp_push(float x, float y, float z){
    s_frame[0][s_fill] = x;
    s_frame[1][s_fill] = y;
    s_frame[2][s_fill] = z;
    s_fill++;
    if (s_fill < SPEC_N){
        return ; 
    }
    float df = s_fs_hz / (float)SPEC_N;
    int k_min = (int)ceilf(SPEC_FMIN / df);
    for (int axis = 0; axis < 3; axis++)
    {
        spectrum_frame(s_frame[axis], s_amp[axis]);
    }

    int kx = peak_bin(s_amp[0], k_min);
    int ky = peak_bin(s_amp[1], k_min);
    int kz = peak_bin(s_amp[2], k_min);
    ESP_LOGI(TAG, "FFT peak  x=%.1f Hz %.2f mg | y=%.1f Hz %.2f mg | z=%.1f Hz %.2f mg",
             kx * df, s_amp[0][kx] * 1000, ky * df, s_amp[1][ky] * 1000,
             kz * df, s_amp[2][kz] * 1000);
    for (int axis = 0; axis < 3; axis++) {
        memmove(s_frame[axis], s_frame[axis] + SPEC_HOP, (SPEC_N - SPEC_HOP) * sizeof(float));
    }
    s_fill = SPEC_N - SPEC_HOP;
    
}

static void stream_task(void *arg)
{
    sample_t chunk[64];
    char line_buf[64 * 32];
    uint32_t seq = 0;

    int64_t t_prev = esp_timer_get_time();
    uint32_t samples_prev = atomic_load(&s_total_samples);
    double mag_sum = 0.0;
    uint32_t mag_count = 0;
    const float g_per_lsb = ADXL345_MG_PER_LSB / 1000.0f;

    for (;;)
    {
        uint32_t n = sample_ring_pop(&s_ring, chunk, 64);
        if (n == 0)
        {
            vTaskDelay(pdMS_TO_TICKS(5));
        }

        size_t len = 0;
        for (uint32_t i = 0; i < n; i++)
        {
            float x = chunk[i].x * g_per_lsb;
            float y = chunk[i].y * g_per_lsb;
            float z = chunk[i].z * g_per_lsb;
            dsp_push(x, y, z);
            mag_sum += sqrtf(x * x + y * y + z * z);
            mag_count++;
#if CONFIG_NODE_STREAM_RAW
            len += (size_t)snprintf(line_buf + len, sizeof(line_buf) - len,
                                    "D,%" PRIu32 ",%d,%d,%d\n",
                                    seq, chunk[i].x, chunk[i].y, chunk[i].z);
#endif
            seq++;
        }
        if (len > 0)
        {
            fwrite(line_buf, 1, len, stdout);
            fflush(stdout);
        }

        int64_t now = esp_timer_get_time();
        if (now - t_prev >= STATS_PERIOD_US)
        {
            uint32_t samples_now = atomic_load(&s_total_samples);
            print_stats(samples_now, samples_prev, now - t_prev, mag_sum, mag_count);
            t_prev = now;
            samples_prev = samples_now;
            mag_sum = 0.0;
            mag_count = 0;
        }
    }
}

static void log_platform_info(void)
{
    esp_chip_info_t chip;
    esp_chip_info(&chip);
    ESP_LOGI(TAG, "chip rev v%d.%d, %d cores", chip.revision / 100, chip.revision % 100, chip.cores);
    ESP_LOGI(TAG, "PSRAM: %u bytes", (unsigned)esp_psram_get_size());

    const char *names[] = {"ota_0", "ota_1", "model_a", "model_b", "storage"};
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_ANY,
                                                            ESP_PARTITION_SUBTYPE_ANY, names[i]);
        if (p)
        {
            ESP_LOGI(TAG, "partition %-8s @0x%06" PRIx32 " size %" PRIu32 " KB",
                     p->label, p->address, p->size / 1024);
        }
        else
        {
            ESP_LOGW(TAG, "partition %s NOT found - check partitions.csv", names[i]);
        }
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(spectrum_init());
    static float test_x[SPEC_N];
    static float test_amp[SPEC_BINS];
    for (int i = 0; i < SPEC_N; i++)
    {
        test_x[i] = 1.0f + 0.1f * sinf(2.0f * (float)M_PI * 33 * i / SPEC_N) ;
    }
    int64_t t0 = esp_timer_get_time();
    spectrum_frame(test_x, test_amp);
    int64_t t1 = esp_timer_get_time();
    ESP_LOGI(TAG, "A2 amp[0]=%.5f amp[32]=%.5f amp[33]=%.5f amp[34]=%.5f amp[100]=%.5f  (%lld us)",
             test_amp[0], test_amp[32], test_amp[33], test_amp[34], test_amp[100], t1 - t0);
    
    spectrum_frame(golden_x, test_amp);
    float peak = 0.0f;
    float max_err = 0.0f;
    int worst = 0;
    for (int i = 0; i < SPEC_BINS; i++)
    {
        if (golden_amp[i] > peak){
            peak = golden_amp[i];
        }
        float err = fabsf(test_amp[i] - golden_amp[i]);
        if (isnan(err)||err > max_err){
            max_err = err;
            worst = i;
        }
    }
    float rel = max_err / peak;
    ESP_LOGI(TAG, "A3 golden: max_err=%.3e (bin %d) peak=%.5f rel=%.3e -> %s",
             max_err, worst, peak, rel, rel < 1e-3f ? "PASS" : "FAIL");
    ESP_LOGI(TAG, "A3 bin33: chip=%.9e  python=%.9e", test_amp[33], golden_amp[33]);
    log_platform_info();

    sample_t *storage = heap_caps_malloc(RING_CAPACITY * sizeof(sample_t), MALLOC_CAP_SPIRAM);
    if (storage == NULL)
    {
        ESP_LOGE(TAG, "PSRAM alloc failed - is CONFIG_SPIRAM_MODE_OCT set for N16R8?");
        return;
    }
    sample_ring_init(&s_ring, storage, RING_CAPACITY);

    adxl345_config_t cfg = {
        .host = SPI2_HOST,
        .pin_mosi = PIN_ADXL_MOSI,
        .pin_miso = PIN_ADXL_MISO,
        .pin_sclk = PIN_ADXL_SCLK,
        .pin_cs = PIN_ADXL_CS,
        .clock_hz = CONFIG_NODE_SPI_CLOCK_HZ,
        .fifo_watermark = CONFIG_NODE_FIFO_WATERMARK,
    };
    if (adxl345_init(&cfg) != ESP_OK)
    {
        ESP_LOGE(TAG, "ADXL345 init failed, stopping here");
        return;
    }

    /* sensor_task: highest app priority, alone on core 1 so Wi-Fi (core 0) never delays it */
    xTaskCreatePinnedToCore(sensor_task, "sensor", 4096, NULL, configMAX_PRIORITIES - 2,
                            &s_sensor_task, 1);

    gpio_config_t io = {
        .pin_bit_mask = 1ULL << PIN_ADXL_INT1,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE, /* INT1 is push-pull active-high */
        .intr_type = GPIO_INTR_POSEDGE,
    };
    ESP_ERROR_CHECK(gpio_config(&io));
    ESP_ERROR_CHECK(gpio_install_isr_service(0));
    ESP_ERROR_CHECK(gpio_isr_handler_add(PIN_ADXL_INT1, adxl_int1_isr, NULL));

    ESP_ERROR_CHECK(fan_init(4,5)); 
    const float duties[] = {0.0f, 30.0f, 50.0f};
    for (int i=0; i<3 ; i++){
        fan_set_duty(duties[i]);
        vTaskDelay(pdMS_TO_TICKS(100));
        fan_take_pulses();
        vTaskDelay(pdMS_TO_TICKS(1000));
        int p = fan_take_pulses();
        ESP_LOGI(TAG, "B loopback duty= %.0f%% -> %d pulses/s" , duties[i], p);
    }

    if (adxl345_start_stream() != ESP_OK)
    {
        ESP_LOGE(TAG, "ADXL345 stream config failed");
        return;
    }

    xTaskCreatePinnedToCore(stream_task, "stream", 8192, NULL, 2, NULL, 0);
    ESP_LOGI(TAG, "streaming at %d Hz", ADXL345_ODR_HZ);
}
