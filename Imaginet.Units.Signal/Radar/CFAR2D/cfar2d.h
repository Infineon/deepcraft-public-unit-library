#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "cfar_2d_reset"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../radar_cfar_common.h:radar_cfar_common"
static inline void cfar_2d_reset(void* state)
{
    radar_stationary_reset(state);
}
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "cfar_2d_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../radar_cfar_common.h:radar_cfar_common"
// input:  complex range-Doppler cube [chirps, range_bins, antennas, 2]
// output: [num_targets, columns]; each row is range bin, signed Doppler bin, power in dB,
//         then azimuth and elevation in degrees when enabled. Rows without a target are 0; a real target never has range bin 0.
// power:  scratch [chirps * range_bins]
// residual, state: Remove Stationary scratch [input size] and running average; unused when off
// Antenna indices of -1 turn that angle off.
static inline void cfar_2d_f32(
    const float* restrict input,
    float* restrict output,
    float* restrict power,
    float* restrict residual,
    void* restrict state,
    int chirps, int range_bins, int antennas,
    int remove_stationary, float stationary_alpha,
    int num_targets, float threshold_db,
    int reference_range, int guard_range, int reference_doppler, int guard_doppler,
    int min_range_bin,
    int azimuth_first, int azimuth_second, int elevation_first, int elevation_second,
    float spacing_wavelengths, float azimuth_offset_deg, float elevation_offset_deg)
{
    int cells = chirps * range_bins;
    const float* cube = remove_stationary
        ? radar_remove_stationary(input, residual, state, cells * antennas * 2, stationary_alpha)
        : input;

    for (int cell = 0; cell < cells; cell++)
    {
        const float* x = cube + cell * antennas * 2;
        float sum = 0.0f;
        for (int a = 0; a < antennas; a++)
            sum += x[2 * a] * x[2 * a] + x[2 * a + 1] * x[2 * a + 1];
        power[cell] = sum;
    }

    float threshold_factor = powf(10.0f, threshold_db / 10.0f);
    int reach_doppler = guard_doppler + reference_doppler;
    int reach_range = guard_range + reference_range;
    radar_cfar_targets targets = { 0 };

    for (int d = 0; d < chirps; d++)
    {
        for (int r = min_range_bin; r < range_bins; r++)
        {
            int cell = d * range_bins + r;
            float p = power[cell];

            // One detection per target: the cell must beat its neighbours. Doppler wraps
            // around; equal powers go to the lower cell index so a plateau gives one peak.
            int is_peak = 1;
            for (int dd = -1; dd <= 1 && is_peak; dd++)
            {
                int nd = (d + dd + chirps) % chirps;
                for (int dr = -1; dr <= 1; dr++)
                {
                    int nr = r + dr;
                    if (nr < min_range_bin || nr >= range_bins)
                        continue;
                    int neighbour = nd * range_bins + nr;
                    if (neighbour == cell)
                        continue;
                    float q = power[neighbour];
                    if (q > p || (q == p && neighbour < cell))
                    {
                        is_peak = 0;
                        break;
                    }
                }
            }
            if (!is_peak)
                continue;

            float noise_sum = 0.0f;
            int noise_count = 0;
            for (int dd = -reach_doppler; dd <= reach_doppler; dd++)
            {
                int nd = ((d + dd) % chirps + chirps) % chirps;
                int in_doppler_guard = dd >= -guard_doppler && dd <= guard_doppler;
                for (int dr = -reach_range; dr <= reach_range; dr++)
                {
                    if (in_doppler_guard && dr >= -guard_range && dr <= guard_range)
                        continue;
                    int nr = r + dr;
                    if (nr < min_range_bin || nr >= range_bins)
                        continue;
                    noise_sum += power[nd * range_bins + nr];
                    noise_count++;
                }
            }
            if (noise_count == 0)
                continue;

            if (p > threshold_factor * noise_sum / (float)noise_count)
                radar_cfar_keep_strongest(&targets, num_targets, cell, p);
        }
    }

    int columns = 3 + (azimuth_first >= 0) + (elevation_first >= 0);
    for (int t = 0; t < num_targets; t++)
    {
        float* row = output + t * columns;
        if (t >= targets.count)
        {
            for (int c = 0; c < columns; c++)
                row[c] = 0.0f;
            continue;
        }

        int cell = targets.cell[t];
        int d = cell / range_bins;
        int r = cell % range_bins;
        const float* x = cube + cell * antennas * 2;

        row[0] = (float)r;
        row[1] = (float)(d < (chirps + 1) / 2 ? d : d - chirps);
        row[2] = 10.0f * log10f(targets.power[t]);

        int c = 3;
        if (azimuth_first >= 0)
        {
            float cross_re = 0.0f, cross_im = 0.0f;
            radar_accumulate_cross(x + 2 * azimuth_first, x + 2 * azimuth_second, &cross_re, &cross_im);
            row[c++] = radar_angle_of_arrival_deg(cross_re, cross_im, spacing_wavelengths, azimuth_offset_deg);
        }
        if (elevation_first >= 0)
        {
            float cross_re = 0.0f, cross_im = 0.0f;
            radar_accumulate_cross(x + 2 * elevation_first, x + 2 * elevation_second, &cross_re, &cross_im);
            row[c++] = radar_angle_of_arrival_deg(cross_re, cross_im, spacing_wavelengths, elevation_offset_deg);
        }
    }
}
#pragma IMAGINET_FRAGMENT_END
