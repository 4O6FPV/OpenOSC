#if OPENOSC_PLUGINS
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/text.hpp"
#include "openosc/instrument/data_access.hpp"
#include "openosc/measurement/dmm/function.hpp"
#include "openosc/measurement/dmm/ranges.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace openosc::plugin {
namespace {
uint32_t source(const dmm::Result &r) {
    switch (r.primary.quantity) {
    case Quantity::Voltage: return r.kind == dmm::Kind::Ac ? OSC_SOURCE_AC_VOLTAGE : OSC_SOURCE_DC_VOLTAGE;
    case Quantity::Current: return r.kind == dmm::Kind::Ac ? OSC_SOURCE_AC_CURRENT : OSC_SOURCE_DC_CURRENT;
    case Quantity::Resistance: return r.kind == dmm::Kind::Continuity ? OSC_SOURCE_CONTINUITY : OSC_SOURCE_RESISTANCE;
    case Quantity::Capacitance: return OSC_SOURCE_CAPACITANCE;
    case Quantity::Temperature: return OSC_SOURCE_TEMPERATURE;
    case Quantity::Frequency: return OSC_SOURCE_FREQUENCY;
    default: return 0;
    }
}
uint8_t functionCode(dmm::Function function) {
    using F = dmm::Function;
    static constexpr uint8_t codes[] = {
        OSC_DMM_DC_V, OSC_DMM_AC_V, OSC_DMM_OHM, OSC_DMM_CONTINUITY, OSC_DMM_DIODE, OSC_DMM_CAPACITANCE,
        OSC_DMM_DC_A, OSC_DMM_AC_A, OSC_DMM_DC_MV, OSC_DMM_AC_MV, OSC_DMM_DC_MA, OSC_DMM_AC_MA,
        OSC_DMM_TEMPERATURE, OSC_DMM_LOOP, OSC_DMM_UNKNOWN
    };
    static_assert(sizeof codes == unsigned(F::Unknown) + 1);
    return codes[unsigned(function)];
}
uint8_t readingState(bool enabled, DataStatus status, const dmm::Result &r) {
    if (!enabled) return OSC_READING_OFF;
    if (status == DataStatus::Stale) return OSC_READING_STALE;
    if (status == DataStatus::NoData) return OSC_READING_MISSING;
    if (r.primary.status == DataStatus::Overload) return OSC_READING_OVERLOAD;
    if (r.primary.status == DataStatus::NoReading) return OSC_READING_TRANSITION;
    return r.primary.valid() ? OSC_READING_OK : OSC_READING_INVALID;
}
uint32_t permission(uint32_t op) {
    switch (op) {
    case OSC_CONTROL_TIMEBASE: case OSC_CONTROL_TRIGGER: case OSC_CONTROL_AUTO: return OSC_PORT_CAPTURE;
    case OSC_CONTROL_RANGE: return OSC_PORT_RANGE;
    case OSC_CONTROL_FREQUENCY: return OSC_PORT_GENERATOR;
    case OSC_CONTROL_SINGLE: return OSC_PORT_SINGLE;
    case OSC_CONTROL_RESTORE: return OSC_PORT_CAPTURE | OSC_PORT_RANGE | OSC_PORT_GENERATOR | OSC_PORT_SINGLE;
    default: return 0;
    }
}
bool inside(int x, int y) { return x >= 0 && y >= 0 && x < int(OSC_CANVAS_WIDTH) && y < int(OSC_CANVAS_HEIGHT); }
} // namespace

