#pragma once 
#include "esp_err.h"

esp_err_t fan_init(int pin_pwm, int pin_tach);

esp_err_t fan_set_duty(float percent);

int fan_take_pulses(void);