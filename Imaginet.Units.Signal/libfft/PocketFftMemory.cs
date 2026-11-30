using System;

namespace Imaginet.Units.Signal;

/// <summary>
/// Buffer sizes, in floats, for the plan and scratch memory of pocketfft_f32.c.
/// Mirrors the C planner's choice between a mixed-radix plan and Bluestein, so smooth
/// lengths do not pay for Bluestein's padded buffers. Bounds were measured for every
/// length from 1 to 4096 on a 64-bit build, which has the largest plan structs.
/// </summary>
public static class PocketFftMemory
{
    private const int HeaderAndAlignmentFloats = 256;
    private const int ScratchAlignmentFloats = 16;

    public static int PlanFloats(int length, bool real)
    {
        int n2 = UsesBluestein(length, real) ? BluesteinSize(length) : 0;
        return 2 * length + 4 * n2 + HeaderAndAlignmentFloats;
    }

    public static int ScratchFloats(int length, bool real)
    {
        if (UsesBluestein(length, real))
            return 2 * length + 4 * BluesteinSize(length) + ScratchAlignmentFloats;

        // A complex plan holds a whole second copy of the data, plus generic-radix weights.
        return (real ? 2 : 4) * length + ScratchAlignmentFloats;
    }

    // Must match pfft_make_cfft_plan / pfft_make_rfft_plan.
    private static bool UsesBluestein(int length, bool real)
    {
        if (length < 50 || LargestPrimeFactor(length) <= Math.Sqrt(length))
            return false;

        double packCost = (real ? 0.5 : 1.0) * CostGuess(length);
        double bluesteinCost = 2 * CostGuess(BluesteinSize(length)) * 1.5;
        return bluesteinCost < packCost;
    }

    private static int BluesteinSize(int length)
    {
        int n2 = 1;
        while (n2 < 2 * length - 1)
            n2 <<= 1;
        return n2;
    }

    private static int LargestPrimeFactor(int n)
    {
        int result = 1;
        while (n % 2 == 0)
        {
            result = 2;
            n /= 2;
        }

        int limit = (int)Math.Sqrt(n + 0.01);
        for (int x = 3; x <= limit; x += 2)
        {
            while (n % x == 0)
            {
                result = x;
                n /= x;
                limit = (int)Math.Sqrt(n + 0.01);
            }
        }

        return n > 1 ? n : result;
    }

    private static double CostGuess(int n)
    {
        const double largeFactorPenalty = 1.1;
        int original = n;
        double result = 0;
        while (n % 2 == 0)
        {
            result += 2;
            n /= 2;
        }

        int limit = (int)Math.Sqrt(n + 0.01);
        for (int x = 3; x <= limit; x += 2)
        {
            while (n % x == 0)
            {
                result += x <= 5 ? x : largeFactorPenalty * x;
                n /= x;
                limit = (int)Math.Sqrt(n + 0.01);
            }
        }

        if (n > 1)
            result += n <= 5 ? n : largeFactorPenalty * n;

        return result * original;
    }
}
