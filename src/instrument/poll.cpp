#include "openosc/gd32h737/hot_code.h"
#include "openosc/instrument/data_access.hpp"
#if OPENOSC_PLUGINS
#include "openosc/plugin/session.hpp"
#endif
#include <algorithm>
#include <utility>

namespace openosc {
// The UART stopped and started again in the foreground (dmm::LinkWatchdog's bounded retries).
void DataAccess::restartDmmUart() {
    dmm_.abandon();
#if !defined(OPENOSC_LITE)
    meter_.interruptCharge(); // Readings are lost across the restart.
#endif
    if (uart_.stop()) startMeterUart();
    else reportMeterStatus(DataStatus::HardwareError);
}
// dmm::LinkWatchdog's decision carried out: a silent chip power-cycled, a deferred power-on, a UART restart.
void DataAccess::serviceDmmWatchdog(uint32_t now) {
    using Action = dmm::LinkWatchdog::Action;
    switch (watchdog_.service(now, timeUs_, dmmActivatedAtUs_, uart_.status() == DataStatus::HardwareError,
                              uart_.txStatus() == DataStatus::Busy)) {
    case Action::None: return;
    case Action::RestartUart: restartDmmUart(); return;
    case Action::PowerOn:
        applyMeterPower(true);
#if !defined(OPENOSC_LITE)
        meter_.interruptCharge();
#endif
        dmmActivatedAtUs_ = std::min(dmmActivatedAtUs_, timeUs_);
        startMeterUart(); // A hardware error will be handled by the bounded retries.
        return;
    case Action::PowerOff:
        if (!uart_.stop()) { watchdog_.stopFailed(timeUs_); reportMeterStatus(DataStatus::HardwareError); return; }
        dmm_.abandon();
#if !defined(OPENOSC_LITE)
        meter_.interruptCharge(); // The DMM chip goes off: no reading until it is back.
#endif
        applyMeterPower(false);
        dmmActivatedAtUs_ = timeUs_ + uint64_t(dmm::LinkWatchdog::OffMs) * 1000;
        reportMeterStatus(DataStatus::NoData);
        return;
    }
}
// The streams: no FAT, no UI and no LVGL. Also run while a refresh waits on DMA2D.
bool DataAccess::referenceAllowed() const {
    return generator::ReferencePolicy::allowed({referenceOutputEnabled_, initialized_, active_, stopping_, clockSuspended_,
#if defined(OPENOSC_LITE)
                                                scopeEnabled(), zeroBusy(), false});
#else
                                                scopeEnabled(), zeroBusy(), serial_.enabled()});
