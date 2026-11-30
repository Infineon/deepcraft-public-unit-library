#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "rfft_pocketfft_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../../libfft/pocketfft_f32.c:pfft_rfft_f32"
// input array (any shape >= 1D)
// output array (shape = input.shape.replace(axis, d1/2+1).insert(0,2))
// d0 = input.shape.step(axis)
// d1 = input.shape.size(axis), any size >= 1
// d2 = input.shape.slot(axis)
// plan_mem: static, zero-initialised; scratch_mem: per call; sizes in floats
static inline void rfft_pocketfft_f32(
    const float* restrict input,
    float* restrict output,
    int d0, int d1, int d2,
    float* restrict plan_mem, int plan_size,
    float* restrict scratch_mem, int scratch_size,
    float* restrict temp_a)
{
    int d3 = d0 * d1;
    int n_out = d1 / 2 + 1;

    for (int k = 0; k < d2; k++)
    {
        int dk = k * d3;
        int dm = k * 2 * n_out * d0;
        for (int i = 0; i < d0; i++)
        {
            for (int j = 0; j < d1; j++)
            {
                temp_a[j] = input[dk + j * d0 + i];
            }

            int status = pfft_rfft_f32(temp_a, (size_t)d1, 1, 1.0f,
                plan_mem, (size_t)plan_size * sizeof(float),
                scratch_mem, (size_t)scratch_size * sizeof(float));

            // halfcomplex order: r0, r1, i1, r2, i2, ..., r(n/2) last when n is even
            for (int b = 0; b < n_out; b++)
            {
                int index = dm + 2 * b * d0 + 2 * i;
                if (status != 0)
                {
                    output[index] = NAN;
                    output[index + 1] = NAN;
                }
                else if (b == 0)
                {
                    output[index] = temp_a[0];
                    output[index + 1] = 0.0f;
                }
                else if (2 * b == d1)
                {
                    output[index] = temp_a[d1 - 1];
                    output[index + 1] = 0.0f;
                }
                else
                {
                    output[index] = temp_a[2 * b - 1];
                    output[index + 1] = temp_a[2 * b];
                }
            }
        }
    }
}

#pragma IMAGINET_FRAGMENT_END
