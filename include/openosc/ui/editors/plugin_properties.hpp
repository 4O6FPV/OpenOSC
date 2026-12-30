#pragma once
#include "openosc/application/plugin_capture.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/plugin/preset.hpp"
#include "openosc/ui/editors/property_list.hpp"

namespace openosc::ui {
// Settings > Plugins (docs/PLUGINS.md): the file in use, Enable or Disable, its result and the way to it,
// what a Scope plugin of ABI 0.2 may ask for, its settings, and what it says about itself. The rows depend on
// the file alone, so none moves while the module runs. A setting acts at once, also during its edit; F4 puts
// it back.
class PluginProperties final : public PropertyList {
public:
    enum class Item : uint8_t { File, Enable, Show, Allow, Capture, Parameter, Name, Input, Digits, Save, Sound, Shortcut, Autostart, Uart };
    using Preset = PluginCapture::Preset;
    explicit PluginProperties(plugin::Session &session) : session_(session) {}
    Item item(unsigned row) const;
    static constexpr unsigned EnableRow = 1, ShowRow = 2, AllowRow = 3; // AllowRow: with rights() alone.
    unsigned parameterRow(unsigned index) const { return ShowRow + 1 + (rights() ? 1 : 0) + (video() ? 1 : 0) + index; }
    unsigned startupRow() const;
    void loadPresets() { presets_.load(); }
    const OscUartPreset &preset(unsigned row) const { return presets_[row - (count() - presets_.count())]; }
    unsigned wanted() const { return wanted_; } // The file chosen last: the owner selects it (it may ask first).
    // What the plugin asks to do by itself (OSC_FEATURE_HOLD, LOG, SAVE; 0: nothing), and as text: "HOLD, log, files".
    unsigned rights() const;
    void rightsText(char *output, size_t capacity) const;
    bool features(unsigned any) const; // Of a Scope plugin.
    // The capture settings the user chose for it. The owner applies them.
    Preset capture() const { return capture_ < captures() ? capture_ : Preset::None; }
    void capture(Preset preset) { capture_ = preset; }
    // The generator's settings under a waveform's preview.
    void generator(const generator::Settings &settings);

    const char *title() const override { return tr(TextId::Plugins); }
    const char *notice() const override;
    const generator::Settings *preview() const override;
    const uint16_t *previewSamples(unsigned &points, uint32_t &revision) const override;
    unsigned count() const override;
    bool separatorAbove(unsigned row) const override { return item(row) == Item::Name; }
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
    void name(unsigned row, char *output, size_t capacity) const override;
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override;
    unsigned option(unsigned row) const override;
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override;
    bool choose(unsigned row, unsigned index) override;
    void adjust(unsigned row, int steps) override;
    int coarseStep(unsigned row) const override;
    int32_t number(unsigned row) const override;
    void setNumber(unsigned row, int32_t steps) override;
    bool edited(unsigned row, int32_t) const override { return session_.param(parameter(row)) != before_; }
    void beginEdit(unsigned row) override { before_ = session_.param(parameter(row)); }
    void cancelEdit(unsigned row, int32_t) override { session_.setParam(parameter(row), before_); } // Exact, off the steps too.

    // The DMM result ("5.00 bar", "--" without one), and a number of a Scope record, as every screen shows them.
    static void result(const plugin::Session &session, char *output, size_t capacity);
    static void readout(const plugin::Session &session, unsigned index, char *output, size_t capacity);

private:
    bool awg() const;
    const OscMenu *menu(unsigned row) const;
    bool video() const;
    Preset captures() const; // The first one not offered: Stream is for a plugin of ABI 0.4 alone.
    bool selectable() const; // ABI 0.2: the user chooses the channel.
    // A file refused is not the current one: the same name can be taken again once it was replaced.
    bool usable() const { return session_.manifest() || session_.reading(); }
    // A setting moves by a power of ten, some hundreds of steps over its range.
    struct Steps { double size, inverse; int32_t count; int coarse; };
    static Steps steps(const plugin::Param &param);
    static bool adjustable(const plugin::Param &param);
    static void setting(const plugin::Param &param, double value, char *output, size_t capacity);
    unsigned parameter(unsigned row) const { return row - parameterRow(0); }
    const plugin::Param &param(unsigned row) const { return session_.manifest()->params[parameter(row)]; }
    plugin::Session &session_;
    plugin::Presets presets_;
    mutable generator::Settings preview_; // At the rate the plugin suggests, else at `rate_`.
    uint32_t rate_ = 0;
    double before_ = 0;
    unsigned wanted_ = 0;
    Preset capture_ = Preset::None;
    mutable char notice_[96] = "";
};
} // namespace openosc::ui
