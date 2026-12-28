#pragma once
#if OPENOSC_PLUGINS
#include "openosc/acquisition/frame.hpp"
#include "openosc/plugin/abi.h"

namespace openosc::plot {
// What a running plugin adds to the Scope's own screen (docs/PLUGINS.md): a curve in MATH's place, marks on the
// trace, and a page of numbers in the footer, each shown as chosen in the menus (PluginChoice). The application
// provides the one object, which reads the plugin's checked result at each call: the views keep nothing of it and
// link without its session.
class PluginLayer {
public:
    struct Readout {
        const char *label, *unit;
        double value; // NaN: none for this record.
        unsigned decimals;
    };
    static void provide(PluginLayer &layer) { provided_ = &layer; }
    static PluginLayer *provided() { return provided_; }
    // While a plugin that reads Scope records runs, with a result or without; else nullptr.
    static const PluginLayer *running() { return provided_ && provided_->active() ? provided_ : nullptr; }
    // The result is of this very record. Nothing is drawn on another one.
    virtual bool matches(const scope::FrameMetadata &shown) const = 0;
    // In RUN, the numbers are of a record just before the one shown: they stay, as the footer's own do, so that
    // they do not blink with every record.
    virtual bool recent() const = 0;
    virtual const char *name() const = 0;
    virtual const char *status() const = 0;
    virtual unsigned points() const = 0; // Of the curve: finite, their record indices ascending.
    virtual const OscPoint &point(unsigned index) const = 0;
    virtual unsigned marks() const = 0;
    virtual const OscMarker &mark(unsigned index) const = 0;
    virtual unsigned readouts() const = 0; // The curve is in the first one's unit.
    virtual Readout readout(unsigned index) const = 0;
    // The user's choices. Before one is made the curve is shown while MATH is off (`free`), the numbers always.
    virtual bool offersCurve() const = 0;
    virtual bool curveShown(bool free) const = 0;
    virtual void showCurve(bool shown) = 0;
    virtual bool numbersShown() const = 0;
    virtual void showNumbers(bool shown) = 0;

protected:
    virtual bool active() const = 0;
    ~PluginLayer() = default; // Never deleted through this class.

private:
    static inline PluginLayer *provided_ = nullptr;
};
} // namespace openosc::plot
#endif
