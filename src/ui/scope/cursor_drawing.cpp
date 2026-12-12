#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/painter.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::plot {
void Painter::cursorLine(CursorLine name, const char *label, int x1, int y1, int x2, int y2, int tagX, int tagY) {
    const uint32_t color = palette_.cursor; // Both pairs follow Analyze -> Colors -> Cursor (#433).
    const bool active = model_.cursorFocus() == name;
    line(x1, y1, x2, y2, color, active ? 255 : 170, !active, active ? 2 : 1);
    if (active) tag(label, tagX, tagY, palette_.tagInk(color), color); // Plain lines carry no box: it marks the active one.
    else text(label, tagX + 2, tagY, color, 12);
}
void Painter::cursors() {
    const auto &c = model_.options().cursors;
    const auto &view = model_.viewport();
    const auto readout = model_.cursors();
    const int w = view.width - 1, h = view.height - 1;
    if (w < 24 || h < 40 + bottomInset_)
        return;
    char values[2][40], textBuffer[112];
    const bool spectrum = model_.options().mode == Mode::Spectrum;
    // Leave the bottom row for FFT labels, the THD readout in the overlay, the AVG mark, or the decoder strip.
    const bool thdOverlay = model_.options().mode == Mode::SpectrumOverlay && model_.options().spectrum.thd;
    const int bottomReserve = std::max(spectrum || thdOverlay ? 28 : 14,
                                       bottomInset_ + (model_.options().averaging > 1 ? 28 : 14));
    int row = h - bottomReserve;
    const auto readoutText = [&](const char *value, uint32_t color) {
        text(value, 4, row, color, ui::Elements::textWidth(value) + 2, true);
        row -= 14;
    };
    if (c.time && (readout.timeValid || readout.frequencyValid)) {
        const int a = cursorPixel(c.xA, w), b = cursorPixel(c.xB, w);
        const int y = readout.frequencyValid ? spectrumLabels_.noteRows + 32 : 12; // Under the FFT caption.
        const int ta = std::min(a + 2, w - 12), tb = std::min(b + 2, w - 12);
        const bool spectrumTags = readout.frequencyValid || thdOverlay;
        cursorLine(CursorLine::TimeA, "A", a, 0, a, h, ta, spectrumTags ? spectrumLabels_.frequencyY(ta, y, 12) : y);
        cursorLine(CursorLine::TimeB, "B", b, 0, b, h, tb, spectrumTags ? spectrumLabels_.frequencyY(tb, y, 12) : y);
        if (readout.frequencyValid) {
            Format::quantity(readout.deltaFrequencyHz, "Hz", values[0], sizeof values[0]);
            std::snprintf(textBuffer, sizeof textBuffer, "dF %s", values[0]);
        } else {
            Format::quantity(readout.deltaSeconds, "s", values[0], sizeof values[0]);
            if (readout.reciprocalValid)
                Format::quantity(readout.reciprocalHz, "Hz", values[1], sizeof values[1]);
            else
                std::snprintf(values[1], sizeof values[1], "--");
            std::snprintf(textBuffer, sizeof textBuffer, "dT %s  1/dT %s", values[0], values[1]);
        }
        readoutText(textBuffer, palette_.cursor);
    }
    if (c.voltage && (readout.codesValid || readout.decibelsValid)) {
        const int a = cursorPixel(c.yA, h), b = cursorPixel(c.yB, h);
        // FFT: the tags keep clear of the top line, the see-through scale ends and each other. The
        // box covers the active tag (textWidth + 4) and the plain letter drawn 2 pixels in.
        const int maxY = h - 14 - bottomInset_;
        const auto tagY = [&](int y) { return y + 1 <= maxY ? y + 1 : std::max(0, std::min(y - 14, maxY)); };
        const int ya = tagY(a), yb = tagY(b);
        const int width = std::max(ui::Elements::textWidth("a"), ui::Elements::textWidth("b")) + 4;
        const auto tags = spectrum ? spectrumLabels_.levels(w - 14, ya, yb, width)
                                   : SpectrumLabels::Pair{{w - 14, ya}, {w - 14, yb}};
        cursorLine(CursorLine::LevelA, "a", 0, a, w, a, tags.a.x, tags.a.y);
        cursorLine(CursorLine::LevelB, "b", 0, b, w, b, tags.b.x, tags.b.y);
        Format::quantity(readout.decibelsValid ? readout.deltaDecibels : readout.voltsValid ? readout.deltaVolts : readout.deltaCodes,
                         readout.decibelsValid ? "dB" : readout.voltsValid ? "V" : "cnt", values[0], sizeof values[0]);
        std::snprintf(textBuffer, sizeof textBuffer, "%s %s", readout.decibelsValid ? "dL" : readout.voltsValid ? "dV" : "dC", values[0]);
        readoutText(textBuffer, palette_.cursor);
    }
}
} // namespace openosc::plot
