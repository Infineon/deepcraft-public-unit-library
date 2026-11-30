#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "irfft_pocketfft_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../../libfft/pocketfft_f32.c:pfft_rfft_f32"
// input array  (shape = output.shape.replace(axis, d1/2+1).insert(0,2))
// output array (any shape >= 1D, real-valued)
// d0 = output.shape.step(axis)
// d1 = output.shape.size(axis) = N, any size >= 1
// d2 = output.shape.slot(axis)
// plan_mem: static, zero-initialised; scratch_mem: per call; sizes in floats
static inline void irfft_pocketfft_f32(
    const float* restrict input,
    float* restrict output,
    int d0, int d1, int d2,
    float* restrict plan_mem, int plan_size,
    float* restrict scratch_mem, int scratch_size,
    float* restrict temp_a)
{
    int n_bins = d1 / 2 + 1;
    int step = d0 * 2;
    int a_in = n_bins * step;
    int a_out = d0 * d1;
    float scale = 1.0f / (float)d1;

    for (int k = 0; k < d2; k++)
    {
        for (int i = 0; i < d0; i++)
        {
            int base = k * a_in + 2 * i;

            // halfcomplex order: r0, r1, i1, r2, i2, ..., r(n/2) last when n is even.
            // Like numpy.fft.irfft, the imaginary parts of bin 0 and bin n/2 are ignored.
            temp_a[0] = input[base];
            for (int b = 1; 2 * b < d1; b++)
            {
                temp_a[2 * b - 1] = input[base + b * step];
                temp_a[2 * b] = input[base + b * step + 1];
            }
            if (d1 % 2 == 0 && d1 > 1)
            {
                temp_a[d1 - 1] = input[base + (d1 / 2) * step];
            }

            int status = pfft_rfft_f32(temp_a, (size_t)d1, 0, scale,
                plan_mem, (size_t)plan_size * sizeof(float),
                scratch_mem, (size_t)scratch_size * sizeof(float));

            int base_out = k * a_out + i;
            for (int j = 0; j < d1; j++)
            {
                output[base_out + j * d0] = status == 0 ? temp_a[j] : NAN;
            }
        }
    }
}

#pragma IMAGINET_FRAGMENT_END
