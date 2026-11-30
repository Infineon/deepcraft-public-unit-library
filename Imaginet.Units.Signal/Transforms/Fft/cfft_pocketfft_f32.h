#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "cfft_pocketfft_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../../libfft/pocketfft_f32.c:pfft_cfft_f32"
// input array (any shape >= 2D, axis 0 holds [real, imaginary])
// output array (shape = input.shape)
// d0 = input.shape.step(axis)
// d1 = input.shape.size(axis), any size >= 1
// d2 = input.shape.slot(axis)
// plan_mem: static, zero-initialised; scratch_mem: per call; sizes in floats
static inline void cfft_pocketfft_f32(
    const float* restrict input,
    float* restrict output,
    int d0, int d1, int d2,
    float* restrict plan_mem, int plan_size,
    float* restrict scratch_mem, int scratch_size,
    float* restrict temp_a)
{
    int d3 = d0 * d1;

    for (int k = 0; k < d2; k++)
    {
        int dk = k * d3;
        for (int i = 0; i < d0; i += 2)
        {
            for (int j = 0; j < d1; j++)
            {
                temp_a[2 * j] = input[dk + j * d0 + i];
                temp_a[2 * j + 1] = input[dk + j * d0 + i + 1];
            }

            int status = pfft_cfft_f32(temp_a, (size_t)d1, 1, 1.0f,
                plan_mem, (size_t)plan_size * sizeof(float),
                scratch_mem, (size_t)scratch_size * sizeof(float));

            for (int j = 0; j < d1; j++)
            {
                output[dk + j * d0 + i] = status == 0 ? temp_a[2 * j] : NAN;
                output[dk + j * d0 + i + 1] = status == 0 ? temp_a[2 * j + 1] : NAN;
            }
        }
    }
}

#pragma IMAGINET_FRAGMENT_END
