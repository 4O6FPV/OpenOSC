#pragma once
#if OPENOSC_PLUGINS
#include "openosc/ui/scope/plugin_layer.hpp"
#include "openosc/ui/screens/meter_context.hpp"

namespace openosc {
namespace plot { class Model; }
class ApplicationView;
// A running plugin of ABI 0.3 on the instrument's own screens (docs/PLUGINS.md): the Scope's curve, marks and
// footer page (plot::PluginLayer), the DMM's large digits, the cursors it reads and the key assigned to it.
// Everything shown is read from plugin::Session when it is asked for; no pointer to a result stays here.
class PluginDisplay final : public plot::PluginLayer {
public:
    static PluginDisplay &instance();
    // Each display pass with a trace on the screen, after it took its record: the cursors go to the plugin, and
    // a result that came, or went with its record, to the views. True: a plugin started or stopped, so that a menu
    // naming it (plot::PluginChoice) has other rows.
    bool scope(ApplicationView &view, bool held, uint32_t now);

    // The DMM's large digits show the plugin's first number instead of the reading, which then stands under
    // them: the user's choice, for the plugin that runs, until the power goes. Off for any other one.
    bool offersDigits() const; // It reads the DMM.
    bool digits() const;
    void digits(bool chosen);
    // On the digital displays without QC check, for a reading in force (`live`: received or held): the digits and
    // their unit for this update. The texts are valid until the next call.
    void meter(ui::MeterContext &context, bool live);

    // F1..F4 as 1..4, held with the plugin's shortcut. False: no plugin that takes keys runs.
    bool key(unsigned number);

    bool matches(const scope::FrameMetadata &shown) const override;
    bool recent() const override { return recent_; }
    const char *name() const override;
    const char *status() const override;
    unsigned points() const override;
    const OscPoint &point(unsigned index) const override;
    unsigned marks() const override;
    const OscMarker &mark(unsigned index) const override;
    unsigned readouts() const override;
    Readout readout(unsigned index) const override;
    bool offersCurve() const override;
    bool curveShown(bool free) const override;
    void showCurve(bool shown) override;
    bool numbersShown() const override;
    void showNumbers(bool shown) override;

protected:
    bool active() const override;

private:
    static constexpr uint32_t NoPoint = UINT32_MAX;
    static constexpr uint32_t RecentMs = 500; // The numbers of RUN stay this long after their record.
    constexpr PluginDisplay() = default;
    // What the user chose for a plugin, by its id. Another one that runs begins with the defaults.
    struct Choices {
        enum class Curve : uint8_t { Automatic, Shown, Hidden };
        uint32_t plugin = 0; // Its id's hash. 0: none yet.
        Curve curve = Curve::Automatic;
        bool hideNumbers = false, digits = false;
    };
    Choices chosen() const;
    Choices &choose();
    void cursors(const plot::Model &model, bool held);
    uint32_t revision_ = 0, record_ = 0, recordAt_ = 0;
    uint32_t cursorA_ = NoPoint, cursorB_ = NoPoint; // As the plugin has them.
    uint16_t lineA_ = 0, lineB_ = 0;                 // The lines' places they were taken at.
    Choices choices_;
    bool running_ = false, matched_ = false, recent_ = false;
    bool rechosen_ = false; // The Scope's part of the choices, since the last pass.
    char digits_[12] = "";
};
} // namespace openosc
#endif
