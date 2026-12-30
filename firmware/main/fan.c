#include "driver/ledc.h"
#include "driver/pulse_cnt.h"
#include "fan.h"

#define FAN_PWM_HZ      25000
#define FAN_PWM_BITS    LEDC_TIMER_10_BIT     /* 1024 duty steps */
#define FAN_PWM_MODE    LEDC_LOW_SPEED_MODE   /* ESP32-S3 has only low-speed mode */
#define FAN_PWM_TIMER   LEDC_TIMER_0
#define FAN_PWM_CHANNEL LEDC_CHANNEL_0

static pcnt_unit_handle_t    s_unit;
static pcnt_channel_handle_t s_chan;

esp_err_t fan_init(int pin_pwm, int pin_tach)
{
    /* ---- 1. PWM output (LEDC) ---- */
    ledc_timer_config_t timer = {
        .speed_mode      = FAN_PWM_MODE,
        .duty_resolution = FAN_PWM_BITS,
        .timer_num       = FAN_PWM_TIMER,
        .freq_hz         = FAN_PWM_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer));

    ledc_channel_config_t chan = {
        .gpio_num   = pin_pwm,
        .speed_mode = FAN_PWM_MODE,
        .channel    = FAN_PWM_CHANNEL,
        .timer_sel  = FAN_PWM_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&chan));

    /* ---- 2. Tach input (PCNT): count rising edges ---- */
    pcnt_unit_config_t ucfg = {
        .low_limit  = -1,
        .high_limit = 32767,
    };
    ESP_ERROR_CHECK(pcnt_new_unit(&ucfg, &s_unit));

    pcnt_glitch_filter_config_t filter = {
        .max_glitch_ns = 1000,     /* ignore spikes shorter than 1 us */
    };
    ESP_ERROR_CHECK(pcnt_unit_set_glitch_filter(s_unit, &filter));

    pcnt_chan_config_t ccfg = {
        .edge_gpio_num  = pin_tach,
        .level_gpio_num = -1,      /* no direction pin */
    };
    ESP_ERROR_CHECK(pcnt_new_channel(s_unit, &ccfg, &s_chan));

    /* rising edge -> +1, falling edge -> do nothing */
    ESP_ERROR_CHECK(pcnt_channel_set_edge_action(s_chan,
                    PCNT_CHANNEL_EDGE_ACTION_INCREASE, PCNT_CHANNEL_EDGE_ACTION_HOLD));

    ESP_ERROR_CHECK(pcnt_unit_enable(s_unit));
    ESP_ERROR_CHECK(pcnt_unit_clear_count(s_unit));
    ESP_ERROR_CHECK(pcnt_unit_start(s_unit));
    return ESP_OK;
}

esp_err_t fan_set_duty(float percent)
{
    if (percent < 0.0f)   percent = 0.0f;
    if (percent > 100.0f) percent = 100.0f;
    uint32_t max  = (1u << FAN_PWM_BITS) - 1;          /* 1023 */
    uint32_t duty = (uint32_t)(percent * max / 100.0f);
    ESP_ERROR_CHECK(ledc_set_duty(FAN_PWM_MODE, FAN_PWM_CHANNEL, duty));
    return ledc_update_duty(FAN_PWM_MODE, FAN_PWM_CHANNEL);
}

int fan_take_pulses(void)
{
    int count = 0;
    pcnt_unit_get_count(s_unit, &count);
    pcnt_unit_clear_count(s_unit);
    return count;
}