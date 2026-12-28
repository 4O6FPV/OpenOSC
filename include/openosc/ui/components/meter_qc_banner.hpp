#pragma once
#include "openosc/measurement/dmm/qc_check.hpp"
#include "openosc/ui/components/elements.hpp"

namespace openosc::ui {
// The QC check's verdict on the DMM screen, made by Nikonist: PASS or FAIL in large letters on a tinted
// band in the place of the bar graph, the limits and the counts of the session beside it. Without a
// verdict (no limits, another function, no reading) the band says "--" in the muted colour and the
// limits line says why. The reading's own colour follows the verdict (MeterScreen).
// A DMM plugin's result takes the same band (MeterContext::plugin): its value, name and own line.
class MeterQcBanner {
public:
    struct View {
        bool active = false;
        dmm::QcVerdict verdict = dmm::QcVerdict::None;
        const char *label = nullptr;
        const char *limits = ""; // The limits, or what is missing.
        const char *counts = ""; // "PASS 12  FAIL 3".
        bool plain = false; // A plugin's number: no verdict, the ink of a reading.
    };
    static constexpr int Y = 30, Height = 40, Width = 296;
    static constexpr uint32_t Pass = 0x22c55e, Fail = 0xef4444, Muted = 0x94a3b8, Plain = 0xe2e8f0, PassBand = 0x0f3d24, FailBand = 0x4a1414, NoneBand = 0x1e293b;
    static uint32_t band(dmm::QcVerdict verdict) { return verdict == dmm::QcVerdict::Pass ? PassBand : verdict == dmm::QcVerdict::Fail ? FailBand : NoneBand; }
    static uint32_t color(dmm::QcVerdict verdict) { return verdict == dmm::QcVerdict::Pass ? Pass : verdict == dmm::QcVerdict::Fail ? Fail : Muted; }
    void create(lv_obj_t *parent) { parent_ = parent; box_ = verdict_ = limits_ = counts_ = nullptr; } // The objects are built on first use: most sessions never turn QC on.
    void show(const View &view);
    void top(int y) { top_ = y; if (box_) lv_obj_set_y(box_, y); } // Without MIN/MAX/AVG the block starts higher.
    bool active() const { return active_; }

private:
    void build();
    lv_obj_t *parent_ = nullptr, *box_ = nullptr, *verdict_ = nullptr, *limits_ = nullptr, *counts_ = nullptr;
    bool active_ = false;
    int top_ = 0;
};
} // namespace openosc::ui
