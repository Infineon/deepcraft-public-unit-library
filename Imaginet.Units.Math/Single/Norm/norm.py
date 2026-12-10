#pragma IMAGINET_INCLUDES_BEGIN
import numpy as np
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "norm"

def norm(input, axis, output):
    np.copyto(output, np.linalg.norm(input, axis=axis))
    
#pragma IMAGINET_FRAGMENT_END

