#include "openosc/ui/scope/model.hpp"
#include "openosc/acquisition/spectrum_level.hpp"
#include <cmath>

namespace openosc::plot {
namespace {
// Levels in codes, in volts at the probe tip (amperes with a current probe) once the channel is calibrated.
void levelVolts(CursorReadout &out, const scope::ChannelMetadata &channel, double zeroCode, const char *unit) {
    const double voltsPerCode = scope::SpectrumLevel::tipVoltsPerCode(channel);
    if (!(voltsPerCode > 0)) return;
    out.levelA = (out.levelA - zeroCode) * voltsPerCode;
    out.levelB = (out.levelB - zeroCode) * voltsPerCode;
    out.levelUnit = unit;
    out.deltaVolts = out.levelB - out.levelA;
    out.voltsValid = std::isfinite(out.deltaVolts);
}
} // namespace
CursorReadout Model::cursors() const {
    CursorReadout out;
    // X-Y has no time axis, and its two axes are two channels. The waterfall and the eye have no cursors.
    if (!valid_ || options_.mode == Mode::XY || options_.mode == Mode::Waterfall || options_.mode == Mode::Eye)
        return out;
    const auto &cursor = options_.cursors;
#if !defined(OPENOSC_LITE)
    if (options_.mode==Mode::Spectrum) {
        if (cursor.time && spectrum().valid) {
            out.lineA=spectrumFrequency(cursor.xA);
            out.lineB=spectrumFrequency(cursor.xB);
            out.deltaFrequencyHz=out.lineB-out.lineA;
            out.frequencyValid=true;
        }
        if (cursor.voltage && spectrum().valid) {
            const auto &source=metadata_.channels[options_.spectrum.channel];
            if (scope::logarithmic(options_.spectrum.scale)) {
                using Level=scope::SpectrumLevel;
                const double voltsPerCode=Level::tipVoltsPerCode(source);
                const auto scale=Level::shown(options_.spectrum.scale,source);
                const double offset=Level::offset(scale,voltsPerCode);
                out.levelA=-80.0*cursor.yA/1000;
                out.levelB=-80.0*cursor.yB/1000;
                out.deltaDecibels=out.levelB-out.levelA; out.decibelsValid=true;
                out.levelA+=offset; out.levelB+=offset;
                out.levelUnit=Level::unit(scale);
            } else {
                const double top=spectrum().maximum/.85;
                out.levelA=top*(1000-cursor.yA)/1000;
                out.levelB=top*(1000-cursor.yB)/1000;
                out.deltaCodes=out.levelB-out.levelA; out.codesValid=true;
                levelVolts(out,source,0,scope::SpectrumLevel::peakUnit(source.probeKind));
            }
        }
        return out;
    }
#endif
    if (cursor.time && (options_.mode == Mode::Time || options_.mode == Mode::SpectrumOverlay)) {
        const double start = double(viewport_.startQ16 - storage_.drawn.zeroQ16), span = double(viewport_.spanQ16);
        const double second = 1000 * 65536 * metadata_.samplesPerSecond.value();
        out.lineA = (start * 1000 + span * cursor.xA) / second; // Whole numbers up to here: a line on 0 s reads 0.
        out.lineB = (start * 1000 + span * cursor.xB) / second;
        out.deltaSeconds = out.lineB - out.lineA;
        out.timeValid = std::isfinite(out.lineA) && std::isfinite(out.lineB);
        if (out.timeValid && out.deltaSeconds != 0) {
            out.reciprocalHz = 1 / std::abs(out.deltaSeconds);
            out.reciprocalValid = std::isfinite(out.reciprocalHz);
        }
    }
    const auto &channel = metadata_.channels[cursor.channel];
    if (cursor.voltage && channel.enabled && options_.channels[cursor.channel].visible &&
        axes_[cursor.channel].factor) {
        const auto axis = shownAxis(cursor.channel);
        out.levelA = axis.code(cursorPixel(cursor.yA, viewport_.height - 1));
        out.levelB = axis.code(cursorPixel(cursor.yB, viewport_.height - 1));
        out.deltaCodes = out.levelB - out.levelA;
        out.codesValid = std::isfinite(out.deltaCodes);
        if (out.codesValid) levelVolts(out, channel, axis.zeroQ8 / 256.0, channel.unit()); // The zero as drawn: a line on it reads 0.
    }
    return out;
}
} // namespace openosc::plot
