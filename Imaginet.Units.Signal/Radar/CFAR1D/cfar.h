#pragma IMAGINET_INCLUDES_BEGIN
#include <math.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "cfar_1d_reset"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../radar_cfar_common.h:radar_cfar_common"
static inline void cfar_1d_reset(void* state)
{
    radar_stationary_reset(state);
}
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "cfar_1d_f32"
#pragma IMAGINET_FRAGMENT_DEPENDENCY "../radar_cfar_common.h:radar_cfar_common"
// input:  complex range cube [chirps, range_bins, antennas, 2]
// output: [num_targets, columns]; each row is range bin, power in dB, then azimuth and
//         elevation in degrees when enabled. Rows without a target are 0; a real target never has range bin 0.
// power:  scratch [range_bins]
// residual, state: Remove Stationary scratch [input size] and running average; unused when off
// Power and antenna cross products are summed over chirps, so a range bin is found and
// its angle measured even when the target moves between chirps.
// Antenna indices of -1 turn that angle off.
static inline void cfar_1d_f32(
    const float* restrict input,
    float* restrict output,
    float* restrict power,
    float* restrict residual,
    void* restrict state,
    int chirps, int range_bins, int antennas,
    int remove_stationary, float stationary_alpha,
    int num_targets, float threshold_db,
    int reference_cells, int guard_cells, int min_range_bin,
    int azimuth_first, int azimuth_second, int elevation_first, int elevation_second,
    float spacing_wavelengths, float azimuth_offset_deg, float elevation_offset_deg)
{
    int chirp_step = range_bins * antennas * 2;
    const float* cube = remove_stationary
        ? radar_remove_stationary(input, residual, state, chirps * chirp_step, stationary_alpha)
        : input;

    for (int r = 0; r < range_bins; r++)
    {
        float sum = 0.0f;
        for (int c = 0; c < chirps; c++)
        {
            const float* x = cube + c * chirp_step + r * antennas * 2;
            for (int a = 0; a < antennas; a++)
                sum += x[2 * a] * x[2 * a] + x[2 * a + 1] * x[2 * a + 1];
        }
        power[r] = sum;
    }

    float threshold_factor = powf(10.0f, threshold_db / 10.0f);
    int reach = guard_cells + reference_cells;
    radar_cfar_targets targets = { 0 };

    for (int r = min_range_bin; r < range_bins; r++)
    {
        float p = power[r];

        // One detection per target; equal powers go to the lower bin.
        if (r - 1 >= min_range_bin && power[r - 1] >= p)
            continue;
        if (r + 1 < range_bins && power[r + 1] > p)
            continue;

        float noise_sum = 0.0f;
        int noise_count = 0;
        for (int dr = -reach; dr <= reach; dr++)
        {
            if (dr >= -guard_cells && dr <= guard_cells)
                continue;
            int nr = r + dr;
            if (nr < min_range_bin || nr >= range_bins)
                continue;
            noise_sum += power[nr];
            noise_count++;
        }
        if (noise_count == 0)
            continue;

        if (p > threshold_factor * noise_sum / (float)noise_count)
            radar_cfar_keep_strongest(&targets, num_targets, r, p);
    }

    int columns = 2 + (azimuth_first >= 0) + (elevation_first >= 0);
    for (int t = 0; t < num_targets; t++)
    {
        float* row = output + t * columns;
        if (t >= targets.count)
        {
            for (int c = 0; c < columns; c++)
                row[c] = 0.0f;
            continue;
        }

        int r = targets.cell[t];
        row[0] = (float)r;
        row[1] = 10.0f * log10f(targets.power[t]);

        int column = 2;
        if (azimuth_first >= 0)
        {
            float cross_re = 0.0f, cross_im = 0.0f;
            for (int c = 0; c < chirps; c++)
            {
                const float* x = cube + c * chirp_step + r * antennas * 2;
                radar_accumulate_cross(x + 2 * azimuth_first, x + 2 * azimuth_second, &cross_re, &cross_im);
            }
            row[column++] = radar_angle_of_arrival_deg(cross_re, cross_im, spacing_wavelengths, azimuth_offset_deg);
        }
        if (elevation_first >= 0)
        {
            float cross_re = 0.0f, cross_im = 0.0f;
            for (int c = 0; c < chirps; c++)
            {
                const float* x = cube + c * chirp_step + r * antennas * 2;
                radar_accumulate_cross(x + 2 * elevation_first, x + 2 * elevation_second, &cross_re, &cross_im);
            }
            row[column++] = radar_angle_of_arrival_deg(cross_re, cross_im, spacing_wavelengths, elevation_offset_deg);
        }
    }
}
#pragma IMAGINET_FRAGMENT_END
