#pragma once
#include "openosc/decode/settings.hpp"
#include "openosc/ui/editors/property_list.hpp"

namespace openosc::ui {
// Analyze > Decoder (and F1 Protocol / F2 View on the decoder's screen): decoding::Settings, each
// committed field taken at once by the controller (saved, the job reconfigured; no Apply). Three pages:
// Main: Protocol, View, Update, Protocol settings (its value: the source and the main rate), Thresholds
// and Save CSV (the result it saves named as its value; an action the controller runs). Protocol settings:
// the protocol's own rows (lines, rates, formats, roles, LIN lengths, CAN source and the nominal and data
// rates and sample points of Classical CAN and ISO CAN FD, the RS-485 / DMX512 source and polarity).
// Thresholds: each line's threshold named by its role (RX, SDA, SCL, SCLK, data, RXD, CANH-CANL, CH1-CH2,
// RO), the hysteresis (Auto: 10 % of each line's swing in the record; Manual: its width in mV, a row of
// its own) and the minimum pulse; none for the DCF77 carrier's envelope. Protocol Off leaves the
// decoder; Live (no accepted snapshot) is listed and refused with its reason. A running plugin that decodes
// (PluginSource) is listed last, by its name: its parameters are on its own card, so only View and Save CSV stay.
// Numbers: rates step through the standard ones with Up/Down and by 1 % with Left/Right (the UART
// and CRSF baud: to the neighbour of three significant digits or a standard rate, reversible on that
// scale, an off-scale rate snaps to it); thresholds
// by 100 mV / 1 mV; the SPI pause through 1-2-5 / 1 %. The CAN data rate is never below the nominal:
// raising the nominal raises it with it.
class DecoderProperties final : public PropertyList {
public:
    enum class Row : uint8_t {
        Protocol, View, Update,
        Line, UartBaud, DetectBaud, DataBits, Parity, StopBits, BitOrder, IdleLevel, UartFormat, // UART and shared line selection.
        Sda,                                                                     // I2C
        Sclk, SpiMode, WordBits, SpiOrder, WordStart, PauseNs, ManualStart,      // SPI
        LinBaud, LinChecksum, LinId, LinLength,                                  // LIN
        CanSource, CanBitrate, SamplePoint, DataBitrate, DataSamplePoint,        // CAN (Classical and ISO CAN FD)
        Rs485Source, Polarity,                                                   // RS-485, DMX512, Modbus (Line: RO)
        Dcf77Mode,                                                               // DCF77: Baseband or 77.5 kHz AM carrier
        SwdTurnaround, SwdDataPhase,
        SmbusPec,                                                                // SMBus: PEC Off, On or Auto
        CrsfBaud,                                                                // CRSF: its own rate (DetectBaud beside it)
        Threshold1, Threshold2, Difference, HysteresisMode, Hysteresis, MinPulse, // Hysteresis: Manual only
        SaveCsv,                                                                 // Stage 7: the shown result to a file
        ProtocolSettings, Thresholds,                                            // Main: the other pages
    };
    enum class Page : uint8_t { Main, Protocol, Thresholds };
    explicit DecoderProperties(const decoding::Settings &settings = {}, Page page = Page::Main);
    Page page() const { return page_; }
    // The page a Page row opens (Main for any other row), and the row of Main that opens `page`.
    static Page opens(Row row);
    static Row opener(Page page) { return page == Page::Thresholds ? Row::Thresholds : Row::ProtocolSettings; }
    const decoding::Settings &settings() const { return settings_; }
    // Save CSV's value: the result it would save ("UART 15 ev #123", "no result"): what is saved is said
    // before it is chosen. Copied.
    void result(const char *summary);
    // Detect baud's value: the search's state ("HOLD, MENU", "measuring 40%", "2500000? MENU", "no sure
    // rate"); the controller runs it and applies a confirmed rate only on the next MENU. Copied.
    void baudHint(const char *state);
    const char *baudHint() const { return hint_; }
    // The channels' probe types: a current probe's levels read in A (GitHub #324). Set by the controller.
    void probes(const scope::ProbeKind (&kinds)[2]) { probes_[0] = kinds[0]; probes_[1] = kinds[1]; }
    // The hysteresis (one width for every line) is in milliamperes: its channel is a current probe's.
    bool amperes() const { return probes_[settings_.hysteresisChannel()] == scope::ProbeKind::Current; }
    unsigned index(Row row) const; // The row's index in this protocol's list (count() when it has none).
    Row row(unsigned index) const { return rows_[index < count_ ? index : 0]; }
    const char *title() const override;
    const char *notice() const override;
    unsigned count() const override { return count_; }
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
    void name(unsigned row, char *output, size_t capacity) const override;
    static const char *protocolName(decoding::Protocol protocol); // The menus' and the keys' (Off localized, a plugin's own name).
    static const char *viewName(decoding::View view);
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override;
    unsigned option(unsigned row) const override;
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override;
    bool choose(unsigned row, unsigned index) override;
    void adjust(unsigned row, int steps) override;
    int coarseStep(unsigned row) const override;
    int32_t number(unsigned row) const override;
    void setNumber(unsigned row, int32_t value) override;
private:
    static constexpr unsigned MaximumRows = 20;
    void layout(); // rows_ for the protocol in settings_ and page_.
    void add(Row row);
    void protocolRows();  // Protocol settings' rows (also whether Main lists that page).
    void thresholdRows(); // Thresholds' rows.
    void summary(char *output, size_t capacity) const; // Protocol settings' value: the source and the main rate.
    decoding::Settings settings_;
    Page page_ = Page::Main;
    Row rows_[MaximumRows]{};
    uint8_t count_ = 0;
    uint8_t linId_ = 0;              // The ID whose length the Length row edits (not saved).
    TextId refused_ = TextId::Count; // The last refused choice's reason (notice()), until the next choice.
    char result_[48] = "", hint_[48] = ""; // Set by the controller (decoderSummary) before the panel shows.
    scope::ProbeKind probes_[2] = {scope::ProbeKind::Voltage, scope::ProbeKind::Voltage}; // So are these.
};
} // namespace openosc::ui
