// Return the native filter API's CPU fallback signal even on GPU-equipped hosts.
#include "filters/BlurGpu.h"
namespace compositor::filters {
std::optional<std::vector<uint8_t>> motionBlurGpu(const std::vector<uint8_t> &, int, int,
                                                  const std::vector<MotionCell> &,
                                                  const std::array<bool, 4> &,
                                                  const std::function<bool()> &) {
    return {};
}
std::optional<std::vector<uint8_t>> gaussianBlurGpu(const std::vector<uint8_t> &, int, int,
                                                    const std::vector<float> &, BlurRegion,
                                                    const std::array<bool, 4> &,
                                                    const std::function<bool()> &) {
    return {};
}
} // namespace compositor::filters
