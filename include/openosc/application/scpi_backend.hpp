#pragma once
#include "ff.h"
#include "openosc/scpi/backend.hpp"
#include "openosc/acquisition/mailbox.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/decode/record_key.hpp"
#include "openosc/generator/arbitrary.hpp"
#endif

namespace openosc {
class ApplicationController;
class InstrumentBackend final : public scpi::Backend {
public:
    explicit InstrumentBackend(ApplicationController &application);
    bool multimeter() const override;
    bool parallel() const override;
    bool parallel(bool enabled) override;
    const ScopeRequest &scopeRequest() const override;
    const scope::FrameMetadata *configuration() const override;
    bool configureScope(const ScopeRequest &) override;
    bool setTrigger(const ScopeRequest &) override;
    bool run(bool single) override;
    bool autoScale() override;
    bool forceTrigger() override;
    uint32_t frameSequence() const override;
    void stop() override;
    bool held() const override;
    bool waiting() const override;
    bool triggered() const override;
    const scope::FrameView *frame(bool refresh) override;
    void releaseFrame() override;
    bool leased() const override { return lease_.valid(); }
    void endSession() override;
#if !defined(OPENOSC_LITE)
    bool frameKey(char *output, size_t capacity) const override;
    bool decodeReport(scpi::DecodeReport &) const override;
    bool decodeSettings(decoding::Settings &settings) const override;
    int16_t configureDecode(const decoding::Settings &settings) override;
    uint32_t decodeExport(int16_t &error) override;
    int decodeMeasure(uint32_t ticket, uint32_t &total) override;
    size_t decodeRead(uint32_t ticket, uint8_t *output, size_t capacity) override;
    void decodeEnd(uint32_t ticket) override;
    int16_t decodeSave() override;
    const char *decodeSaved() const override;
#endif
    const dmm::Result &meter() const override;
    dmm::Function meterFunction() const override;
    DataStatus meterStatus() const override;
    bool selectFunction(dmm::Function) override;
#if !defined(OPENOSC_LITE)
    dmm::TemperatureSettings meterTemperature() const override;
    bool meterTemperature(dmm::TemperatureSettings settings) override;
#endif
    bool setAuto(bool) override;
    bool setRange(unsigned) override;
    bool holdMeter(bool) override;
    bool relativeMeter(bool) override;
#if !defined(OPENOSC_LITE)
    scpi::MeterHold meterHold() const override;
    bool meterHold(const dmm::HoldSettings &settings) override;
    bool armMeterHold() override;
#endif
    dmm::StatisticsView meterStatistics() const override;
    void resetMeterStatistics() override;
    MeasurementMode screen() const override;
    bool screen(MeasurementMode) override;
    bool pressKey(uint32_t key, uint32_t ms) override;
    bool busy() const override;
    uint32_t operationTimeoutMs() const override;
    DataStatus operationStatus() const override;
    generator::Snapshot generator() const override;
    bool configureGenerator(const generator::Settings &) override;
    bool output(bool) override;
#if !defined(OPENOSC_LITE)
    int16_t arbitraryBegin(const void *owner, uint32_t bytes) override;
    void arbitraryByte(const void *owner, uint8_t byte) override;
    int16_t arbitraryCommit(const void *owner) override;
    void arbitraryAbort(const void *owner) override;
    size_t arbitraryRead(uint32_t revision, uint32_t offset, uint8_t *out, size_t size) override;
#endif
    bool generatorStartup() const override;
    bool generatorStartup(bool restore) override;
    InterleaveStatus interleave() const override;
    bool interleaveAuto() override;
    bool interleave(bool on) override;
    bool remote() const override;
    bool remote(bool) override;
    bool performance(PerformanceSnapshot &) const override;
    bool wirelessStatus(char *out, size_t size) const override;
    companion::SignalLevels wirelessSignals() const override;
    companion::BuzzerStatus wirelessBuzzerStatus() const override;
    bool wirelessBuzzer(const companion::BuzzerNote *notes, size_t count) override;
    bool memory(MemorySnapshot &) const override;
    size_t stalls(char *out, size_t size) const override;
    size_t bootTimes(char *out, size_t size) const override;
    size_t meterPacket(const uint8_t *&data) const override;
    uint32_t screenCapture() override;
    void screenEnd(uint32_t ticket) override;
    size_t screenRead(uint32_t ticket, uint32_t offset, uint8_t *out, size_t size) override;
    bool factoryCalibration(FactoryCalibration &) const override;
    bool factoryRecordFormat(FactoryRecordReading &) const override;
    bool calibrationGain(unsigned channel, unsigned range, CalibrationGain &) const override;
    const char *calibrationZero() const override;
    int calibrate(Calibration kind, unsigned channel, unsigned range, double referenceVolts) override;
    bool calibrationProceed() override;
    bool calibrationSave() override;
    void calibrationAbort() override;
    bool calibrationStatus(CalibrationStatus &) override;
    bool recovery() override;
    int recoveryInstall(const char *name) override;
    bool recoveryInstalls() const override;
    int uploadData(const char *name, uint32_t offset, const uint8_t *data, size_t size) override;
    int uploadEnd(uint32_t &bytes, uint32_t &crc) override;
    uint32_t coreMhz() const override;
    int coreMhz(uint32_t mhz) override;
    bool counter(unsigned channel,scope::CounterReading &reading) const override;
    bool shortWindowCounter() const override;
    unsigned screenColumns() const override;
    bool idleSettings(IdleSettings &) const override;
    int setIdle(const IdleSettings &) override;
    int16_t settingRead(const char *path, char *out, size_t size) override;                  // remote/settings.cpp.
    int16_t settingWrite(const char *path, const char *value, bool &capture) override;
#if OPENOSC_PLUGINS
    const char *pluginStatus() const override;
    int16_t pluginCommand(const char *message) override;
    const char *pluginId() const override;
    int16_t pluginField(scpi::PluginField field, unsigned index, bool write, double &value) override;
#endif
    int16_t settingKeys(const char *path, uint32_t start, char *out, size_t size, uint32_t &count, uint32_t &total) override;
    int fileList(const char *folder, uint32_t start, char *out, size_t size, uint32_t &count, uint32_t &total) override;
    int fileOpen(const char *path, uint32_t &bytes) override;
    size_t fileRead(uint32_t at, uint8_t *out, size_t size) override;
    void fileClose() override;
    int fileDelete(const char *path) override;
    scope::CaptureProgress captureProgress() const override;
    // Menus (GitHub #333, remote/menu_backend.cpp): ApplicationController::remoteMenu and remoteAction.
    int16_t menuRead(scpi::Menu menu, const char *name, scpi::MenuRow &row) override;
    int16_t menuOption(scpi::Menu menu, const char *name, unsigned index, char *text, size_t size, unsigned &total) override;
    int16_t menuWrite(scpi::Menu menu, const char *name, const int32_t *value, bool &capture) override;
    int16_t menuAction(scpi::Menu menu, const char *name, bool &capture) override;
    const char *serial() const override { return serial_; }
    const char *version() const override;
#if !defined(OPENOSC_LITE)
    scpi::SpectrumReading spectrumReading() const override;
    scpi::SpectrumDistortionReading spectrumDistortion() const override;
    scpi::BodeReading bodeReading() const override;
#endif
    scpi::InstrumentFeatures instrumentFeatures() const override;
    bool legacyIdentity() const override;
private:
    bool configure(const ScopeRequest &request, bool level); // configureScope and setTrigger: LevelIntent.
    bool leaveForRecovery(const char *install); // SYST:REC (nullptr) and SYST:REC:INST (the image's name).
#if !defined(OPENOSC_LITE)
    // SOUR:ARB:DATA's block, decoded into the generator's stage as it comes (remote/arbitrary.cpp).
    struct ArbitraryStage {
        const void *owner = nullptr; // The session whose block is staged (none: no stage of this backend's).
        generator::ArbitraryBlock block;
    } arbitrary_;
#endif
    ApplicationController &application_;
    scope::FrameLease lease_;
#if !defined(OPENOSC_LITE)
    decoding::RecordKey leaseKey_; // The lease's full key, frozen when it was taken (WAV:KEY?).
    bool decodedRecords() const;   // Complete in RUN: only decoded records are served.
#endif
    bool record(scope::FrameLease &out);
    unsigned host_; // Its slot in DataAccess::frameHosts().
    void demand() const; // This session reads records: the accepted one on show is kept for it.
    uint64_t previousFrameTime_ = 0;
    uint32_t previousFrameSequence_ = 0;
    bool freshFrame_ = false;
    mutable dmm::Result reading_;
    char serial_[25]{};
    FIL file_{};
#if defined(OPENOSC_LITE)
    bool fileOpen_ = false, fileShot_ = false; // The open file counts as a screenshot reader.
#else
    bool fileOpen_ = false, fileShot_ = false, fileCapture_ = false; // The open file counts as a screenshot or a waveform reader.
#endif
};
} // namespace openosc
