#include "openosc/ui/components/footer_pages.hpp"
#include <algorithm>

namespace openosc::ui {
namespace {
bool selected(uint32_t value) { return value < scope::Measurements::Count && value != unsigned(scope::Measurement::Off); }
} // namespace
// Fixed cells (plan S06): a readout keeps its place, an Off one leaves its cell empty. Two channels on:
// two cells each, readouts 1-2 then 3-4 (REL); one channel: its four in the four cells, one page.
bool FooterPages::plan(const scope::ReadoutSelection &selection, const bool (&enabled)[2], bool spectrum, bool scales, bool eye,
                       uint8_t cursors, bool plugin) {
    bool chosen[2][scope::ReadoutSelection::PerChannel]{};
    bool any = false, later = false; // A readout on an enabled channel; one of its 3-4: the second page.
    for (unsigned c = 0; c < 2; ++c)
        for (unsigned i = 0; i < scope::ReadoutSelection::PerChannel; ++i) {
            chosen[c][i] = selected(selection.values[c][i]);
            any = any || (enabled[c] && chosen[c][i]);
            later = later || (enabled[c] && chosen[c][i] && i >= PerChannel);
        }
    // Both channels off: one page that says so ("CHn Off"); every readout Off: none (scales only).
    // The eye diagram: its own pages in place of the readouts'.
    const unsigned pages = eye ? EyePages : !enabled[0] && !enabled[1] ? 1 : !any ? 0 : enabled[0] != enabled[1] || !later ? 1 : 2;
    spectrum = spectrum && !eye;
    const unsigned others = pages + (spectrum ? 1 : 0) + (cursors ? 1 : 0) + (plugin ? 1 : 0);
    scales = scales && others < MaximumPages; // Only a plugin's page can leave them without room.
    const unsigned count = others + (scales ? 1 : 0);
    bool changed = count != count_ || spectrum != spectrum_ || scales != scales_ || eye != eye_ || cursors != cursors_ || plugin != plugin_;
    for (unsigned c = 0; c < 2; ++c) {
        changed = changed || enabled[c] != enabled_[c] || !std::equal(chosen[c], chosen[c] + scope::ReadoutSelection::PerChannel, chosen_[c]);
        std::copy(chosen[c], chosen[c] + scope::ReadoutSelection::PerChannel, chosen_[c]);
        enabled_[c] = enabled[c];
    }
    if (cursors && cursors != cursors_) page_ = 0;
    else if (!cursors && cursors_ && page_) --page_; // Its place moves up with the cursors' page gone.
    if (plugin && !plugin_) page_ = count - 1;
    plugin_ = plugin;
    spectrum_ = spectrum; scales_ = scales; eye_ = eye; cursors_ = cursors; readoutPages_ = pages; count_ = count;
    if (page_ >= count_) page_ = 0;
    return changed;
}
FooterPages::Kind FooterPages::kind(unsigned page) const {
    const unsigned ahead = firstReadouts();
    if (page < ahead) return cursors_ && !page ? Kind::Cursors : Kind::Spectrum;
    if (page - ahead < readoutPages_) return eye_ ? Kind::Eye : Kind::Readouts;
    return plugin_ && page + 1 == count_ ? Kind::Plugin : Kind::Scales;
}
FooterPages::Cell FooterPages::cell(unsigned page, unsigned index) const {
    Cell cell;
    if (index >= Cells || kind(page) != Kind::Readouts) return cell;
    if (wide()) { // The one channel on: readout i in cell i.
        cell.channel = enabled_[1];
        if (chosen_[cell.channel][index]) cell.slot = uint8_t(index);
        return cell;
    }
    cell.channel = uint8_t(view_.input(index / PerChannel));
    if (!enabled_[cell.channel]) { cell.slot = index % PerChannel ? Empty : ChannelOff; return cell; }
    const unsigned slot = (page - firstReadouts()) * PerChannel + index % PerChannel;
    if (slot < scope::ReadoutSelection::PerChannel && chosen_[cell.channel][slot]) cell.slot = uint8_t(slot);
    return cell;
}
} // namespace openosc::ui
