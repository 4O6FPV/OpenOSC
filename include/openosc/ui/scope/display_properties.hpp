#pragma once
#include "openosc/ui/editors/property_list.hpp"
#include "openosc/ui/scope/controls.hpp"
#include <cstdio>

namespace openosc::ui {
// DISPLAY: its own list (View, pages and Generator details), or a page's rows, drafts until committed.
// fine is true for a fresh press.
class DisplayProperties final : public PropertyList {
public:
#if defined(OPENOSC_LITE)
    // Display's list in order: View and the pages of plot::Controls groups.
    enum class Entry : uint8_t { View, Trace, Grid, Math, Zoom, Cursors, History, GeneratorDetails, Count };
#else
    // Display's list in order (GitHub #201 menu map): View, the pages of plot::Controls groups, and
    // Layout and Colors, which open their own panels.
    enum class Entry : uint8_t { View, Trace, Grid, Math, Zoom, Layout, Colors, Fft, Cursors, History, GeneratorDetails, FilterDetails, Count };
#endif
    static constexpr unsigned Entries = unsigned(Entry::Count);
    explicit DisplayProperties(plot::Controls &controls, bool fine = true) : controls_(controls), fine_(fine) {}
    // The group a list entry opens (Group::Count for fields, Layout and Colors), and the entry of a group.
    static plot::Controls::Group group(Entry entry) {
        using G = plot::Controls::Group;
#if defined(OPENOSC_LITE)
        static constexpr G groups[] = {G::Count, G::Trace, G::Grid, G::Math, G::Zoom, G::Cursors, G::History, G::Count};
#else
        static constexpr G groups[] = {G::Count, G::Trace, G::Grid, G::Math, G::Zoom, G::Count, G::Count, G::Fft, G::Cursors, G::History, G::Count, G::Count};
#endif
        static_assert(sizeof groups / sizeof *groups == Entries);
        return unsigned(entry) < Entries ? groups[unsigned(entry)] : G::Count;
    }
    static unsigned entry(plot::Controls::Group group) {
        for (unsigned i = 0; i < Entries; ++i) if (DisplayProperties::group(Entry(i)) == group) return i;
        return 0; // Channel, Counter and Eye have no row in Display.
    }
    const char *title() const override { return controls_.listing ? tr(TextId::PageDisplay) : controls_.section(); }
    bool listing() const { return controls_.listing; }
    // Section marks a page on the root list. All other rows use Controls directly.
    unsigned row(unsigned index) const {
        if (!controls_.listing) return controls_.row(index);
        switch (Entry(index)) {
        case Entry::View: return plot::Controls::View;
        case Entry::GeneratorDetails: return plot::Controls::GeneratorDetails;
#if !defined(OPENOSC_LITE)
        case Entry::FilterDetails: return plot::Controls::FilterDetails;
#endif
        default: return plot::Controls::Section;
        }
    }
    void value(unsigned index, char *output, size_t capacity) const override {
        if (field(index)) controls_.value(row(index), output, capacity);
        else if (controls_.listing && Entry(index) == Entry::Math) controls_.value(plot::Controls::MathTrace, output, capacity);
        else PropertyList::value(index, output, capacity);
    }
    unsigned options(unsigned index) const override { return field(index) ? controls_.choices(row(index)) : 0; }
    unsigned option(unsigned index) const override { return field(index) ? controls_.choice(row(index)) : 0; }
    void optionName(unsigned index, unsigned option, char *output, size_t capacity) const override {
        controls_.choiceName(row(index), option, output, capacity);
    }
    bool choose(unsigned index, unsigned option) override {
#if !defined(OPENOSC_LITE)
        if (row(index) == plot::Controls::FftSource) return controls_.chooseFftSource(option);
#endif
        if (row(index) == plot::Controls::MathTrace) return controls_.chooseMath(option);
        return PropertyList::choose(index, option);
    }
    void adjust(unsigned index, int direction) override { if (field(index)) controls_.adjust(row(index), direction, fine_); }
    int32_t number(unsigned index) const override { return field(index) ? controls_.number(row(index)) : 0; }
    void setNumber(unsigned index, int32_t value) override { if (field(index)) controls_.setNumber(row(index), value); }
    int coarseStep(unsigned index) const override { return pan(index) ? 25 : 1; }
    // Pan's number is rounded permille: the edit keeps and compares its exact ppb.
    void beginEdit(unsigned) override { controls_.savedPanPpb = controls_.options.panPpb; }
    void cancelEdit(unsigned index, int32_t saved) override {
        if (pan(index)) controls_.options.panPpb = controls_.savedPanPpb; else setNumber(index, saved);
    }
    bool edited(unsigned index, int32_t saved) const override {
        return pan(index) ? controls_.options.panPpb != controls_.savedPanPpb : number(index) != saved;
    }
    unsigned count() const override { return controls_.listing ? Entries : controls_.count(); }
    PropertyKind kind(unsigned index) const override {
        return field(index) ? controls_.kind(row(index)) : PropertyKind::Page;
    }
    TextId nameId(unsigned index) const override {
        if (field(index)) return controls_.nameId(row(index));
        const auto entry = Entry(index);
#if defined(OPENOSC_LITE)
        return plot::Controls::groupId(unsigned(group(entry)));
#else
        return entry == Entry::Layout ? TextId::AnalyzeLayout : entry == Entry::Colors ? TextId::AnalyzeColors
             : plot::Controls::groupId(unsigned(group(entry)));
#endif
    }
    void name(unsigned index, char *output, size_t capacity) const override {
        if (controls_.listing && Entry(index) == Entry::Math) std::snprintf(output, capacity, "%s", plot::Controls::groupName(unsigned(plot::Controls::Group::Math)));
        else if (controls_.listing) i18n::copy(output, capacity, nameId(index));
        else controls_.name(row(index), output, capacity);
    }
private:
    bool field(unsigned index) const { return index < count() && row(index) != plot::Controls::Section; }
    bool pan(unsigned index) const { return !controls_.listing && index < count() && row(index) == unsigned(plot::Controls::Pan); }
    plot::Controls &controls_;
    bool fine_;
};
} // namespace openosc::ui