Extension::Extension(uint32_t ports, unsigned minor) : extended_(minor == 5) {
    instrument_.raw_value = NAN;
    event_.ports = ports;
    event_.cursor_a = event_.cursor_b = OSC_NO_TRIGGER;
    event_.meter_value = event_.meter_secondary = NAN;
}
void Extension::key(uint32_t code) {
    if (has(OSC_PORT_KEY) && code && code <= 4) key_ = code;
}
bool Extension::command(const char *message) {
    if (!has(OSC_PORT_COMMAND) || !message || !*message || event_.command[0]) return false;
    size_t size = 0;
    for (; message[size]; ++size)
        if (size >= sizeof event_.command - 1 || message[size] < ' ' || message[size] > '~') return false;
    std::memcpy(event_.command, message, size + 1);
    return true;
}
void Extension::settings() {
    changed_ = true;
    published_ = false;
    cues_.install(nullptr, 0);
    recorded_ = {};
    widgets_ = 0;
    haveMeter_ = false;
    gap_ = true;
}
bool Extension::cursors(uint32_t a, uint32_t b) {
    if (!has(OSC_PORT_CURSORS) || (event_.cursor_a == a && event_.cursor_b == b)) return false;
    event_.cursor_a = a;
    event_.cursor_b = b;
    changed_ = true;
    published_ = false;
    return true;
}
void Extension::spectrum(const float *amplitude, unsigned bins, double binHz, uint32_t revision) {
    if (!has(OSC_PORT_FFT) || !amplitude || !bins || (haveFft_ && revision == fftRevision_)) return;
    haveFft_ = fft_ = true;
    fftRevision_ = revision;
    event_.fft_hz = binHz * bins / OSC_FFT_BANDS;
    for (unsigned i = 0; i < OSC_FFT_BANDS; ++i) {
        const unsigned first = i * bins / OSC_FFT_BANDS;
        const unsigned last = std::max(first + 1, (i + 1) * bins / OSC_FFT_BANDS);
        event_.bands[i] = *std::max_element(amplitude + first, amplitude + last);
    }
}
void Extension::complete(uint32_t result) {
    if (!control_.op) return;
    op_ = control_.op;
    result_ = result;
    control_ = {};
}
void Extension::revoke() {
    complete(OSC_RESULT_DENIED);
    event_.command[0] = 0;
    key_ = 0;
}
void Extension::instrument(uint32_t mode, uint32_t flags, double frequency) {
    if (!has(OSC_PORT_INSTRUMENT)) return;
    auto &i = instrument_;
    if (i.mode == mode && i.generator_flags == flags && i.frequency_hz == frequency) return;
    i.mode = mode;
    i.generator_flags = flags;
    i.frequency_hz = frequency;
    instrumentChanged_ = true;
}
bool Extension::observe(DataAccess &data, uint32_t now, bool visible) {
    if (!has(OSC_PORT_CUES)) return false;
    observing_ = visible;
    const auto &meter = data.meter();
    const auto &r = meter.live();
    if (!visible || !data.meterEnabled() || meter.held() || meter.holding() || meter.relative().active() ||
        r.peerRelative || !r.primary.valid() || r.sequence != meter.latest().sequence ||
        meter.status(data.nowUs(), 2000000) != DataStatus::Ok) return cues_.reset();
    return cues_.update(now, r.sequence, functionCode(meter.functionOf(r)), source(r), r.primary.si);
}
bool Extension::meter(DataAccess &data) {
    if (!has(OSC_PORT_METER)) return false;
    const auto &meter = data.meter();
    const auto status = data.meterEnabled() ? meter.status(data.nowUs(), 2000000) : DataStatus::NoData;
    // Follow the DMM's converted quantity (including clamps and thermocouples) beneath HOLD.
    const auto &r = has(OSC_PORT_LIVE) ? meter.live() : meter.displayed();
    const bool stale = status == DataStatus::NoData || status == DataStatus::Stale;
    const bool relative = r.peerRelative || meter.relative().matches(r);
    uint32_t flags = 0;
    if (!stale && r.primary.valid() && source(r)) flags |= OSC_METER_VALID;
    if (meter.held()) flags |= OSC_METER_HELD;
    if (r.range == dmm::RangeMode::Auto) flags |= OSC_METER_AUTO;
    if (relative) flags |= OSC_METER_RELATIVE;
    if (r.kind == dmm::Kind::Ac) flags |= OSC_METER_AC;
    bool transition = false;
    if (extended_) {
        auto &i = instrument_;
        const auto function = functionCode(meter.functionOf(r));
        unsigned index = 0;
        i.full_scale = dmm::Ranges::fullScale(r, &index);
        const unsigned range = i.full_scale ? index + 1 : 0;
        const auto state = readingState(data.meterEnabled(), status, r);
        transition = function != i.function || range != i.range || state != i.status;
        i.function = function;
        i.range = range;
        i.status = state;
        const auto &raw = meter.latest();
        const bool paired = !stale && raw.sequence == r.sequence && raw.timestampUs == r.timestampUs;
        i.raw_value = paired && raw.primary.valid() ? raw.primary.si : NAN;
        i.raw_source = paired ? source(raw) : 0;
        i.secondary_source = !stale && r.secondary.valid() && r.secondary.quantity == Quantity::Frequency ? OSC_SOURCE_FREQUENCY : 0;
    }
    if (!transition && haveMeter_ && meterTime_ == r.timestampUs && event_.meter_sequence == r.sequence &&
        (event_.meter_flags & ~uint32_t(OSC_METER_GAP)) == flags && event_.meter_source == source(r) &&
        (!(flags & OSC_METER_VALID) || event_.meter_value == r.primary.si)) return false;
    const bool gap = transition || gap_ || stale || r.timestampUs <= meterTime_ || r.timestampUs - meterTime_ > 2000000 ||
                     r.sequence != event_.meter_sequence + 1 || event_.meter_source != source(r);
    haveMeter_ = true;
    gap_ = !(flags & OSC_METER_VALID);
    meterTime_ = r.timestampUs;
    event_.meter_flags = flags | (gap ? unsigned(OSC_METER_GAP) : 0U);
    event_.meter_source = source(r);
    event_.meter_ms = uint32_t(r.timestampUs / 1000);
    event_.meter_sequence = r.sequence;
    event_.meter_value = flags & OSC_METER_VALID ? r.primary.si : NAN;
    event_.meter_secondary = !stale && r.secondary.valid() ? r.secondary.si : NAN;
    return true;
}
bool Extension::next(DataAccess &data, uint32_t now) {
    event_.key = event_.result = event_.operation = 0;
    if (start_) { start_ = false; lastTick_ = now; event_.kind = OSC_EVENT_START; }
    else if (changed_) { changed_ = false; event_.kind = OSC_EVENT_SETTINGS; }
    else if (result_) {
        event_.kind = OSC_EVENT_RESULT;
        event_.result = std::exchange(result_, 0);
        event_.operation = op_;
    } else if (key_) { event_.kind = OSC_EVENT_KEY; event_.key = std::exchange(key_, 0); }
    else if (*event_.command) event_.kind = OSC_EVENT_COMMAND;
    else if (meter(data)) event_.kind = OSC_EVENT_METER;
    else if (instrumentChanged_) { instrumentChanged_ = false; event_.kind = OSC_EVENT_INSTRUMENT; }
    else if (fft_) { fft_ = false; event_.kind = OSC_EVENT_FFT; }
    else if (has(OSC_PORT_TIMER) && now - lastTick_ >= 250) {
        lastTick_ = now;
        event_.kind = OSC_EVENT_TIMER;
    } else return false;
    return true;
}
bool Extension::same(const scope::FrameMetadata &frame) const {
    return frame_.valid && frame_.sequence == frame.sequence && frame_.timestampUs == frame.timestampUs &&
           frame_ == decoding::RecordKey::of(frame, 0);
}
void Extension::beginRecord(const scope::FrameMetadata &frame) {
    edgeOffset_ = 0;
    edgeStart_ = OSC_NO_TRIGGER;
    frame_ = decoding::RecordKey::of(frame, 0);
    published_ = false;
    points_ = markers_ = packets_ = lost_ = 0;
    event_.kind = OSC_EVENT_RECORD;
    event_.key = event_.result = event_.operation = 0;
}
namespace {
void moments(OscEvent &e, const OscInput &input, const OscContext &other) {
    if (!(other.flags & OSC_CONTEXT_OTHER) || !input.volts_per_code || !other.other_per_code) return;
    const bool gated = e.cursor_a < input.total && e.cursor_b < input.total;
    const uint32_t first = gated ? std::max(input.offset, std::min(e.cursor_a, e.cursor_b)) : input.offset;
    const uint32_t limit = gated ? std::min(input.offset + input.count, std::max(e.cursor_a, e.cursor_b) + 1)
                                 : input.offset + input.count;
    for (uint32_t at = first; at < limit; ++at) {
        const auto i = at - input.offset;
        const double x = input.volts_offset + input.samples[i] * input.volts_per_code;
        const double y = other.other_offset + other.other[i] * other.other_per_code;
        const double xy = x * y;
        if (!e.pair_count || xy > e.peak_xy) { e.peak_xy = xy; e.peak_index = at; }
        e.sum_xx += x * x;
        e.sum_xy += xy;
        e.sum_yy += y * y;
        ++e.pair_count;
    }
}
} // namespace
void Extension::prepare(uint8_t *page, const OscInput &input, uint8_t previous) {
    auto &e = *reinterpret_cast<OscEvent *>(page + OSC_EVENT_OFFSET);
    std::memcpy(&e, &event_, sizeof e);
    if (extended_) {
        std::memcpy(page + OSC_INSTRUMENT_OFFSET, &instrument_, sizeof instrument_);
        std::memset(page + OSC_OPTIONS_OFFSET, 0, sizeof(OscOptions));
    }
    if (event_.kind == OSC_EVENT_COMMAND) std::memset(event_.command, 0, sizeof event_.command);
    else std::memset(e.command, 0, sizeof e.command);
    if (input.count && has(OSC_PORT_EDGES)) {
        // OSC_AGAIN must see the same crossings, even if the block began inside the dead band.
        if (input.offset == edgeStart_) edgeLevel_ = initialLevel_;
        else if (!input.offset || input.offset != edgeOffset_)
            edgeLevel_ = (input.offset ? previous : input.samples[0]) >= rising_;
        edgeStart_ = input.offset;
        e.initial_level = initialLevel_ = edgeLevel_;
        edgeOffset_ = input.offset + input.count;
        for (uint32_t i = 0; i < input.count; ++i) {
            const uint32_t next = input.samples[i] >= (edgeLevel_ ? falling_ : rising_);
            if (next != edgeLevel_) e.edges[e.edge_count++] = {input.offset + i, next};
            edgeLevel_ = next;
        }
    }
    if (input.count && has(OSC_PORT_STATS)) {
        uint32_t sum = 0, squares = 0;
        uint8_t low = 255, high = 0;
        for (uint32_t i = 0; i < input.count; ++i) {
            const auto x = input.samples[i];
            low = std::min(low, x); high = std::max(high, x);
            sum += x; squares += x * x;
        }
        e.minimum = low; e.maximum = high;
        e.mean = double(sum) / input.count;
        e.rms = std::sqrt(double(squares) / input.count);
        if (has(OSC_PORT_DUAL)) moments(e, input, *reinterpret_cast<const OscContext *>(page + OSC_CONTEXT_OFFSET));
    }
    if (has(OSC_PORT_STORE)) std::memcpy(page + OSC_STORE_OFFSET, store_, sizeof store_);
    std::memset(page + OSC_REPLY_OFFSET, 0, sizeof(OscReply));
}
const char *Extension::recordOutput(const OscReply &out, uint32_t total) {
    if ((out.point_count && !has(OSC_PORT_TRACE)) || (out.marker_count && !has(OSC_PORT_MARKER)) ||
        (out.packet_count && !has(OSC_PORT_DECODER))) return "Undeclared record output";
    if (out.point_count > OSC_STEP_POINTS || out.point_count > OSC_TRACE_POINTS - points_ ||
        out.marker_count > OSC_STEP_MARKERS || out.marker_count > OSC_MARKERS - markers_ ||
        out.packet_count > OSC_STEP_PACKETS) return "Too many record outputs";
    for (uint32_t i = 0; i < out.point_count; ++i) {
        const auto &p = out.points[i];
        if (p.index >= total || !std::isfinite(p.value) || (points_ && pointsData_[points_ - 1].index >= p.index))
            return "Invalid trace point";
        pointsData_[points_++] = p;
    }
    for (uint32_t i = 0; i < out.marker_count; ++i) {
        const auto &m = out.markers[i];
        if (m.index >= total || !text(m.text)) return "Invalid marker";
        markersData_[markers_++] = m;
    }
    for (uint32_t i = 0; i < out.packet_count; ++i) {
        const auto &p = out.packets[i];
        if (p.first > p.last || p.last >= total || !text(p.text) ||
            (packets_ && packetsData_[packets_ - 1].first > p.first)) return "Invalid decoder packet";
        if (packets_ == OSC_PACKETS) ++lost_;
        else packetsData_[packets_++] = p;
    }
    return nullptr;
}
const char *Extension::panel(const OscReply &out) {
    if (!has(OSC_PORT_PANEL) || out.clear_panel > 1 || out.widget_count > OSC_STEP_WIDGETS)
        return "Invalid panel request";
    if (out.clear_panel) widgets_ = 0;
    if (out.widget_count > OSC_WIDGETS - widgets_) return "Too many widgets";
    for (uint32_t i = 0; i < out.widget_count; ++i) {
        const auto &w = out.widgets[i];
        if (!inside(w.x, w.y) || !inside(w.x2, w.y2) || w.rgb > 0xffffff ||
            w.kind < OSC_WIDGET_TEXT || w.kind > OSC_WIDGET_BOX || !text(w.text)) return "Invalid widget";
        widgetsData_[widgets_++] = w;
    }
    return nullptr;
}
const char *Extension::request(const OscControl &request, bool armed) {
    if (!has(permission(request.op)) || !std::isfinite(request.value) || control_.op ||
        (request.op == OSC_CONTROL_RANGE && request.channel != 1 && request.channel != 2))
        return "Invalid control request";
    control_ = request;
    if (!armed) complete(OSC_RESULT_DENIED);
    return nullptr;
}
const char *Extension::options(const OscOptions &o, bool done) {
    if (!o.set) return nullptr;
    if (!done || (event_.kind != OSC_EVENT_START && event_.kind != OSC_EVENT_SETTINGS) ||
        (o.set & ~uint32_t(OSC_SET_RULES | OSC_SET_EDGES | OSC_SET_MENUS))) return "Invalid extension options";
    if (o.set & OSC_SET_MENUS) {
        if (event_.kind != OSC_EVENT_START || o.menu_count > OSC_MENUS) return "Invalid plugin menus";
        for (unsigned i = 0; i < o.menu_count; ++i) {
            const auto &m = o.menus[i];
            if (m.parameter >= OSC_BLOCK_PARAMS || menu(m.parameter) || m.count < 2 || m.count > OSC_CHOICES)
                return "Invalid plugin menu";
            for (unsigned j = 0; j < m.count; ++j)
                if (!*m.labels[j] || !text(m.labels[j])) return "Invalid plugin choice";
            menu_[menus_++] = m;
        }
    }
    if (o.set & OSC_SET_EDGES) {
        if (!has(OSC_PORT_THRESHOLD) || !o.falling || o.falling > o.rising || o.rising > 255)
            return "Invalid edge thresholds";
        falling_ = o.falling;
        rising_ = o.rising;
    }
    if (o.set & OSC_SET_RULES) {
        if (!has(OSC_PORT_CUES) || o.rule_count > OSC_RULES) return "Invalid meter rules";
        for (unsigned i = 0; i < o.rule_count; ++i)
            if (!MeterCues::valid(o.rules[i], has(OSC_PORT_SOUND))) return "Invalid meter rule";
        cues_.install(o.rules, o.rule_count);
    }
    return nullptr;
}
const char *Extension::accept(const uint8_t *page, const OscInput &input, bool done, bool armed) {
    const auto &out = *reinterpret_cast<const OscReply *>(page + OSC_REPLY_OFFSET);
    if (extended_) {
        const auto &o = *reinterpret_cast<const OscOptions *>(page + OSC_OPTIONS_OFFSET);
        if (const char *why = options(o, done)) return why;
    }
    if (const char *why = recordOutput(out, input.total)) return why;
    if (!done && (out.widget_count || out.clear_panel || out.store_size || out.control.op)) return "Unfinished output";
    if (!done) return nullptr;
    if (out.widget_count || out.clear_panel) {
        if (const char *why = panel(out)) return why;
    }
    if (out.store_size) {
        if (!has(OSC_PORT_STORE) || out.store_size > sizeof store_) return "Invalid plugin data";
        event_.store_size = out.store_size;
        std::memcpy(store_, page + OSC_STORE_OFFSET, out.store_size);
    }
    if (out.control.op) {
        if (const char *why = request(out.control, armed)) return why;
    }
    if (event_.kind == OSC_EVENT_METER && has(OSC_PORT_RECORDER)) {
        // Only the readout written for this measurement, never a sticky result from a previous call.
        const auto &output = *reinterpret_cast<const OscOutput *>(page + OSC_OUTPUT_OFFSET);
        recorded_ = output.readout_count ? output.readouts[0] : OscReadout{};
        recordedSequence_ = event_.meter_sequence;
        recordedGap_ = event_.meter_flags & OSC_METER_GAP;
    }
    if (event_.kind == OSC_EVENT_RECORD) published_ = true;
    return nullptr;
}
} // namespace openosc::plugin
#endif
