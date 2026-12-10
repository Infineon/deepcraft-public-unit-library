#pragma IMAGINET_INCLUDES_BEGIN
import numpy as np
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "cfft"


def cfft(input, output, axis):
    # Shape input to complex array. Assumes that the right most/outer dimension is the imaginary part.
    input_complex = input.view(dtype=np.complex64)[..., 0]

    # Compute FFT
    # The complex array has no trailing [real, imaginary] dimension, so a negative axis moves one closer to the end.
    axis_complex = axis if axis >= 0 else axis + 1
    result = np.fft.fft(input_complex, axis=axis_complex)

    # Flatten complex array (e.g. complex [4,3,6] to float [4,3,6,2])
    np.stack((result.real, result.imag), axis=-1, out=output)

#pragma IMAGINET_FRAGMENT_END
