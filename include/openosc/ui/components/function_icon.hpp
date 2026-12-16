#pragma once
#include "lvgl.h"
#include "openosc/measurement/dmm/function.hpp"

namespace openosc::ui {
// The decoded function's sign on the DMM's function row (FunctionSymbols at the row's height, bare:
// the unit beside it names the quantity); unknown functions draw a question mark. Over a dangerous
// voltage (GitHub #327) the high-voltage sign follows it (FunctionSymbols::danger).
class FunctionIcon {
public:
    // Width: the widest sign, the 4-20 mA loop's "4-20mA" (GitHub #276).
    static constexpr int Width = 80, Height = 26;
    static constexpr int WarningGap = 6; // Between the sign's ink and the high-voltage sign.
    lv_obj_t *create(lv_obj_t *parent);
    // loopZeroBased: the 4-20 mA loop on a 0-20 mA input span ("0-20mA").
    void show(dmm::Function function, bool beeper, uint32_t color, bool loopZeroBased = false);
    void warning(bool shown);
    void visible(bool value) { if (object_) lv_obj_set_hidden(object_, !value); }
    void place(int x, int y) { if (object_) lv_obj_set_pos(object_, x, y); }
    lv_obj_t *object() const { return object_; }
    dmm::Function function() const { return function_; }
    bool beeper() const { return beeper_; }
    // The ink's width from the object's left: the sign (at most Width), and the high-voltage sign when it shows.
    int ink() const;

private:
    static void draw(lv_event_t *event);
    int sign() const; // The sign's own ink, at most Width.
    lv_obj_t *object_ = nullptr;
    dmm::Function function_ = dmm::Function::Unknown;
    bool beeper_ = false, warning_ = false, loopZeroBased_ = false;
    uint32_t color_ = 0xffffff;
};
} // namespace openosc::ui
