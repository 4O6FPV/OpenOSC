#pragma once
#include "openosc/decode/record_key.hpp"
#include "openosc/plugin/abi.h"
#include "openosc/plugin/cues.hpp"

namespace openosc {
class DataAccess;
namespace plugin {
// Host-owned state for the active extension. Shares the legacy picture's storage, never the guest page.
// Sequence, bounds and permissions used to commit a reply come from here, not from the guest's inputs.
class Extension {
public:
    explicit Extension(uint32_t ports, unsigned minor = 3);
    void instrument(uint32_t mode, uint32_t flags, double frequency);
    bool observe(DataAccess &data, uint32_t now, bool visible);
    bool observing() const { return observing_; }
    const OscMenu *menu(unsigned parameter) const {
        for (unsigned i = 0; i < menus_; ++i)
            if (menu_[i].parameter == parameter) return &menu_[i];
        return nullptr;
    }
    const OscReadout *recorded(uint32_t sequence) const {
        return recorded_.label[0] && sequence == recordedSequence_ ? &recorded_ : nullptr;
    }
    bool recordingGap() const { return recordedGap_; }
    MeterCues &cues() { return cues_; }
    bool has(uint32_t any) const { return event_.ports & any; }
    bool same(const scope::FrameMetadata &frame) const;
    bool matches(const scope::FrameMetadata &frame) const { return published_ && same(frame); }
    unsigned traceCount() const { return published_ ? points_ : 0; }
    const OscPoint &point(unsigned i) const { return pointsData_[i]; }
    unsigned markerCount() const { return published_ ? markers_ : 0; }
    const OscMarker &marker(unsigned i) const { return markersData_[i]; }
    unsigned packetCount() const { return published_ ? packets_ : 0; }
    const OscPacket &packet(unsigned i) const { return packetsData_[i]; }
    unsigned lost() const { return published_ ? lost_ : 0; }
    unsigned widgetCount() const { return widgets_; }
    const OscWidget &widget(unsigned i) const { return widgetsData_[i]; }

    // Coalesce inputs in bounded mailboxes. Only the main loop calls the module.
    void key(uint32_t code);
    unsigned meterKey() const { return meterKey_; }
    void cycleMeterKey() { meterKey_ = (meterKey_ + 1) % 5; }
    bool cursors(uint32_t a, uint32_t b);
    void settings();
    void spectrum(const float *amplitude, unsigned bins, double binHz, uint32_t revision);
    bool command(const char *message);
    const OscControl *control() const { return control_.op ? &control_ : nullptr; }
    void complete(uint32_t result);
    void revoke();
    uint8_t *store() { return store_; }
    uint32_t &storeSize() { return event_.store_size; }

    bool next(DataAccess &data, uint32_t now);
    void beginRecord(const scope::FrameMetadata &frame);
    void cancelRecord() { published_ = false; }
    void prepare(uint8_t *page, const OscInput &input, uint8_t previous);
    const char *accept(const uint8_t *page, const OscInput &input, bool done, bool armed);
    uint32_t kind() const { return event_.kind; }
private:
    bool meter(DataAccess &data);
    const char *options(const OscOptions &options, bool done);
    const char *recordOutput(const OscReply &out, uint32_t total);
    const char *panel(const OscReply &out);
    const char *request(const OscControl &request, bool armed);

    // The old overlay is withdrawn before its storage is reused. Never publish a partial job.
    OscPoint pointsData_[OSC_TRACE_POINTS];
    OscMarker markersData_[OSC_MARKERS];
    OscPacket packetsData_[OSC_PACKETS];
    OscWidget widgetsData_[OSC_WIDGETS];
    unsigned points_ = 0, markers_ = 0, packets_ = 0, widgets_ = 0, lost_ = 0;
    decoding::RecordKey frame_{};
    OscEvent event_{};
    OscControl control_{};
    OscMenu menu_[OSC_MENUS]{};
    unsigned menus_ = 0;
    OscReadout recorded_{};
    uint32_t recordedSequence_ = 0;
    bool recordedGap_ = false;
    MeterCues cues_;
    OscInstrument instrument_{};
    uint32_t edgeOffset_ = 0, edgeStart_ = OSC_NO_TRIGGER;
    uint8_t falling_ = 128, rising_ = 128;
    bool observing_ = false, extended_ = false, instrumentChanged_ = false, edgeLevel_ = false, initialLevel_ = false;
    uint8_t store_[OSC_STORE_BYTES]{};
    uint8_t meterKey_ = 0;
    uint32_t key_ = 0, result_ = 0, op_ = 0, lastTick_ = 0, fftRevision_ = 0;
    uint64_t meterTime_ = 0;
    bool start_ = true, changed_ = false, published_ = false, fft_ = false;
    bool haveMeter_ = false, haveFft_ = false, gap_ = true;
};
} // namespace plugin
} // namespace openosc
