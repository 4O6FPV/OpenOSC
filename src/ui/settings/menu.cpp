#include "openosc/ui/settings/menu.hpp"
#include "openosc/i18n/utf8.hpp"
#include <cstring>

namespace openosc::ui {
void SettingsMenu::open() {
    trail_[0] = SettingsPage::Root;
    depth_ = 1;
    for (auto &selected : selected_) selected = 0;
}
void SettingsMenu::open(SettingsPage page, SettingsAction action) {
    open();
    if (page >= SettingsPage::Count) return;
    // The canonical parents, root first; each parent's selection is the row that leads down.
    SettingsPage chain[unsigned(SettingsPage::Count)];
    unsigned length = 0;
    for (auto child = page; child != SettingsPage::Root && length < unsigned(SettingsPage::Count); child = definition(child).parent)
        chain[length++] = child;
    for (unsigned i = length; i-- > 0;) {
        const auto parent = this->page();
        const auto &above = definition(parent);
        for (unsigned row = 0; row < above.count; ++row)
            if (above.entries[row].child == chain[i]) { selected_[unsigned(parent)] = uint8_t(row); break; }
        push(chain[i]);
    }
    for (unsigned i = 0; i < count(); ++i)
        if (entry(i).action == action) selected_[unsigned(this->page())] = uint8_t(i);
}
bool SettingsMenu::back() {
    if (root()) return false;
    --depth_;
    return true;
}
SettingsAction SettingsMenu::enter(unsigned row) {
    select(row);
    const auto item = entry(row);
    if (item.child != SettingsPage::Count) push(item.child);
    return item.action;
}
unsigned SettingsMenu::count() const {
    const auto &page = definition();
    const bool lastBack = page.count > 1 && page.entries[page.count - 1].action == SettingsAction::Back;
    return lastBack && (page.count - 1) % PageRows == 0 ? page.count - 1 : page.count;
}
unsigned SettingsMenu::path(char *output, size_t capacity, unsigned depth) const {
    TextId parts[MaxDepth];
    unsigned count = 0;
    for (unsigned level = depth_; level-- > 1;) { // Each page by the row of the page above that led to it.
        const auto &above = definition(trail_[level - 1]);
        const unsigned chosen = selected_[unsigned(trail_[level - 1])];
        TextId name = definition(trail_[level]).title;
        if (chosen < above.count && above.entries[chosen].child == trail_[level]) name = above.entries[chosen].name;
        else for (unsigned i = 0; i < above.count; ++i) if (above.entries[i].child == trail_[level]) { name = above.entries[i].name; break; }
        parts[count++] = name;
    }
    parts[count++] = TextId::SettingsPath; // The root, outermost.
    const unsigned shown = depth < count ? depth : count;
    size_t used = 0;
    if (capacity) output[0] = 0;
    if (shown < count) utf8::append(output, capacity, used, "... / ", 6); // ASCII is available in every UI font.
    for (unsigned i = shown; i-- > 0;) {
        const char *part = tr(parts[i]);
        utf8::append(output, capacity, used, part, std::strlen(part));
        if (i) utf8::append(output, capacity, used, " / ", 3);
    }
    return shown;
}
const SettingsEntry &SettingsMenu::entry(unsigned row) const {
    static constexpr SettingsEntry empty{TextId::Count, SettingsAction::None};
    return row < count() ? definition().entries[row] : empty;
}
} // namespace openosc::ui
