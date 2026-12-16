#pragma once
#include "openosc/measurement/dmm/current_loop.hpp"
#include "openosc/ui/editors/property_list.hpp"

namespace openosc::ui {
// Measurement > 4-20 mA loop (GitHub #276, dmm::CurrentLoopSettings): a preset that fills the span and
// unit in one press, the low and high endpoints (Left/Right one digit, Up/Down 1.0, or 100 in whole
// units), the unit, the resolution, the input span (4-20 / 0-20 mA), linear or square-root transfer,
// NAMUR NE43 fault states, which value the large digits show, and a one-press reset to the defaults.
// Allowing low > high supports inverse (20-4 mA) loops naturally.
class MeterCurrentLoopProperties final : public PropertyList {
public:
    enum Row { Preset, Low, High, Unit, Resolution, Input, Transfer, Namur, Readout, Reset, Count };
    explicit MeterCurrentLoopProperties(const dmm::CurrentLoopSettings &settings = {}) : settings_(settings) {}
    const dmm::CurrentLoopSettings &settings() const { return settings_; }
    void reset() { settings_ = dmm::CurrentLoopSettings{}; }
    // The span as the DMM menu's row shows it: "0..100%", "-40..100 °C", "0..2000 ppm".
    static void summary(const dmm::CurrentLoopSettings &settings, char *output, size_t capacity);
    const char *title() const override { return tr(settings_.zeroBased() ? TextId::CurrentLoopZeroTitle : TextId::CurrentLoopTitle); }
    const char *notice() const override { return tr(settings_.zeroBased() ? TextId::CurrentLoopZeroNotice : TextId::CurrentLoopNotice); }
    unsigned count() const override { return Count; }
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override;
    unsigned option(unsigned row) const override;
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override;
    bool choose(unsigned row, unsigned index) override;
    // Tenths, one step a shown digit (0.1, or 1 in whole units), clamped to CurrentLoopSettings' limits,
    // never wrapped. Up/Down: ten steps (1.0), or a hundred in whole units (100).
    void adjust(unsigned row, int steps) override;
    int coarseStep(unsigned) const override { return settings_.wholeNumbers() ? 100 : 10; }
    int32_t number(unsigned row) const override;
    void setNumber(unsigned row, int32_t value) override;

private:
    dmm::CurrentLoopSettings settings_;
};
} // namespace openosc::ui
