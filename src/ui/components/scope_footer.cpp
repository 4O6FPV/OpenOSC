#include "openosc/ui/components/scope_footer.hpp"
#include "openosc/acquisition/spectrum_level.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/ui/components/plugin_value.hpp"
#include "openosc/ui/scope/counter_estimate.hpp"
#include "openosc/ui/scope/cursor_control.hpp"
#include "openosc/ui/scope/display_scale.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace openosc::ui {
namespace {
using Layout = ScopeFooterLayout;
// Shares of a channel's colour over the background: the panel's fill, its frame, a tag.
constexpr uint8_t Fill = 28, Frame = 128, Tag = 140;
uint32_t mix(uint32_t color, uint32_t background, uint8_t share) {
    return lv_color_to_u32(lv_color_mix(lv_color_hex(color), lv_color_hex(background), share)) & 0xffffff;
}
// A light background (luma over half): the dimmed tag would wash out to a pale tint there.
bool light(uint32_t background) {
    const unsigned r = background >> 16 & 0xff, g = background >> 8 & 0xff, b = background & 0xff;
    return 299 * r + 587 * g + 114 * b > 127500;
}
// A tag is its value's colour dimmed towards a dark background; on a light one it keeps the full (dark)
// colour, so the names stay as readable as the values.
uint32_t tagColor(uint32_t value, uint32_t background) { return light(background) ? value : mix(value, background, Tag); }
lv_obj_t *box(lv_obj_t *parent) {
    auto *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_set_scrollable(object, false);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    return object;
}
} // namespace
void ScopeFooter::create(lv_obj_t *parent, const Theme &theme) {
    theme_ = &theme;
    root_ = lv_obj_create(parent);
    lv_obj_remove_style_all(root_);
    lv_obj_set_pos(root_, 0, 0);
    lv_obj_set_size(root_, StatusBarLayout::Width, Layout::Height);
    lv_obj_set_scrollable(root_, false);
    for (unsigned c = 0; c < Panels; ++c) panels_[c].create(root_, int(c));
    for (auto *&dot : dots_) {
        dot = box(root_);
        lv_obj_set_size(dot, Layout::PageDot, Layout::PageDot);
    }
    model_ = nullptr; resultValid_ = countersValid_ = false; indicator_ = {};
    replan(); paint();
}
void ScopeFooter::clear() {
    model_ = nullptr; resultValid_ = false; indicator_ = {};
    replan(); paint();
}
void ScopeFooter::selection(const scope::ReadoutSelection &selection) {
    selection_ = selection; resultValid_ = false; indicator_ = {}; // Until ReadoutScheduler publishes for it.
    replan(); paint();
}
void ScopeFooter::frame(const plot::Model &model) {
    const bool first = model_ != &model;
    model_ = &model;
    // Readout cells change with a result; the scales, the spectrum and the cursors with every frame.
    if (!replan() && !first && pages_.count() && pages_.kind() == FooterPages::Kind::Readouts) return;
    // The eye's pages change with every record it folds, like the spectrum's.
    paint();
}
void ScopeFooter::readouts(const scope::ReadoutResult &result, const ReadoutState &state) {
    result_ = result; resultValid_ = true;
    indicator_ = ReadoutIndicator::of(result.basis, state);
    paint();
}
void ScopeFooter::counters(const scope::CounterSnapshot &counters) {
    counters_ = counters; countersValid_ = true;
    replan(); paint();
}
void ScopeFooter::view(const plot::ChannelView &view) {
    if (view_ == view) return;
    view_ = view; pages_.view(view);
    paint();
}
void ScopeFooter::refreshCursors() {
    if (!model_) return;
    if (replan() || (pages_.count() && pages_.kind() == FooterPages::Kind::Cursors)) paint();
}
void ScopeFooter::nextPage() {
    pages_.next();
    paint();
}
bool ScopeFooter::replan() {
    bool enabled[2] = {true, true};
    bool spectrum = false, scales = false, eye = false;
    uint8_t cursors = 0;
    if (model_) {
        for (unsigned c = 0; c < 2; ++c) enabled[c] = model_->metadata().channels[c].enabled;
        spectrum = model_->options().spectrumOnly();
        scales = model_->options().showScale;
        eye = model_->options().mode == plot::Mode::Eye;
        const auto &lines = model_->options().cursors;
        if (plot::CursorControl::available(model_->options()))
            cursors = (lines.time ? FooterPages::TimeCursors : 0) | (lines.voltage ? FooterPages::LevelCursors : 0);
    } else if (countersValid_) for (unsigned c = 0; c < 2; ++c) enabled[c] = counters_.enabled & (1U << c);
    return pages_.plan(selection_, enabled, spectrum, scales, eye, cursors, plot::PluginChoice::numbersShown());
}
bool ScopeFooter::enabled(unsigned channel) const {
    return model_ ? model_->metadata().channels[channel].enabled : !countersValid_ || (counters_.enabled & (1U << channel));
}
uint32_t ScopeFooter::channelColor(unsigned channel) const {
    return !enabled(channel) ? theme_->muted : view_.slot(channel) ? theme_->channel2 : theme_->channel1;
}
void ScopeFooter::look(unsigned channel, const uint32_t *color) {
    const uint32_t tint = color ? *color : theme_->grid;
    panels_[channel].begin(mix(tint, theme_->background, color ? Fill : 0), color ? mix(tint, theme_->background, Frame) : tint);
}
void ScopeFooter::describe(char *output, size_t capacity) const {
    if (!capacity) return;
    size_t used = 0;
    *output = 0;
    for (const auto &panel : panels_) {
        if (lv_obj_is_hidden(panel.object())) continue;
        for (unsigned i = 0; i < panel.count() && used < capacity; ++i) {
            const int n = std::snprintf(output + used, capacity - used, "%s|", panel.text(i).text);
            if (n < 0) return;
            used += size_t(n);
        }
    }
}
void ScopeFooter::paint() {
    if (!root_) return;
    for (unsigned c = 0; c < Panels; ++c) look(c, nullptr);
    const unsigned count = pages_.count();
    if (count) switch (pages_.kind()) {
    case FooterPages::Kind::Cursors: cursorsPage(); break;
    case FooterPages::Kind::Readouts: readoutPage(); break;
    case FooterPages::Kind::Scales: scalesPage(); break;
#if defined(OPENOSC_LITE)
    case FooterPages::Kind::Spectrum: case FooterPages::Kind::Eye: break;
#else
    case FooterPages::Kind::Spectrum: spectrumPage(); break;
    case FooterPages::Kind::Eye: eyePage(); break;
#endif
    case FooterPages::Kind::Plugin:
#if OPENOSC_PLUGINS
        pluginPage();
#endif
        break;
    }
    for (auto &panel : panels_) panel.commit(count != 0);
    // A dot per page, the one on show bright; none when there is only one.
    const int top = (Layout::Height - int(count) * Layout::PageDotStep + (Layout::PageDotStep - Layout::PageDot)) / 2;
    for (unsigned i = 0; i < FooterPages::MaximumPages; ++i) {
        lv_obj_set_hidden(dots_[i], count < 2 || i >= count);
        lv_obj_set_pos(dots_[i], Layout::Pager.x, top + int(i) * Layout::PageDotStep);
        lv_obj_set_style_bg_color(dots_[i], lv_color_hex(i == pages_.page() ? theme_->foreground : theme_->grid), 0);
    }
}
#if OPENOSC_PLUGINS
void ScopeFooter::pluginChanged() {
    if (replan() || (pages_.count() && pages_.kind() == FooterPages::Kind::Plugin)) paint();
}
// "PLG" and a number in each panel, in MATH's colour, while they are of the record on show or, in RUN, of one just
// before it (PluginLayer::recent); else "--" in grey. A panel without a number has the plugin's name or its own line.
void ScopeFooter::pluginPage() {
    const auto *layer = plot::PluginLayer::running();
    if (!layer || !model_) return;
    const bool fresh = layer->matches(model_->metadata()) || layer->recent();
    const uint32_t color = fresh ? theme_->math : theme_->muted, tags = tagColor(color, theme_->background);
    const unsigned numbers = std::min(layer->readouts(), Panels);
    for (unsigned p = 0; p < Panels; ++p) {
        look(p, &color);
        int x = 0;
        if (!p) {
            panels_[p].add(x, "PLG", tags, 11);
            x = Elements::textWidth("PLG", 11) + ReadoutText::TagGap;
        }
        char text[24];
        unsigned size = 12;
        if (p >= numbers) { // Printable ASCII, as the package and the session check it.
            const bool line = fresh && *layer->status() && (p || numbers);
            utf8::copy(text, sizeof text, line ? layer->status() : !p || numbers ? layer->name() : "");
            if (Elements::textWidth(text) > Layout::TextWidth - x) size = 11;
            for (size_t n = std::strlen(text); n && Elements::textWidth(text, size) > Layout::TextWidth - x;) text[--n] = 0;
        } else {
            const auto readout = layer->readout(p);
            panels_[p].add(x, readout.label, tags);
            x += Elements::textWidth(readout.label) + ReadoutText::TagGap;
            const int room = Layout::TextWidth - x;
            const char *unit = PluginValue::unit(readout.unit);
            char number[16];
            if (!fresh || !std::isfinite(readout.value)) utf8::copy(text, sizeof text, "--");
            else {
                const bool whole = Decimal::fixed(readout.value, readout.decimals, number, sizeof number);
                if (whole) std::snprintf(text, sizeof text, "%s%s", number, unit);
                if (!whole || Elements::textWidth(text, 11) > room) plot::Format::quantity(readout.value, unit, text, sizeof text, 4);
            }
            if (Elements::textWidth(text) > room) size = 11;
        }
        panels_[p].add(x, text, color, size);
    }
}
#endif
void ScopeFooter::readoutPage() {
    for (unsigned c = 0; c < Panels; ++c) readoutPanel(c);
}
// The hardware counter's slots read the last snapshot even before a frame; the computed values
// wait for a frame and its result.
// p: the panel; its channel is the cells' (the one channel on fills both).
void ScopeFooter::readoutPanel(unsigned p) {
    const unsigned c = pages_.cell(p * PerChannel).channel;
    const uint32_t color = channelColor(c);
    look(p, &color);
    if (pages_.cell(p * PerChannel).slot == FooterPages::ChannelOff) {
        if (model_) { char text[40]; i18n::format<TextId::ChannelOff>(text, sizeof text, i18n::Integer(long(view_.number(c)))); panels_[p].add(0, text, theme_->muted); }
        return;
    }
    ReadoutRow::Item items[ReadoutRow::Items];
    if (heldChannel_[p] != c) for (auto &cell : held_[p]) cell = {}; // Nothing of another channel's row.
    heldChannel_[p] = c;
    const bool computed = resultValid_ && result_.valid && result_.computed[c];
    for (unsigned k = 0; k < PerChannel; ++k) {
        const auto place = pages_.cell(p * PerChannel + k);
        if (place.slot == FooterPages::Empty || place.slot == FooterPages::ChannelOff) continue;
        auto &item = items[k];
        const unsigned kind = selection_.values[c][place.slot];
        if (kind == unsigned(scope::Measurement::CounterFrequency)) {
            if (!countersValid_) continue;
            const auto &reading = counters_.channels[c];
            item.valid = reading.valid && (counters_.enabled & (1U << c));
            // No edges counted > Trace f (~): the record's own f, its digits, no correction.
            const auto estimate = computed && model_ && model_->options().counter.estimate
                ? plot::CounterEstimate::of(reading, result_, c) : plot::CounterEstimate::Value{};
            if (item.valid && estimate.valid()) { item.value = estimate.hertz; item.mark = ReadoutText::Approximate; item.limit = estimate.digits; }
            else {
                item.value = reading.hertz;
                // f: an explicitly filtered count; ?: unverified, uncertain, changing, or apart from the record.
                const bool doubtful = reading.quality != scope::CounterQuality::Clean && reading.quality != scope::CounterQuality::Filtered;
                const bool suspect = doubtful || (computed && scope::CounterCheck::suspect(reading, result_.values[c], result_.timestampUs));
                if (item.valid) item.mark = reading.quality == scope::CounterQuality::Filtered ? (suspect ? "f?" : "f") : suspect ? "?" : "";
                if (item.valid && !suspect && model_ && reading.hertz > 0) item.counterDecimals = model_->options().counter.decimals;
                if (reading.timed && !suspect) item.limit = 6;
            }
        } else {
            if (!model_) continue;
            item.probe = result_.values[c].probe(); // The record they were computed on: older ones keep their unit.
            const auto measurement = scope::Measurement(kind);
            item.valid = computed && result_.values[c].value(measurement, item.value);
            if (item.valid) {
                const auto shown = ReadoutText::presentation(result_.values[c], measurement);
                item.mark = shown.mark; item.limit = shown.limit;
            }
        }
        item.kind = kind;
        if (held_[p][k].kind == kind) item.prefer = held_[p][k].prefix;
    }
    ReadoutRow::Placed placed[ReadoutRow::Items];
    ReadoutRow::fit(items, Layout::TextWidth, Layout::CellWidth, placed, &held_[p]);
    // A stale Full result: both shades go grey; the counter has its own snapshot and keeps its colour.
    for (unsigned k = 0; k < PerChannel; ++k) {
        if (!placed[k].shown) continue;
        const bool counter = items[k].kind == unsigned(scope::Measurement::CounterFrequency);
        const uint32_t value = indicator_.stale && !counter ? theme_->muted : color;
        const auto &parts = placed[k].parts;
        panels_[p].add(placed[k].x, parts.tag, tagColor(value, theme_->background), parts.size);
        panels_[p].add(placed[k].x + parts.tagWidth, parts.value, value, parts.size);
    }
    // Full: the bottom rail, whole (a first pass: as far as it has come); grey with stale values.
    if (indicator_.full && model_ && enabled(c))
        panels_[p].rail(Layout::rail(int(p)).width * indicator_.percent / 100, indicator_.stale ? theme_->muted : color);
}
const char *ScopeFooter::samples(const plot::Model &model, unsigned channel) {
    const auto &options = model.options();
    if (options.averaging > 1) return " Avg"; // Frame averaging draws the mean over any Samples.
    if (options.reduction == plot::Reduction::Peak) return "";
    if (options.reduction == plot::Reduction::Adaptive) return model.effectiveMean(channel) ? " aHD" : " aPk";
    return model.effectiveMean(channel) ? " HD" : "";
}
void ScopeFooter::scalesPage() {
    if (!model_) return;
    const auto &metadata = model_->metadata();
    const bool xy = model_->options().mode == plot::Mode::XY;
    for (unsigned p = 0; p < 2; ++p) { // A panel per on-screen slot; X and Y stay the inputs' (X-Y).
        const unsigned c = view_.input(p);
        const auto &channel = metadata.channels[c];
        const uint32_t color = channelColor(c);
        look(p, &color);
        char text[48], probe[24];
        if (!channel.enabled) i18n::format<TextId::ChannelOff>(text, sizeof text, i18n::Integer(long(view_.number(c))));
        else {
            const auto scale = plot::DisplayScale::channel(channel, model_->options().channels[c]);
            plot::DisplayScale::probe(channel, probe, sizeof probe);
            char tag[40];
            std::snprintf(tag, sizeof tag, "%sCH%u %s %s%s", xy ? (c ? "Y " : "X ") : "", view_.number(c), plot::DisplayScale::coupling(channel), probe, xy ? "" : samples(*model_, c));
            ReadoutText::fit(tag, true, scale.perDivision, scale.unit, Layout::TextWidth, text, sizeof text);
        }
        panels_[p].add(0, text, color);
    }
}
// Each cursor line's own value beside its letter on the plot, which keeps the differences: A and B in the
// left panel in the cursors' colour, a and b in the right one in their channel's. The active line's letter is
// as bright as its value. A pair that is off leaves its cells empty; one with nothing to read (its channel off
// or hidden, no FFT) reads "--".
void ScopeFooter::cursorsPage() {
    if (!model_) return;
    const auto &options = model_->options();
    const auto readout = model_->cursors();
    const bool levels = readout.codesValid || readout.decibelsValid;
    const unsigned channel = options.spectrumOnly() ? options.spectrum.channel : options.cursors.channel;
    using Line = plot::CursorLine;
    const struct {
        bool on, valid;
        uint32_t color;
        const char *unit;
        struct { const char *tag; Line line; double value; } cells[PerChannel];
    } pairs[Panels] = {
        {options.cursors.time, readout.timeValid || readout.frequencyValid, theme_->cursor, readout.frequencyValid ? "Hz" : "s",
         {{"A", Line::TimeA, readout.lineA}, {"B", Line::TimeB, readout.lineB}}},
        {options.cursors.voltage, levels, channelColor(channel), readout.levelUnit,
         {{"a", Line::LevelA, readout.levelA}, {"b", Line::LevelB, readout.levelB}}}};
    for (unsigned p = 0; p < Panels; ++p) {
        const auto &pair = pairs[p];
        if (!pair.on) continue;
        const uint32_t color = pair.valid ? pair.color : theme_->muted;
        look(p, &color);
        for (unsigned k = 0; k < PerChannel; ++k) {
            const auto &cell = pair.cells[k];
            const int x = int(k) * Layout::CellWidth, tag = Elements::textWidth(cell.tag) + ReadoutText::TagGap;
            const int room = Layout::CellWidth - Layout::CellGap - tag;
            const bool active = plot::CursorControl::moves(model_->cursorFocus(), cell.line);
            char text[24] = "--", number[16];
            if (pair.valid && p && readout.decibelsValid) {
                if (Decimal::fixed(cell.value, 1, number, sizeof number)) std::snprintf(text, sizeof text, "%s%s", number, pair.unit);
            } else if (pair.valid) plot::Format::quantity(cell.value, pair.unit, text, sizeof text, 5); // The pop-up's digits.
            panels_[p].add(x, cell.tag, active ? color : tagColor(color, theme_->background));
            panels_[p].add(x + tag, text, color, Elements::textWidth(text) > room ? 11 : 12);
        }
    }
}
#if !defined(OPENOSC_LITE)
// The plot's own header names the channel, window and length: the footer adds the peak (in the
// spectrum channel's panel) and the frequency span of a division (in a plain one). On a dB scale
// the peak's level follows its frequency in the second cell, as a tone's RMS in dBV or dBu
// (SpectrumLevel) or its peak in dBFS.
void ScopeFooter::spectrumPage() {
    if (!model_) return;
    const auto &spectrum = model_->spectrum();
    const uint32_t color = view_.slot(model_->options().spectrum.channel) ? theme_->channel2 : theme_->channel1;
    char text[48];
    look(0, &color);
    const auto &options = model_->options().spectrum;
    const bool level = scope::logarithmic(options.scale);
    ReadoutText::fit("Pk", spectrum.hasPeak, spectrum.peakHz, "Hz", level ? Layout::CellWidth - Layout::CellGap : Layout::TextWidth,
                     text, sizeof text);
    panels_[0].add(0, text, color);
    if (level) {
        const auto &channel = model_->metadata().channels[options.channel];
        const double voltsPerCode = scope::SpectrumLevel::tipVoltsPerCode(channel);
        const auto shown = scope::SpectrumLevel::shown(options.scale, channel);
        const float codes = spectrum.toneCodes;
        char number[16];
        if (spectrum.hasPeak && codes > 0 &&
            Decimal::fixed(scope::SpectrumLevel::dbfs(codes) + scope::SpectrumLevel::offset(shown, voltsPerCode), 1, number, sizeof number))
            std::snprintf(text, sizeof text, "%s%s", number, scope::SpectrumLevel::unit(shown));
        else std::snprintf(text, sizeof text, "-- %s", scope::SpectrumLevel::unit(shown));
        panels_[0].add(Layout::CellWidth, text, color);
    }
    ReadoutText::fit("", true, (model_->spectrumFrequency(1000) - model_->spectrumFrequency(0)) / 10, "Hz", Layout::TextWidth, text, sizeof text, "/div");
    panels_[1].add(0, text, neutral());
}
#endif
} // namespace openosc::ui
#if !defined(OPENOSC_LITE)
namespace openosc::ui {
// The eye diagram's measurements (docs/EYE_DIAGRAM.md), two to a panel: the first page the eye's height
// and width, then its jitter and Q (or the clock modes' setup and hold); the second the edge times, then
// where the edges cross and the UART line's rate against the one set (or the jitter's peak-to-peak).
void ScopeFooter::eyePage() {
    if (!model_) return;
    const auto options = model_->options().eye();
    const auto r = model_->eyeResult();
    const unsigned data = options.channel & 1;
    const auto &channel = model_->metadata().channels[data];
    double perCode = 0, zero = 0, one = 0;
    if (channel.volts(0, zero) && channel.volts(1, one)) perCode = one - zero;
    const uint32_t dataColor = channelColor(data), other = options.clocked() ? channelColor(data ^ 1) : neutral();
    // No float printf in the firmware (newlib-nano): numbers go through Format and Decimal. Edges faster than
    // the sampling (EyeResult::edgesUnresolved): jitter and edge times are at most ("<"), the width at least (">").
    struct Cell { const char *tag; char value[20]; };
    Cell cells[2][2] = {};
    const char *most = r.edgesUnresolved ? "<" : "", *least = r.edgesUnresolved ? ">" : "";
    const auto none = [](char *v, size_t n) { std::snprintf(v, n, "--"); };
    const auto quantity = [&](char *v, size_t n, bool valid, double value, const char *unit, const char *mark = "") {
        if (!valid) { none(v, n); return; }
        char number[18];
        plot::Format::quantity(value, unit, number, sizeof number, 3);
        std::snprintf(v, n, "%s%s", mark, number);
    };
    const auto fixed = [&](char *v, size_t n, bool valid, double value, unsigned decimals, const char *prefix, const char *suffix) {
        char number[16];
        if (!valid || !Decimal::fixed(value, decimals, number, sizeof number)) { none(v, n); return; }
        std::snprintf(v, n, "%s%s%s", prefix, number, suffix);
    };
    const bool levels = r.levels && perCode > 0;
    if (pages_.eyePage() == 0) {
        cells[0][0].tag = "H"; quantity(cells[0][0].value, 20, levels, r.height * perCode, channel.unit());
        cells[0][1].tag = "W"; fixed(cells[0][1].value, 20, r.timing, r.widthUi, 2, least, "UI");
        if (options.clocked()) {
            cells[1][0].tag = "tsu"; quantity(cells[1][0].value, 20, r.setupHold, r.setup, "s");
            cells[1][1].tag = "th"; quantity(cells[1][1].value, 20, r.setupHold, r.hold, "s");
        } else {
            cells[1][0].tag = "J"; quantity(cells[1][0].value, 20, r.timing, r.jitterRms, "s", most);
            cells[1][1].tag = "Q";
            if (r.levels && r.q >= 99.5) std::snprintf(cells[1][1].value, 20, ">99");
            else fixed(cells[1][1].value, 20, r.levels, r.q, 1, "", "");
        }
    } else {
        cells[0][0].tag = "tr"; quantity(cells[0][0].value, 20, r.rise, r.riseTime, "s", most);
        cells[0][1].tag = "tf"; quantity(cells[0][1].value, 20, r.fall, r.fallTime, "s", most);
        cells[1][0].tag = "X"; fixed(cells[1][0].value, 20, r.crossing, r.crossingPercent, 0, "", "%");
        if (options.clock == plot::EyeClock::Uart && options.bitRate) {
            cells[1][1].tag = "Baud"; fixed(cells[1][1].value, 20, r.baud, r.baudErrorPercent, 2, r.baudErrorPercent > 0 ? "+" : "", "%");
        } else if (options.clocked()) {
            cells[1][1].tag = "J"; quantity(cells[1][1].value, 20, r.timing, r.jitterRms, "s", most);
        } else {
            cells[1][1].tag = "Jpp"; quantity(cells[1][1].value, 20, r.timing, r.jitterPp, "s", most);
        }
    }
    for (unsigned p = 0; p < 2; ++p) {
        const uint32_t color = p ? other : dataColor;
        look(p, &color);
        const uint32_t tag = tagColor(color, theme_->background);
        for (unsigned k = 0; k < 2; ++k) {
            constexpr int Gap = 3; // Between a tag and its value, as the readouts keep it.
            const char *label = cells[p][k].tag;
            const int x = int(k) * Layout::CellWidth;
            const bool narrow = Elements::textWidth(label, 12) + Gap + Elements::textWidth(cells[p][k].value, 12) > Layout::CellWidth - Layout::CellGap;
            const unsigned size = narrow ? 11 : 12;
            panels_[p].add(x, label, tag, size);
            panels_[p].add(x + Elements::textWidth(label, size) + Gap, cells[p][k].value, color, size);
        }
    }
}
} // namespace openosc::ui
#endif
