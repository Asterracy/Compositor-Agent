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

// Curves use normalized abscissas. Each table has 4097 floats including endpoints.
void cp_curve(float *out, const float *xy, int32_t n, int32_t cyclic);
void cp_curves(CPImage image, const float *tables);
void cp_matrix(CPImage image, const float *coefficients, int32_t preserveY);
void cp_grade(CPImage image, int32_t mode, const float *controls, int32_t count);
void cp_cube(CPImage image, const float *table, int32_t n, const float *domain, float strength);

#ifdef __cplusplus
}
#endif
