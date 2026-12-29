#pragma once
#include "openosc/acquisition/request.hpp"
#include "openosc/ui/editors/mapped_list.hpp"
#include "openosc/ui/editors/property_navigator.hpp"
#include "openosc/ui/scope/options.hpp"
#include "openosc/ui/scope/channel_view.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/scope/channel_filter.hpp"
#endif

namespace openosc::ui {
class ScopeEditor : public PropertyList {
public:
    void begin(const ScopeRequest &request, const plot::Options &plot, unsigned channel) {
        request_ = request; plot_ = plot; channel_ = channel < 2 ? channel : 0; notice_ = nullptr;
    }
    // Why the last change was refused, for a toast; null when it applied.
    const char *notice() const override { return notice_; }
    const ScopeRequest &request() const { return request_; }
    const plot::Options &plot() const { return plot_; }
    unsigned channel() const { return channel_; }
protected:
    ScopeRequest request_;
    plot::Options plot_;
    unsigned channel_ = 0;
    const char *notice_ = nullptr;
};
class ChannelEditor final : public ScopeEditor {
public:
    // Trace brightness (GitHub #86), Density and its colour (GitHub #85) are the view's, as Invert;
    // DensityDetail selects a duration for Colors or a colour for Mono. CHAN<n>:CONT reaches the rows
    // before Fields; the view's Visible, digital gain and digital offset follow for the Channel menu
    // (DISP:CONT names them). Filter and its Cutoff (low-pass, high-pass) are the view's Channel > Filter
    // (plot::ChannelFilters, kept with the theme); Cutoff opens the frequency keypad (ui::CutoffKeypad).
    // ProbeType: Voltage or Current (GitHub #324); it sets what Probe offers.
    enum Row : unsigned { Channel, Enabled, Coupling, ProbeType, Probe, Scale, Zero, Invert, TraceBrightness, Density, DensityDetail, Fields,
                          Visible = Fields, DigitalGain, DigitalOffset, Filter, Cutoff, Rows };
    void channelView(plot::ChannelView view) { view_ = view; }
#if !defined(OPENOSC_LITE)
    void filters(const plot::ChannelFilters &filters) { filters_ = filters; }
    const plot::ChannelFilters &filters() const { return filters_; }
    const plot::ChannelFilter &filter() const { return filters_.channels[channel_]; }
    bool cutoff(double hz) { return filters_.channels[channel_].cutoffHz(hz); } // False: outside 10 Hz .. 50 MHz.
#endif
    // True when a short MENU applied a channel shortcut. Other rows use normal navigation.
    bool cycle(unsigned row);
    const char *title() const override { return tr(TextId::ChannelTitle); }
    int softKey() const override { return 0; } // F1: the channel's card.
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override;
    unsigned option(unsigned row) const override;
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override;
    bool choose(unsigned row, unsigned index) override;
    void adjust(unsigned row, int direction) override;
    int32_t number(unsigned row) const override;
    void setNumber(unsigned row, int32_t value) override;
#if defined(OPENOSC_LITE)
    unsigned count() const override { return Density; }
#else
    unsigned count() const override { return plot_.channels[channel_].graded() ? Fields : DensityDetail; }
#endif
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
    void name(unsigned row, char *output, size_t capacity) const override;
    const plot::ChannelView &channelView() const { return view_; }
#if !defined(OPENOSC_LITE)
    bool optionSwatch(unsigned row, unsigned option, uint32_t &rgb) const override;
    bool valueSwatch(unsigned row, uint32_t &rgb) const override { return optionSwatch(row, option(row), rgb); }
#endif
private:
    plot::ChannelView view_;
#if !defined(OPENOSC_LITE)
    plot::ChannelFilters filters_;
#endif
};
class AcquisitionEditor final : public ScopeEditor {
public:
    // ACQ:CONT reaches the rows before Fields; Interleave CH1 follows for the Acquisition menu (the
    // setting of Settings > Device > Performance, SYST:INTerleave).
    enum Row : unsigned { Timebase, Memory, Captured, Rate, Rolling, DeepMemory, Fields, Interleave = Fields, Rows };
    const char *title() const override { return tr(TextId::AcquisitionTitle); }
    void snapshot(const scope::FrameMetadata &metadata) { metadata_ = metadata; }
    // The interleave mode in force (scope::InterleaveMode), as Settings > Device > Performance sets it.
    void interleave(unsigned mode) { interleave_ = uint8_t(mode); }
    unsigned interleave() const { return interleave_; }
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override;
    unsigned option(unsigned row) const override;
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override;
    bool choose(unsigned row, unsigned index) override;
    unsigned count() const override { return Fields; }
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
private:
    scope::FrameMetadata metadata_;
    uint8_t interleave_ = 0;
};
// CHANNEL as the keys show it (GitHub #201 menu map): the input's own fields first, then Trace (what
// the view draws) and Digital adjustments (the view's scaling of the record), each a page. With the
// panel's navigator, Analog zero, Digital offset and Filter say over the rows what they change while
// selected: the input's zero in hardware for the next captures (held: after RUN), only the drawn trace, or
// the trace and its Screen measurements.
class ChannelMenu final : public MappedList {
public:
    enum class Page : uint8_t { Root, Trace, Digital, Count };
    enum Entry : unsigned { TracePage = ChannelEditor::Rows, DigitalPage }; // The root's page rows.
    ChannelMenu(ChannelEditor &editor, Page page, const PropertyNavigator *navigator = nullptr, bool held = false)
        : MappedList(editor), editor_(editor), navigator_(navigator), page_(unsigned(page) < unsigned(Page::Count) ? page : Page::Root),
          held_(held) {}
    const char *notice() const override {
        if (const char *refused = MappedList::notice()) return refused;
        if (!navigator_ || navigator_->row() >= count()) return nullptr;
        const unsigned row = map(navigator_->row());
        if (row == ChannelEditor::Zero) return tr(held_ ? TextId::ScopeAnalogZeroHintHeld : TextId::ScopeAnalogZeroHint);
#if !defined(OPENOSC_LITE)
        if (row == ChannelEditor::Filter || row == ChannelEditor::Cutoff) return tr(TextId::ChannelFilterHint);
#endif
        return row == ChannelEditor::DigitalOffset ? tr(TextId::ScopeDigitalOffsetHint) : nullptr;
    }
    Page page() const { return page_; }
    static Page opens(unsigned entry) { return entry == TracePage ? Page::Trace : entry == DigitalPage ? Page::Digital : Page::Count; }
    // The row an editor row (or page row) is shown on in its page; count() when not shown.
    unsigned index(unsigned row) const {
        for (unsigned i = 0; i < count(); ++i) if (map(i) == row) return i;
        return count();
    }
    // The page an editor row is shown on.
    static Page pageOf(unsigned row) {
        using R = ChannelEditor;
        return row == R::Visible || row == R::TraceBrightness || row == R::Density || row == R::DensityDetail ? Page::Trace
             : row == R::DigitalGain || row == R::DigitalOffset ? Page::Digital : Page::Root;
    }
    const char *title() const override {
        return page_ == Page::Root ? source().title() : tr(page_ == Page::Trace ? TextId::ControlsTrace : TextId::ScopeDigitalAdjustments);
    }
#if defined(OPENOSC_LITE)
    unsigned count() const override { return page_ == Page::Root ? 9 : 2; }
#else
    // The root's Cutoff row only with a low-pass or high-pass: under Filter, before the pages.
    unsigned count() const override {
        return page_ == Page::Root ? (editor_.filter().passes() ? 12 : 11)
             : page_ == Page::Digital ? 2 : editor_.plot().channels[editor_.channel()].graded() ? 4 : 3;
    }
#endif
    unsigned map(unsigned row) const override {
        using R = ChannelEditor;
#if defined(OPENOSC_LITE)
        static constexpr unsigned root[] = {R::Channel, R::Enabled, R::Coupling, R::Probe, R::Scale, R::Zero, R::Invert, TracePage, DigitalPage};
        static constexpr unsigned trace[] = {R::Visible, R::TraceBrightness};
#else
        static constexpr unsigned root[] = {R::Channel, R::Enabled, R::Coupling, R::ProbeType, R::Probe, R::Scale, R::Zero, R::Invert,
                                            R::Filter, R::Cutoff, TracePage, DigitalPage};
        static constexpr unsigned trace[] = {R::Visible, R::TraceBrightness, R::Density, R::DensityDetail};
#endif
        static constexpr unsigned digital[] = {R::DigitalGain, R::DigitalOffset};
        if (row >= count()) return R::Rows;
#if defined(OPENOSC_LITE)
        if (page_ == Page::Root) return root[row];
#else
        constexpr unsigned FilterRow = 8;
        static_assert(root[FilterRow] == R::Filter);
        if (page_ == Page::Root) return row > FilterRow && !editor_.filter().passes() ? root[row + 1] : root[row];
#endif
        return page_ == Page::Trace ? trace[row] : digital[row];
    }
    PropertyKind kind(unsigned row) const override { return isPage(row) ? PropertyKind::Page : MappedList::kind(row); }
    TextId nameId(unsigned row) const override {
        return map(row) == TracePage ? TextId::ControlsTrace : map(row) == DigitalPage ? TextId::ScopeDigitalAdjustments : MappedList::nameId(row);
    }
    void name(unsigned row, char *output, size_t capacity) const override {
        if (isPage(row)) i18n::copy(output, capacity, nameId(row)); else MappedList::name(row, output, capacity);
    }
    void value(unsigned row, char *output, size_t capacity) const override {
        if (isPage(row)) { if (capacity) output[0] = 0; } else MappedList::value(row, output, capacity);
    }
    unsigned options(unsigned row) const override { return isPage(row) ? 0 : MappedList::options(row); }
private:
    bool isPage(unsigned row) const { return map(row) == TracePage || map(row) == DigitalPage; }
    ChannelEditor &editor_;
    const PropertyNavigator *navigator_;
    Page page_;
    bool held_;
};
// ACQUISITION as the keys show it: the controls of the capture, then the record they gave.
class AcquisitionMenu final : public MappedList {
public:
    explicit AcquisitionMenu(AcquisitionEditor &editor) : MappedList(editor) {}
    unsigned count() const override { return 7; }
    unsigned map(unsigned row) const override {
        using R = AcquisitionEditor;
        static constexpr unsigned rows[] = {R::Timebase, R::Memory, R::DeepMemory, R::Rolling, R::Interleave, R::Captured, R::Rate};
        return row < 7 ? rows[row] : unsigned(R::Rows);
    }
    unsigned index(unsigned row) const {
        for (unsigned i = 0; i < count(); ++i) if (map(i) == row) return i;
        return 0;
    }
};
} // namespace openosc::ui