#endif
}
#if OPENOSC_BOARD == 706
void DataAccess::serviceModule() {
    if (clockSuspended_) return;
    const bool reference = referenceAllowed();
    generator_.reference(reference);
    bool needed = generator_.enabled() || reference || (keepGeneratorPowered_ && initialized_ && !stopping_);
    if (!generator_.powered()) {
        if (!needed) return;
        frontend_.generatorPower(true);
        generator_.powerUp();
    }
    // Avoid shifting the shared latch during DMM startup (#737). Keep sending the
    // zero waveform in the meantime. A silent meter cannot hold the supply forever.
    constexpr uint32_t MeterStartupUs = 2000000;
    if (!needed && active_ && !stopping_ && meterEnabled() && !watchdog_.off() && timeUs_ < dmmActivatedAtUs_ + MeterStartupUs) {
        const auto &r = meter_.latest();
        needed = !r.sequence || r.timestampUs < dmmActivatedAtUs_ || dmm::Functions::starting(r);
    }
    // A cancelled cold start can stop immediately. Otherwise finish the zero frame
    // or its bounded retries before releasing the UART and cutting the supply.
    if (needed || !generator_.starting()) {
        generator_.service();
        if (needed || generator_.busy()) return;
    }
    generator_.powerDown();
    frontend_.generatorPower(false);
}
#endif
OPENOSC_GD32_HOT_CODE("service") void DataAccess::serviceStreams(uint32_t now) {
    timeUs_ += uint64_t(uint32_t(now - previousTick_)) * 1000;
    previousTick_ = now;
    StorageAdmission::service(now); // A NOR SPI stop that failed is tried again: the barrier goes once it holds.
#if OPENOSC_BOARD == 706
    serviceModule();
#else
#if !defined(OPENOSC_GD32H737)
#if defined(OPENOSC_LITE)
    const bool parkIdle = initialized_ && active_ && !stopping_ && !clockSuspended_ && !zeroBusy();
#else
    const bool parkIdle = initialized_ && active_ && !stopping_ && !clockSuspended_ && !zeroBusy() && !serial_.enabled();
#endif
    generator_.reference(referenceAllowed(), parkIdle);
#else
    generator_.reference(referenceAllowed());
#endif
    generator_.service();
#endif
    followBusLoad(); // After a generator fault too: the plans follow the bus load it leaves.
    if (active_ && !stopping_ && scopeEnabled()) counters_.service(now);
    uart_.service(now);
    capture_.service(now);
    store_.service(now);
    serviceRolling(now);
    serviceScopeFrames(now);
}
void DataAccess::serviceBackground(uint32_t now) {
    if (!initialized_) return;
    serviceStreams(now);
    serviceScopeCapture(now); // A finished capture starts the next one now, not after the frame.
}
void DataAccess::poll(uint32_t now) {
    serviceStreams(now);
    if (active_ && !stopping_ && meterEnabled()) {
        if (receiveErrors_ != uart_.errors() || receiveOverflows_ != uart_.overflows()) {
            framer_.reset();
#if !defined(OPENOSC_LITE)
            meter_.interruptCharge(); // Bytes were lost: the ampere-hour run ends here, its charge stays.
#endif
            receiveErrors_ = uart_.errors();
            receiveOverflows_ = uart_.overflows();
            reportMeterStatus(DataStatus::Overflow);
        }
        uint8_t byte, packet[dmm::Packet::Bytes];
        for (unsigned n = 0; n < 256 && uart_.read(byte); ++n) {
#if !defined(OPENOSC_LITE)
            const uint32_t rejected = framer_.rejected();
#endif
            const bool framed = framer_.push(byte, packet);
#if !defined(OPENOSC_LITE)
            if (framer_.rejected() != rejected) meter_.interruptCharge(); // A packet failed its check: a reading lost.
#endif
            if (!framed) continue;
            watchdog_.packet(timeUs_);
#if !defined(OPENOSC_LITE)
            const dmm::Result previous = meter_.recorded(); // This packet can prove it real (Session::released).
            const auto previousFunction = meterFunction();
#endif
            if (meter_.accept(packet, sizeof packet, timeUs_, dmm_.functionPending(meter_.latest()))) {
                reportMeterStatus(meter_.latest().primary.status);
#if OPENOSC_PLUGINS
                plugin::Session::meterPacket(*this, now);
#endif
#if !defined(OPENOSC_LITE)
                const auto &reading = meter_.recorded();
                if (logger_.active())
                    logger_.append(reading, meter_.userHeld(), meter_.currentLoop() ? &meter_.currentLoopSettings() : nullptr,
                                   &meter_.temperatureSettings());
                // The session log summarises readings, so it takes the settled ones; the log above has every packet.
                const auto offset = meter_.temperatureSettings().offsetDeciC;
                if (meter_.released()) session_.observe(previous, previousFunction, thermocoupleType(), temperatureSensor(), offset);
                if (meter_.settled()) session_.observe(reading, meterFunction(), thermocoupleType(), temperatureSensor(), offset);
#endif
            }
        }
#if !defined(OPENOSC_LITE)
        meter_.service(timeUs_); // The hold mode's countdown and freshness, with or without packets.
#endif
        serviceDmmWatchdog(now);
        dmm_.service(uart_, meter_.latest(), now);
#if !defined(OPENOSC_LITE)
        serviceTemperatureSensor();
#endif
    }
    if (dmmClosing_) serviceDmmClose(now); // Finish the pending key pair before stopping the UART.
    else if (exitToVoltage_.active()) serviceExitToVoltage(now);
#if !defined(OPENOSC_LITE)
    if (recordPending_ && !stopping_) {
        scope::FrameLease lease;
        if (timeUs_ >= recordDeadlineUs_) { recordStatus_ = DataStatus::Timeout; recordPending_ = false; }
        else if (acquireScope(lease)) {
            if (!recorder_.begin(std::move(lease), recordFormat_, &arena_))
                recordStatus_ = recorder_.status();
            recordPending_ = false;
        }
    }
    const bool recording = recorder_.busy();
    recorder_.service();
    if (recording && !recorder_.busy()) recordStatus_ = recorder_.status();
    logger_.service();
    session_.service(timeUs_); // Time and the commit, also while stopping (beginShutdown ended it).
    if (active_ && !stopping_ && meterEnabled()) serial_.service(meter_.latest(),now);
#endif
    serviceZero(now);
    serviceScopeCapture(now);
}
} // namespace openosc
