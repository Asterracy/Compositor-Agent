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

typedef struct {
    int64_t visible, red, green, blue, black, gamut, negative, superwhite;
    int64_t transitions, steps, halos, edges, chroma;
    double detail;
    float low, peak;
} CPReview;
CPReview cp_review(CPImage input, const float *toTarget, uint32_t *histogram);
void cp_scope(CPImage input, CPImage output, int32_t mode, const float *toTarget);
void cp_proof_review(CPImage input, CPImage roundTrip, const uint16_t *encoded, CPReview *stats);

typedef struct {
    float ev, offset, gamma, temperature, tint, contrast;
    float shadows, highlights, blacks, whites, saturation, vibrance;
} CPDevelop;
void cp_develop(CPImage input, CPDevelop controls);
void cp_tone(CPImage input, const float *table, int32_t channel);
void cp_composite(CPImage base, CPImage top, const float *mask, float opacity, int32_t mode);
void cp_shoulder(CPImage input, float knee);
void cp_warp(CPImage input, CPImage out, float x, float y, float dx, float dy, float radius, float pressure);
int32_t cp_finite(CPImage input);

int32_t cp_exr(CPImage image, const char *path);
int32_t cp_open_exr(CPImage image, const char *path);

// Only the named, hash-verified MediaPipe model. Not a general FlatBuffers loader.
int32_t cp_verified_portrait_v1(const uint8_t *model, size_t bytes, const float *rgb, float *logits);
void cp_matte(CPImage image, float *alpha, int32_t radius, float amount);
void cp_extract(CPImage image, const float *alpha, int32_t radius, float amount);

typedef struct {
    float amount, sigma, texture, banding, color, moire, sharpen;
    int32_t iterations;
} CPNoise;
typedef struct { float sigma, baseline, loss; int32_t samples; } CPNoiseStats;
CPNoiseStats cp_denoise(CPImage image, CPNoise config);
CPNoiseStats cp_blind(float *plane, int32_t width, int32_t height, int32_t pitch, CPNoise config);
int32_t cp_bayer(uint8_t *file, size_t bytes, CPNoise config, CPNoiseStats *stats);
void cp_super(CPImage src, CPImage out, float strength);

void cp_lens(CPImage src, CPImage dst, const float *coefficients, float crop, float zoom);
// errors contains n pairs of fitted patch delta E values before and after correction.
int32_t cp_calibrate(CPImage src, const float *points, int32_t n, float radius, float ridge, float *result, float *errors);
int32_t cp_profile(const uint8_t *bytes, size_t length, float kelvin, int32_t matrixOnly, float *matrix);
int32_t cp_relative(const float *base, const float *profile, float *adjustment);
int32_t cp_forward(const float *base, const float *forward, float *adjustment);
typedef struct {
    int32_t lights, forward, hueMap, lookTable, points, hdr;
    float offset;
} CPProfile;
int32_t cp_dcp(const uint8_t *file, size_t bytes, float kelvin, int32_t matrixOnly,
               const float *base, CPImage image, float *matrix, CPProfile *report);

void cp_frequency(CPImage work, CPImage low, CPImage smooth, int32_t mode, float detail, float soften);
void cp_stroke(float *map, int32_t w, int32_t h, const float *points, int32_t n, float radius, float hardness, float ev);
void cp_dodge(CPImage image, const float *map, float ev, int32_t mapOnly);
void cp_spots(CPImage src, float *mask, int32_t radius, float threshold, int32_t type);
typedef struct {
    int32_t radius, search, passes, layer, heal, sampled, clone, dx, dy;
    uint32_t seed;
} CPRepair;
int32_t cp_repair(CPImage target, CPImage source, CPImage out, const float *mask, CPRepair config);

// 56 values, keyed by StyleProfile in Match.swift. Analyze a bounded preview only.
int32_t cp_style(CPImage image, float *metrics);
void cp_local_contrast(CPImage image, CPImage low, float amount);
void cp_skin_balance(CPImage image, CPImage before, const float *mask, const float *gains, float amount);
void cp_luma_map(CPImage image, const float *points, int32_t n);

typedef struct {
    float ev, contrast, toe, shoulder, base, dye;
    float bloom, halo, threshold, bloomRadius, haloRadius;
    float grain, grainSize, chroma;
    uint32_t seed;
} CPFilm;
// response: shadow RGB and highlight RGB in EV, then three grain weights.
void cp_film(CPImage image, CPFilm controls, const float *response);

// Map integer pixel centers to the first frame. Denominator g*x+h*y+1.
typedef struct { double a,b,c,d,e,f,g,h; } CPHomography;
typedef struct { int32_t matches,inliers; float error,confidence; } CPAlignment;
typedef struct {
    int32_t mode, first, radius;
    float gain, feather, sharpness, deghost, white;
} CPStack;
int32_t cp_align(CPImage reference, CPImage moving, int32_t model, CPHomography *matrix, CPAlignment *report);
int32_t cp_inverse(CPHomography transform, CPHomography *result);
int32_t cp_compose(CPHomography parent, CPHomography child, CPHomography *result);
int32_t cp_bounds(CPImage image, CPHomography transform, double *box);
float cp_overlap_gain(CPImage reference, CPImage moving, CPHomography transform, float white);
void cp_cylindrical(CPImage input, CPImage output, float focal);
int32_t cp_stack(CPImage base, CPImage image, CPImage output, float *weights, CPHomography transform, CPStack settings);
int32_t cp_normalize(CPImage output, const float *weights);

void cp_lut_grid(CPImage image, int32_t n);
int32_t cp_lut_write(CPImage image, int32_t n, const char *path);

// status: 0 absent, 1 embedded ICC, 2 explicit sRGB, -1 malformed.
typedef struct { int32_t status, matches; uint32_t bytes; } CPICC;
CPICC cp_icc(const uint8_t *file, size_t length, const uint8_t *expected, size_t expectedLength);

typedef struct { double mass, shifted, degrees, saturation; } CPSkinShift;
CPSkinShift cp_skin_shift(CPImage before, CPImage after);
typedef struct { double sum, spill; int64_t isolated, selected, perimeter, fractional; } CPMaskQuality;
CPMaskQuality cp_mask_quality(const float *mask, const float *limit, int32_t width, int32_t height);

typedef struct {
    int32_t width,height,orientation;
    float white,red,green,blue;
} CPSensor;
int32_t cp_sensor(const uint8_t *data, size_t length, CPSensor *info);
int32_t cp_joint(const uint8_t *data, size_t length, CPImage out, CPNoise config,
                 float kelvin, const float *gains, CPNoiseStats *stats);
int32_t cp_camera_matrix(const float *profile, float *toP3);

#ifdef __cplusplus
}
#endif
