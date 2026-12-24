#pragma once
#include "esp_err.h"

#define  SPEC_N 1024
#define  SPEC_BINS (SPEC_N / 2)

esp_err_t spectrum_init(void);

void spectrum_frame(const float *x, float *amp); 
