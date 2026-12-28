/* The temperature of an NTC thermistor from its resistance, by the beta equation. */
#include "osc_math.h"
#include "osc_plugin.h"

#define KELVIN 273.15

OSC_EVAL double ntc(double ohms, double kilohms_at_25, double beta, double offset, double unused) {
    (void)unused;
    if (!(ohms > 0)) return OSC_NAN;
    const double inverse = 1 / (25 + KELVIN) + osc_log(ohms / (1000 * kilohms_at_25)) / beta;
    return inverse > 0 ? 1 / inverse - KELVIN + offset : OSC_NAN;
}
