#pragma once
#include "openosc/ui/components/elements.hpp"
#include "openosc/power/battery.hpp"

namespace openosc::ui {
class BatteryIndicator {
    static constexpr uint32_t DefaultOutline = 0x94a3b8, DefaultFill = 0x4ade80, DefaultAlert = 0xf87171;
public:
    void clear() { if (root_) lv_obj_delete(root_); }
    void create(lv_obj_t *parent);
    void update(const power::BatteryState &state);
    void display(uint32_t mode); // 0 icon, 1 volts, 2 percent.
    void centerIn(int height) { if (root_) lv_obj_set_y(root_, (height - 14) / 2); }
    void colors(uint32_t outline = DefaultOutline, uint32_t fill = DefaultFill, uint32_t alert = DefaultAlert);
    bool text() const { return mode_ != 0; } // Volts or percent: the wider column (StatusBarLayout::BatteryText).
private:
    void applyMode();
    lv_obj_t *root_=nullptr,*bar_=nullptr,*cap_=nullptr,*symbol_=nullptr,*text_=nullptr;
    power::BatteryState state_;
    uint32_t cached_=0xffffffffU,mode_=0;
    uint32_t outline_ = DefaultOutline, fill_ = DefaultFill, alert_ = DefaultAlert;
};
} // namespace openosc::ui
