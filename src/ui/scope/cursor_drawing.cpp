#include "openosc/ui/components/elements.hpp"
#include "openosc/ui/scope/cursor_control.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/painter.hpp"
#include <algorithm>
#include <cstdio>

namespace openosc::plot {
void Painter::cursorLine(CursorLine name, const char *label, int x1, int y1, int x2, int y2, int tagX, int tagY) {
    const uint32_t color = palette_.cursor; // Both pairs follow Analyze -> Colors -> Cursor (#433).
    const bool active = CursorControl::moves(model_.cursorFocus(), name); // A selected pair marks both of its lines.
    cursorTags_[unsigned(name) - unsigned(CursorLine::TimeA)] = {int16_t(tagX), int16_t(tagY)};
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
#if defined(OPENOSC_LITE)
    // Leave the bottom row for the AVG mark or the panel at the foot.
    const int bottomReserve = bottomInset_ + (model_.options().averaging > 1 ? 28 : 14);
#else
    const bool spectrum = model_.options().mode == Mode::Spectrum;
    // Leave the bottom row for FFT labels, the THD readout in the overlay, the AVG mark, or the decoder strip.
    const bool thdOverlay = model_.options().mode == Mode::SpectrumOverlay && model_.options().spectrum.thd;
    const int bottomReserve = bottomInset_ + (spectrum || thdOverlay || model_.options().averaging > 1 ? 28 : 14);
#endif
    int row = std::min(h - bottomReserve, foot_.top - 14); // Above the channel filters' tags.
    const auto readoutText = [&](const char *value, uint32_t color) {
        const int width = ui::Elements::textWidth(value) + 2;
        text(value, 4, row, color, width, true);
        foot_.add(row, 4 + width);
        row -= 14;
    };
#if defined(OPENOSC_LITE)
    if (c.time && readout.timeValid) {
#else
    if (c.time && (readout.timeValid || readout.frequencyValid)) {
#endif
        const int a = cursorPixel(c.xA, w), b = cursorPixel(c.xB, w);
#if defined(OPENOSC_LITE)
        const int y = std::max(12, noteHeight_); // Below the delay.
#else
        const int y = readout.frequencyValid ? spectrumLabels_.noteRows + 32 : std::max(12, noteHeight_); // Below the caption or delay.
#endif
        const int ta = std::min(a + 2, w - 12), tb = std::min(b + 2, w - 12);
#if defined(OPENOSC_LITE)
        cursorLine(CursorLine::TimeA, "A", a, 0, a, h, ta, y);
        cursorLine(CursorLine::TimeB, "B", b, 0, b, h, tb, y);
        {
#else
        const bool spectrumTags = readout.frequencyValid || thdOverlay;
        cursorLine(CursorLine::TimeA, "A", a, 0, a, h, ta, spectrumTags ? spectrumLabels_.frequencyY(ta, y, 12) : y);
        cursorLine(CursorLine::TimeB, "B", b, 0, b, h, tb, spectrumTags ? spectrumLabels_.frequencyY(tb, y, 12) : y);
        if (readout.frequencyValid) {
            Format::quantity(readout.deltaFrequencyHz, "Hz", values[0], sizeof values[0]);
            std::snprintf(textBuffer, sizeof textBuffer, "dF %s", values[0]);
        } else {
#endif
            Format::quantity(readout.deltaSeconds, "s", values[0], sizeof values[0]);
            if (readout.reciprocalValid)
                Format::quantity(readout.reciprocalHz, "Hz", values[1], sizeof values[1]);
            else
                std::snprintf(values[1], sizeof values[1], "--");
            std::snprintf(textBuffer, sizeof textBuffer, "dT %s  1/dT %s", values[0], values[1]);
        }
        readoutText(textBuffer, palette_.cursor);
    }
#if defined(OPENOSC_LITE)
    if (c.voltage && readout.codesValid) {
        const auto &channel = model_.metadata().channels[c.channel];
#else
    if (c.voltage && (readout.codesValid || readout.decibelsValid)) {
        const unsigned source = spectrum ? model_.options().spectrum.channel : c.channel;
        const auto &channel = model_.metadata().channels[source]; // Its unit: V, or A for a current probe.
#endif
        const int a = cursorPixel(c.yA, h), b = cursorPixel(c.yB, h);
#if defined(OPENOSC_LITE)
        // The box covers the active tag (textWidth + 4) and the plain letter drawn 2 pixels in.
#else
        // FFT: the tags keep clear of the top line, the see-through scale ends and each other. The
        // box covers the active tag (textWidth + 4) and the plain letter drawn 2 pixels in.
#endif
        const int maxY = h - 14 - bottomInset_;
        const auto tagY = [&](int y) { return y + 1 <= maxY ? y + 1 : std::max(0, std::min(y - 14, maxY)); };
        const int ya = tagY(a), yb = tagY(b);
#if defined(OPENOSC_LITE)
        cursorLine(CursorLine::LevelA, "a", 0, a, w, a, w - 14, ya);
        cursorLine(CursorLine::LevelB, "b", 0, b, w, b, w - 14, yb);
        Format::quantity(readout.voltsValid ? readout.deltaVolts : readout.deltaCodes, readout.voltsValid ? channel.unit() : "cnt",
                         values[0], sizeof values[0]);
        std::snprintf(textBuffer, sizeof textBuffer, "%s %s", readout.voltsValid ? "dV" : "dC", values[0]);
#else
        const int width = std::max(ui::Elements::textWidth("a"), ui::Elements::textWidth("b")) + 4;
        const auto tags = spectrum ? spectrumLabels_.levels(w - 14, ya, yb, width)
                                   : SpectrumLabels::Pair{{w - 14, ya}, {w - 14, yb}};
        cursorLine(CursorLine::LevelA, "a", 0, a, w, a, tags.a.x, tags.a.y);
        cursorLine(CursorLine::LevelB, "b", 0, b, w, b, tags.b.x, tags.b.y);
        Format::quantity(readout.decibelsValid ? readout.deltaDecibels : readout.voltsValid ? readout.deltaVolts : readout.deltaCodes,
                         readout.decibelsValid ? "dB" : readout.voltsValid ? channel.unit() : "cnt", values[0], sizeof values[0]);
        const char *delta = channel.probeKind == scope::ProbeKind::Current ? "dI" : "dV";
        std::snprintf(textBuffer, sizeof textBuffer, "%s %s", readout.decibelsValid ? "dL" : readout.voltsValid ? delta : "dC", values[0]);
#endif
        readoutText(textBuffer, palette_.cursor);
    }
}
} // namespace openosc::plot
