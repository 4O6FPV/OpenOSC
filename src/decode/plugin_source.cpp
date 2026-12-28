#if OPENOSC_PLUGINS
#include "openosc/decode/plugin_source.hpp"
#include "openosc/decode/protocols/types.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/session.hpp"
#include <cstring>

namespace openosc::decoding {
namespace {
const plugin::Extension *decoder() {
    const auto *extension = plugin::Session::instance().extension();
    return extension && extension->has(OSC_PORT_DECODER) ? extension : nullptr;
}
uint8_t channel() { return plugin::Session::instance().channel() == OSC_SOURCE_SCOPE_CH2; }
unsigned length(const OscPacket &packet) { return unsigned(strnlen(packet.text, sizeof packet.text)); }
// A packet's last point is its own; an event ends where the next one may begin. All the texts at their longest
// are more than the pool holds: the last ones are then cut, and marked so.
void append(ResultSet &set, const OscPacket &packet) {
    DecodeEvent e;
    e.kind = protocols::PluginPacket;
    e.first = packet.first; e.last = packet.last + 1;
    e.field = packet.value; e.aux = packet.flags;
    e.format = DecodeEvent::Bytes;
    const unsigned wanted = length(packet);
    unsigned bytes = wanted;
    while (bytes && (e.payload = set.reserve(bytes)) == 0xFFFF) --bytes;
    if (bytes) std::memcpy(set.pool(e.payload), packet.text, bytes);
    e.count = uint8_t(bytes);
    if (bytes < wanted) e.flags = protocols::Truncated;
    set.append(e);
}
bool same(const ResultSet &set, const DecodeEvent &e, const OscPacket &packet) {
    const unsigned bytes = length(packet);
    return e.first == packet.first && e.last == packet.last + 1 && e.field == packet.value && e.aux == packet.flags &&
           (e.flags & protocols::Truncated ? e.count < bytes : e.count == bytes) &&
           (!e.count || !std::memcmp(set.pool(e.payload), packet.text, e.count));
}
} // namespace
const char *PluginSource::name() { return decoder() ? plugin::Session::instance().manifest()->name : nullptr; }
uint32_t PluginSource::revision() { return plugin::Session::instance().revision(); }
void PluginSource::begin(ResultSet &set) {
    const char *text = name();
    if (!text) text = "";
    const unsigned bytes = unsigned(std::strlen(text)) + 1; // name(set) reads it at the pool's start.
    std::memcpy(set.pool(set.reserve(bytes)), text, bytes);
    set.channel = channel();
}
DecodeStatus PluginSource::read(const scope::FrameMetadata &record, ResultSet &set) {
    const auto *extension = decoder();
    if (!extension) return DecodeStatus::Cancelled;
    if (!extension->matches(record)) {
        const auto &session = plugin::Session::instance();
        // The session is through with this record without a result: it refused it.
        if (session.record() == record.sequence)
            return record.channels[channel()].enabled ? DecodeStatus::Unsupported : DecodeStatus::ChannelOff;
        return extension->same(record) && session.working() ? DecodeStatus::Decoding : DecodeStatus::Idle;
    }
    set.channel = channel(); // Another one may have been chosen while the record was kept.
    for (unsigned i = 0; i < extension->packetCount(); ++i) append(set, extension->packet(i));
    set.dropped = extension->lost();
    set.processed = set.samples;
    return DecodeStatus::Done;
}
bool PluginSource::changed(const ResultSet &set) {
    const auto *extension = decoder();
    if (!extension || plugin::Session::instance().record() != set.key().sequence) return false;
    if (set.status != DecodeStatus::Done || set.channel != channel() || set.dropped != extension->lost() ||
        set.count() != extension->packetCount()) return true;
    for (unsigned i = 0; i < set.count(); ++i)
        if (!same(set, set.event(i), extension->packet(i))) return true;
    return false;
}
} // namespace openosc::decoding
#endif
