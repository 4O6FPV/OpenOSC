#pragma once
#include "openosc/decode/result.hpp"

namespace openosc::decoding {
// The running plugin that decodes (OSC_PORT_DECODER, docs/PLUGINS.md) as a source of the decoder beside its
// protocols (Protocol::Plugin): chosen by its name in the same list, and there only while it runs. The plugin
// works on the Scope's newest record a slice a pass; DecodeJob keeps that record until its packets are here,
// then publishes them as the events of a ResultSet, so the views, the CSV and the hosts read them as any
// other result. Nothing of the plugin is kept: the packets, its name and its channel are copied into the set.
struct PluginSource {
#if OPENOSC_PLUGINS
    static const char *name();  // nullptr: no such plugin runs.
    static uint32_t revision(); // Changes with the plugin's packets, its settings and its status.
    // The plugin's name and channel into a set just reset.
    static void begin(ResultSet &set);
    // The packets of `record` into that set. Done: they are there. Decoding: the plugin works on this record.
    // Idle: it does not now. Else why it has none: ChannelOff, Unsupported, Cancelled (it is gone).
    static DecodeStatus read(const scope::FrameMetadata &record, ResultSet &set);
    static bool changed(const ResultSet &set); // The plugin has another result of the set's record now.
#else
    static const char *name() { return nullptr; }
    static uint32_t revision() { return 0; }
    static void begin(ResultSet &) {}
    static DecodeStatus read(const scope::FrameMetadata &, ResultSet &) { return DecodeStatus::Cancelled; }
    static bool changed(const ResultSet &) { return false; }
#endif
    // The plugin a result is of ("" for a protocol's), also once it runs no more.
    static const char *name(const ResultSet &set) {
        return set.protocol() == Protocol::Plugin ? reinterpret_cast<const char *>(set.pool(0)) : "";
    }
};
} // namespace openosc::decoding
