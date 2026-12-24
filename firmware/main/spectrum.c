#include <math.h>
#include "esp_dsp.h"
#include "spectrum.h"

static float s_win[SPEC_N];
static float s_win_sum = 0.0f;
static float s_buf[2 * SPEC_N] __attribute__((aligned(16)));

esp_err_t spectrum_init(void)
{
    /* Hanning window */
    esp_err_t err = dsps_fft2r_init_fc32(NULL, SPEC_N);
    if (err != ESP_OK)
    {
        return err;
    }
    s_win_sum = 0.0f;
    for (int i = 0; i < SPEC_N; i++)
    {
        s_win[i] = 0.5f * (1.0f - cosf(2.0f * (float)M_PI * i / (SPEC_N - 1)));
        s_win_sum += s_win[i];
    }
    return ESP_OK;
}

void spectrum_frame(const float *x, float *amp)
{
    float ref = x[0];
    float mean = 0.0f;
    for (int i = 0; i < SPEC_N; i++)
    {
        mean += x[i];
    }
    mean /= SPEC_N;

    for (int i = 0; i < SPEC_N; i++)
    {
        s_buf[2*i] = (x[i] - mean) * s_win[i];
        s_buf[2*i + 1] = 0.0f;
    }

    dsps_fft2r_fc32(s_buf, SPEC_N);
    dsps_bit_rev_fc32(s_buf, SPEC_N);

    for (int i = 0; i < SPEC_BINS; i++)
    {
        float re = s_buf[2*i];
        float im = s_buf[2*i + 1];
        amp[i] = 2.0f * sqrtf(re * re + im * im) / s_win_sum;
    }
}