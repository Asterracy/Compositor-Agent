#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// Top-left, packed, premultiplied RGBA float. The caller owns every buffer.
typedef struct { float *data; int32_t w, h; } CPImage;
typedef struct {
    int32_t kind, channel, level;
    float a, b, c, d; // split endpoints, gradient endpoints or center/radii
    float angle, inner;
} CPRange;
void cp_select(CPImage input, CPRange range, float *mask);
void cp_combine(float *left, const float *right, size_t count, int32_t mode);

#ifdef __cplusplus
}
#endif
