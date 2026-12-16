#pragma IMAGINET_INCLUDES_BEGIN
#include <stdint.h>
#pragma IMAGINET_INCLUDES_END

#pragma IMAGINET_FRAGMENT_BEGIN "sub_scalar_a_f32"
static inline void sub_scalar_a_f32(
	const float* restrict a,
	const float* restrict b,
	int count,
	float* restrict output)
{
	const float value = *a;
	for (int i = 0; i < count; i++) {
		output[i] = value - b[i];
	}
}
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "sub_scalar_a_i8"
static inline void sub_scalar_a_i8(
	const int8_t* restrict a,
	const int8_t* restrict b,
	int count,
	int8_t* restrict output)
{
	const int8_t value = *a;
	for (int i = 0; i < count; i++) {
		output[i] = value - b[i];
	}
}
#pragma IMAGINET_FRAGMENT_END

#pragma IMAGINET_FRAGMENT_BEGIN "sub_scalar_a_i32"
static inline void sub_scalar_a_i32(
	const int32_t* restrict a,
	const int32_t* restrict b,
	int count,
	int32_t* restrict output)
{
	const int32_t value = *a;
	for (int i = 0; i < count; i++) {
		output[i] = value - b[i];
	}
}
#pragma IMAGINET_FRAGMENT_END
