#if OPENOSC_PLUGINS
#include "openosc/ui/scope/painter.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/components/plugin_value.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

// A plugin's curve and marks over the time views (PluginLayer), placed by the window on show at each draw: a pan
// or a zoom moves them with the record, without another projection.
namespace openosc::plot {
namespace {
constexpr int CodesPerDivision = 8192; // The curve's own Q8 scale: half a plot stays far inside 32 bits.
// The first 1-2-5 step a division takes for the whole record's peak to stay within `divisions` of the zero line.
double scaleOf(const PluginLayer &layer, double divisions) {
    double peak = 0;
    for (unsigned i = 0; i < layer.points(); ++i) peak = std::max(peak, std::fabs(double(layer.point(i).value)));
    const double least = peak / divisions * (1 - 1e-9); // A peak right on a step keeps that step.
    if (!(least > 0)) return 1;
    const double decade = std::pow(10.0, std::floor(std::log10(least)));
    for (const double step : {1.0, 2.0, 5.0})
        if (step * decade >= least) return step * decade;
    return 10 * decade;
}
} // namespace

void Painter::pluginLayer() {
    const auto *layer = PluginLayer::running();
    if (!layer || !layer->matches(model_.metadata())) return;
    const bool curve = PluginChoice::takesMath(model_.options()) && layer->points();
    if (curve) {
        const double scale = scaleOf(*layer, PlotFrame::verticalDivisions(model_.options().usesSquareGrid()) / 2.0);
        pluginCurve(*layer, scale);
        pluginLabel(*layer, scale);
    }
    if (layer->marks() && layer->numbersShown()) pluginMarks(*layer, curve);
}
// Its zero is the plot's middle line. A pan keeps that and the scale.
void Painter::pluginCurve(const PluginLayer &layer, double perDivision) {
    const auto &view = model_.viewport();
    const unsigned count = layer.points();
    if (!view.spanQ16 || view.width < 2 || view.height < 2) return;
    Axis axis;
    axis.configureMath(CodesPerDivision, 500, view.height, PlotFrame::verticalDivisions(model_.options().usesSquareGrid()));
    // Unbounded, unlike Viewport::sampleX: a line to a point far outside a zoomed window keeps its slope.
    const auto column = [&view](uint32_t index) {
        return double(int64_t(index) * 65536 - view.startQ16) * (view.width - 1) / double(view.spanQ16);
    };
    const double right = view.width - 1;
    Path path(layer_, area_, palette_.math, 220, 1, model_.statistics());
    double fromX = 0, fromY = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto &point = layer.point(i);
        const double x = column(point.index), y = axis.pixel(int32_t(std::lround(point.value / perDivision * CodesPerDivision)));
        if (i && x >= 0 && fromX <= right) {
            const auto at = [&](double edge) { return int(std::lround(fromY + (y - fromY) * (edge - fromX) / (x - fromX))); };
            if (fromX < 0) path.vertex(0, at(0));
            else path.vertex(int(std::lround(fromX)), int(fromY));
            if (x > right) path.vertex(int(right), at(right));
            else path.vertex(int(std::lround(x)), int(y));
        }
        if (x > right) break;
        fromX = x; fromY = y;
    }
}
// The plugin and its curve's scale, where MATH's hint stands.
void Painter::pluginLabel(const PluginLayer &layer, double perDivision) {
    char value[24], label[64];
    const char *unit = layer.readouts() ? ui::PluginValue::unit(layer.readout(0).unit) : "";
    if (!Format::quantity(perDivision, unit, value, sizeof value, 3)) return;
    std::snprintf(label, sizeof label, "%s %s/div", layer.name(), value);
    text(label, 8, 3 + std::max(counterHeight_, noteHeight_), palette_.math,
         model_.viewport().width - 16 - (model_.hasReference() ? 28 : 0)); // Clear of "REF".
}
// A dashed line at each marked point, its text beside it in the first row with room. A text without room is left
// out, its line stays.
void Painter::pluginMarks(const PluginLayer &layer, bool belowLabel) {
    constexpr int Rows = 3, Row = LabelBox::Height, Gap = 2;
    const auto &view = model_.viewport();
    const int w = view.width - 1, h = view.height - 1;
    const int top = 3 + std::max(counterHeight_, noteHeight_) + (belowLabel ? Row : 0);
    int ends[Rows] = {-Gap, -Gap, -Gap};
    for (unsigned i = 0; i < layer.marks(); ++i) {
        const auto &mark = layer.mark(i);
        const int x = view.sampleX(mark.index);
        if (x < 0 || x > w) continue;
        line(x, 0, x, h, palette_.math, 110, true);
        if (!*mark.text) continue;
        const int width = ui::Elements::textWidth(mark.text) + 4, left = std::max(0, std::min(x + Gap, w + 1 - width));
        for (int row = 0; row < Rows; ++row) {
            if (left < ends[row] + Gap) continue;
            tag(mark.text, left, top + row * Row, palette_.tagInk(palette_.math), palette_.math);
            ends[row] = left + width;
            break;
        }
    }
}
} // namespace openosc::plot
#endif
