/* A visible continuity signal: the DMM's screen changes while the resistance is below the threshold. */
#include "osc_plugin.h"

/* The result chooses the signal: 0 none, 1 a yellow screen, 2 a white screen, 3 a yellow band at the top. */
OSC_EVAL double continuity(double ohms, double threshold, double signal, double unused, double unused2) {
    (void)unused, (void)unused2;
    return ohms >= 0 && ohms < threshold ? __builtin_rint(signal) : 0;
}
