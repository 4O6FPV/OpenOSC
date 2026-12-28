/* A linear sensor on the DC voltage input, for example 0.5..4.5 V for 0..10 bar. */
#include "osc_plugin.h"

OSC_EVAL double pressure(double volts, double low_volts, double high_volts, double low_bar, double high_bar) {
    if (!(low_volts < high_volts && volts >= low_volts && volts <= high_volts)) return OSC_NAN;
    return low_bar + (volts - low_volts) * (high_bar - low_bar) / (high_volts - low_volts);
}
