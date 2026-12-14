#pragma once
#include "openosc/ui/components/menu_row.hpp"
#include "openosc/ui/editors/property_list.hpp"

namespace openosc::ui {
// The open list of a Choice row (GitHub #201 menu map): opaque over the menu's width, headed by the
// field's name and the draft's number, its options a page at a time around the draft, the draft framed
// and the option in force marked "<" in the value column. Created once on its menu and only hidden when
// closed, so opening it again adds no objects.
class ChoicePopup {
public:
    static constexpr unsigned Visible = 5;
    void reset() { box_ = nullptr; for (auto &row : rows_) row = MenuRow{}; } // Its menu was cleaned.
    void hide() { if (box_) lv_obj_set_hidden(box_, true); }
    void show(lv_obj_t *menu, int top, const PropertyList &list, unsigned row, unsigned draft, const MenuPalette &palette);
private:
    lv_obj_t *box_ = nullptr, *field_ = nullptr, *counter_ = nullptr;
    MenuRow rows_[Visible];
};
} // namespace openosc::ui
