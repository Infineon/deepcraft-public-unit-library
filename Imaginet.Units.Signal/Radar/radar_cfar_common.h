#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "radar_cfar_common"
#define RADAR_CFAR_MAX_TARGETS 16

// The strongest detections so far, strongest first.
typedef struct radar_cfar_targets
{
    int count;
    int cell[RADAR_CFAR_MAX_TARGETS];
    float power[RADAR_CFAR_MAX_TARGETS];
} radar_cfar_targets;

static void radar_cfar_keep_strongest(radar_cfar_targets* targets, int max_targets, int cell, float power)
{
    int count = targets->count;
    if (count == max_targets)
    {
        if (power <= targets->power[count - 1])
            return;
        count--;
    }

    int position = count;
    while (position > 0 && targets->power[position - 1] < power)
    {
        targets->power[position] = targets->power[position - 1];
        targets->cell[position] = targets->cell[position - 1];
        position--;
    }

    targets->power[position] = power;
    targets->cell[position] = cell;
    targets->count = count + 1;
}

// Adds second * conj(first) for one cell; first and second point at [re, im] pairs.
static void radar_accumulate_cross(const float* first, const float* second, float* cross_re, float* cross_im)
{
    *cross_re += second[0] * first[0] + second[1] * first[1];
    *cross_im += second[1] * first[0] - second[0] * first[1];
}

// Angle of arrival in degrees from the summed cross product second * conj(first).
// Positive when the wave reaches the second antenna with a leading phase:
// phase(second) - phase(first) = 2 * pi * spacing * sin(angle).
// The offset is applied to the phase, not the angle: a straight-ahead target then reads exactly 0,
// and a board's phase error large enough to wrap still gives the right angle at the edges.
static float radar_angle_of_arrival_deg(float cross_re, float cross_im, float spacing_wavelengths, float offset_deg)
{
    if (cross_re == 0.0f && cross_im == 0.0f)
        return 0.0f;

    const float two_pi_spacing = 6.28318530718f * spacing_wavelengths;
    float phase = atan2f(cross_im, cross_re) + two_pi_spacing * sinf(offset_deg * 0.0174532925199f);
    while (phase > 3.14159265359f)
        phase -= 6.28318530718f;
    while (phase < -3.14159265359f)
        phase += 6.28318530718f;

    float s = phase / two_pi_spacing;
    if (s > 1.0f)
        s = 1.0f;
    if (s < -1.0f)
        s = -1.0f;

    return asinf(s) * 57.2957795131f;
}

// Remove Stationary keeps a running average of the input cube after a 16-byte header, so the
// average stays aligned. The header holds whether the average has been seeded yet.
#define RADAR_STATIONARY_HEADER_BYTES 16

static void radar_stationary_reset(void* state)
{
    *(int*)state = 0;
}

// Returns the input minus its running average, and updates the average by alpha of the
// difference. The first frame after a reset seeds the average and returns all zeros.
static const float* radar_remove_stationary(const float* input, float* residual, void* state, int count, float alpha)
{
    int* seeded = (int*)state;
    float* average = (float*)((char*)state + RADAR_STATIONARY_HEADER_BYTES);

    if (!*seeded)
    {
        for (int i = 0; i < count; i++)
        {
            average[i] = input[i];
            residual[i] = 0.0f;
        }
        *seeded = 1;
        return residual;
    }

    for (int i = 0; i < count; i++)
    {
        float difference = input[i] - average[i];
        residual[i] = difference;
        average[i] += alpha * difference;
    }
    return residual;
}
#pragma IMAGINET_FRAGMENT_END
