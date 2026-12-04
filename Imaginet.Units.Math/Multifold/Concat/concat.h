#pragma IMAGINET_INCLUDES_BEGIN
#include <string.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "concat"
static inline void concat(
	const void** restrict input,
	int num_input,
	const int* restrict size,
	int slot,
	void* restrict output)
{
	unsigned char* out = (unsigned char*)output;
	for (int j = 0; j < slot; j++) {
		for (int i = 0; i < num_input; i++) {
			int count = size[i];
			memcpy(out, (const unsigned char*)input[i] + (size_t)j * count, count);
			out += count;
		}
	}
}
#pragma IMAGINET_FRAGMENT_END
