// The FFT waterfall (GitHub #571): its rows of levels drawn straight into the layer's RGB565 buffer
// through WaterfallPalette, the sweep marker under the newest row, and a strip below them with the
// frequency span, the caption and a tick at each division. One synchronous software task draws the
// rows, as the density plane does: no LVGL task per pixel or row, and no DMA2D register use outside
// LVGL's own queue. A new row repaints only its band (WaveformWidget::invalidateRows).
#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/scope/format.hpp"
#include "src/draw/lv_draw_private.h"
#include <algorithm>

namespace openosc::plot {
namespace {
struct WaterfallTask {
    lv_draw_sw_callback_dsc_t descriptor{};
    WaterfallHistory history; // Points into the persistence bitmap, which outlives the refresh.
    uint16_t width = 0;

    explicit WaterfallTask(const WaterfallHistory &rows, unsigned columns) : history(rows), width(uint16_t(columns)) {}
    static void render(lv_draw_task_t *task, const lv_draw_sw_callback_dsc_t *descriptor) {
        const auto &self = *reinterpret_cast<const WaterfallTask *>(descriptor);
        auto *layer = task->target_layer;
        auto *buffer = layer->draw_buf;
        if (!buffer || buffer->header.cf != LV_COLOR_FORMAT_RGB565) return;
        const auto &plot = task->area;
        const auto &bounds = layer->buf_area;
        const auto &clip = task->clip_area;
        const int width = std::min<int>(self.width, int(self.history.width()));
        const int left = std::max<int>(std::max<int>(clip.x1, bounds.x1) - plot.x1, 0);
        const int right = std::min<int>(std::min<int>(clip.x2, bounds.x2) - plot.x1, width - 1);
        const int top = std::max<int>(std::max<int>(clip.y1, bounds.y1) - plot.y1, 0);
        const int bottom = std::min<int>(std::min<int>(clip.y2, bounds.y2) - plot.y1, int(self.history.count()) - 1);
        if (left > right || top > bottom) return;
        auto *line = static_cast<uint8_t *>(lv_draw_buf_goto_xy(buffer, uint32_t(plot.x1 + left - bounds.x1),
                                                                uint32_t(plot.y1 + top - bounds.y1)));
        const uint32_t stride = buffer->header.stride;
        for (int y = top; y <= bottom; ++y, line += stride) {
            const uint8_t *row = self.history.row(unsigned(y));
            if (!row) continue;
            auto *pixels = reinterpret_cast<uint16_t *>(line);
            for (int x = left; x <= right; ++x) pixels[x - left] = WaterfallPalette[row[x] & (WaterfallHistory::Levels - 1)];
        }
    }
};
} // namespace

void Painter::waterfall() {
    const auto history = model_.waterfall();
    const int width = model_.viewport().width, height = model_.viewport().height;
    const int rows = int(WaterfallHistory::rows(unsigned(height)));
    if (history.count() && layer_->color_format == LV_COLOR_FORMAT_RGB565) {
        WaterfallTask task(history, unsigned(width));
        task.descriptor.base.dsc_size = sizeof(task);
        task.descriptor.render = WaterfallTask::render;
        const lv_area_t band{area_.x1, area_.y1, area_.x2, area_.y1 + int(history.height()) - 1};
        lv_draw_sw_callback(layer_, &band, &task.descriptor);
        ++model_.statistics().drawBatches;
        const int marker = int(history.head());
        if (marker < rows) line(0, marker, width - 1, marker, palette_.readout);
    }
    if (!model_.spectrum().valid) { unavailable(); return; }
    if (rows == height || layer_->_clip_area.y2 < area_.y1 + rows) return;
    fill({area_.x1, area_.y1 + rows, area_.x2, area_.y2}, palette_.background);
    const auto &options = model_.options();
    if (options.grid != Grid::None && options.gridBrightness) {
        const uint32_t tick = ColorShade::toward(palette_.grid, palette_.background, options.gridBrightness);
        for (int i = 0; i <= PlotFrame::HorizontalDivisions; ++i) {
            const int x = i * (width - 1) / PlotFrame::HorizontalDivisions;
            line(x, rows, x, rows + 2, tick);
        }
    }
    char low[24], high[24], caption[64];
    Format::quantity(model_.spectrumFrequency(0), "Hz", low, sizeof low);
    Format::quantity(model_.spectrumFrequency(1000), "Hz", high, sizeof high);
    const int lw = ui::Elements::textWidth(low) + 2, hw = ui::Elements::textWidth(high) + 2, y = rows + 2;
    if (lw + hw + 8 > width) return;
    text(low, 2, y, palette_.readout, lw, true);
    text(high, width - hw - 2, y, palette_.readout, hw, true);
    unsigned size = 12;
    const int room = width - lw - hw - 16;
    if (const int w = spectrumCaption("", caption, sizeof caption, room, size))
        text(caption, std::clamp((width - w) / 2, lw + 8, width - hw - 8 - w), y, palette_.channel(options.spectrum.channel), w, true, size);
}
} // namespace openosc::plot
