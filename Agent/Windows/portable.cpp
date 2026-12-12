// Linux test host. Document edits use raster masks, never UI vector selections.
#include "editing/Selection.h"
#include "graphics/BrushCoverage.h"
#include "graphics/ParallelBatch.h"
#include <stdexcept>
namespace compositor::graphics {
void runParallelBatch(size_t count, uint32_t, const std::function<void(size_t)> &f) {
    for (size_t i = 0; i < count; ++i)
        f(i);
}
void runParallelRenderBatch(size_t count, const std::function<void(size_t)> &f) {
    runParallelBatch(count, 1, f);
}
void D3D11BrushCoverage::renderBatch(std::span<const BrushTileRender>, std::span<const BrushSegment>,
                                     std::span<const BrushSegment>) {
    throw std::logic_error("GPU unavailable");
}
void D3D11BrushCoverage::render(BrushTile &, BrushUniforms, std::span<const BrushSegment>,
                                std::span<const BrushSegment>) {
    throw std::logic_error("GPU unavailable");
}
} // namespace compositor::graphics
namespace compositor::editing {
SelectionOutline SelectionOutline::rectangle(Rect, bool) {
    throw std::logic_error("UI selection");
}
std::shared_ptr<const GrayRaster> SelectionOutline::rasterize(int, int) const {
    throw std::logic_error("UI selection");
}
SelectionOutline SelectionOutline::mirrored(bool, double) const {
    throw std::logic_error("UI selection");
}
SelectionOutline SelectionOutline::affineMapped(std::array<double, 6>) const {
    throw std::logic_error("UI selection");
}
std::optional<Selection> rasterSelection(const std::optional<SelectionOutline> &, int, int) {
    throw std::logic_error("UI selection");
}
} // namespace compositor::editing
