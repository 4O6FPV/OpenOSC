#pragma once
#include "openosc/generator/waveform.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/ui/editors/property_list.hpp"

namespace openosc::ui {
// Settings > Plugins (docs/PLUGINS.md): the file in use, Enable or Disable, its result and the way to it,
// its settings, and what it says about itself. The rows depend on the file alone, so none moves while the
// module runs. A setting acts at once, also during its edit; F4 puts it back.
class PluginProperties final : public PropertyList {
public:
    enum class Item : uint8_t { File, Enable, Show, Parameter, Name, Input };
    explicit PluginProperties(plugin::Session &session) : session_(session) {}
    Item item(unsigned row) const;
    static constexpr unsigned EnableRow = 1, ShowRow = 2, FirstParameter = 3;
    unsigned wanted() const { return wanted_; } // The file chosen last: the owner selects it (it may ask first).
    // The generator's settings under a waveform's preview.
    void generator(const generator::Settings &settings);

    const char *title() const override { return tr(TextId::Plugins); }
    const char *notice() const override;
    const generator::Settings *preview() const override { return awg() && session_.awgCount() ? &preview_ : nullptr; }
    const uint16_t *previewSamples(unsigned &points, uint32_t &revision) const override;
    unsigned count() const override;
    bool separatorAbove(unsigned row) const override { return item(row) == Item::Name; }
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
    void name(unsigned row, char *output, size_t capacity) const override;
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override { return item(row) == Item::File ? session_.count() : 0; }
    unsigned option(unsigned) const override { return usable() ? session_.selected() : unsigned(plugin::Session::Files); }
    void optionName(unsigned, unsigned index, char *output, size_t capacity) const override;
    bool choose(unsigned, unsigned index) override { wanted_ = index; return true; }
    void adjust(unsigned row, int steps) override;
    int coarseStep(unsigned row) const override;
    int32_t number(unsigned row) const override;
    void setNumber(unsigned row, int32_t steps) override;
    bool edited(unsigned row, int32_t) const override { return session_.param(row - FirstParameter) != before_; }
    void beginEdit(unsigned row) override { before_ = session_.param(row - FirstParameter); }
    void cancelEdit(unsigned row, int32_t) override { session_.setParam(row - FirstParameter, before_); } // Exact, off the steps too.

    // The DMM result ("5.00 bar", "--" without one), and a number of a Scope record, as every screen shows them.
    static void result(const plugin::Session &session, char *output, size_t capacity);
    static void readout(const plugin::Session &session, unsigned index, char *output, size_t capacity);

private:
    bool awg() const;
    // A file refused is not the current one: the same name can be taken again once it was replaced.
    bool usable() const { return session_.manifest() || session_.reading(); }
    // A setting moves by a power of ten, some hundreds of steps over its range.
    struct Steps { double size, inverse; int32_t count; int coarse; };
    static Steps steps(const plugin::Param &param);
    static bool adjustable(const plugin::Param &param);
    static void setting(const plugin::Param &param, double value, char *output, size_t capacity);
    const plugin::Param &param(unsigned row) const { return session_.manifest()->params[row - FirstParameter]; }
    plugin::Session &session_;
    generator::Settings preview_;
    double before_ = 0;
    unsigned wanted_ = 0;
    mutable char notice_[96] = "";
};
} // namespace openosc::ui
