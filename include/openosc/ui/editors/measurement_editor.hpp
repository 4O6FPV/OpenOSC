#pragma once
#include "openosc/ui/editors/mapped_list.hpp"
#include "openosc/acquisition/readouts.hpp"
#include "openosc/ui/scope/channel_view.hpp"
#include "openosc/ui/scope/plugin_choice.hpp"
#include <cstdio>

namespace openosc::ui {
class MeasurementEditor final : public PropertyList {
public:
    void begin(const scope::ReadoutSelection &selection, plot::ChannelView view = {}) { values_ = selection; view_ = view; }
    const scope::ReadoutSelection &selection() const { return values_; }
    const plot::ChannelView &channelView() const { return view_; }
    // The on-screen channel (0: CH1, 1: CH2) whose readings the Measurements menu shows; MEAS:CONT
    // and the flat rows reach both.
    unsigned slot() const { return slot_; }
    void slot(unsigned slot) { slot_ = slot & 1U; }
    const char *title() const override { return tr(TextId::MeasurementsTitle); }
    static constexpr unsigned PerChannel = scope::ReadoutSelection::PerChannel;
    static constexpr unsigned BasisRow = 2 * PerChannel;
    // Short window f/T (GitHub #171): Off, or f and T a window too short resolves from the counter.
    static constexpr unsigned ShortWindowRow = BasisRow + 1;
    unsigned options(unsigned row) const override { return row<BasisRow ? scope::Measurements::Count : row<=ShortWindowRow ? 2 : 0; }
    unsigned option(unsigned row) const override {
        return row<BasisRow ? values_.values[view_.input(row / PerChannel)][row % PerChannel] : row==BasisRow ? unsigned(values_.basis)
             : row==ShortWindowRow ? unsigned(values_.shortWindowCounter) : 0;
    }
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override {
        if (row==BasisRow) i18n::copy(output,capacity,index ? TextId::BasisRecord : TextId::BasisScreen);
        else if (row==ShortWindowRow) i18n::copy(output,capacity,index ? TextId::FromCounter : TextId::Off);
        else i18n::copy(output,capacity,index<scope::Measurements::Count ? scope::Measurements::Names[index] : TextId::Count);
    }
    bool choose(unsigned row, unsigned index) override {
        if (index>=options(row)) return false;
        if (row==BasisRow) values_.basis=scope::ReadoutBasis(index);
        else if (row==ShortWindowRow) values_.shortWindowCounter=index!=0;
        else values_.values[view_.input(row / PerChannel)][row % PerChannel]=index;
        return true;
    }
    unsigned count() const override { return ShortWindowRow+1; }
    PropertyKind kind(unsigned) const override { return PropertyKind::Choice; }
    TextId nameId(unsigned row) const override {
        return row==BasisRow ? TextId::MeasureOver : row==ShortWindowRow ? TextId::ShortWindow : TextId::Count;
    }
    void name(unsigned row, char *output, size_t capacity) const override {
        if (row>=BasisRow) PropertyList::name(row, output, capacity);
        else i18n::format<TextId::ChannelReadout>(output, capacity, i18n::Integer(long(row / PerChannel + 1)), i18n::Integer(long(row % PerChannel + 1)));
    }
private:
    scope::ReadoutSelection values_;
    plot::ChannelView view_;
    unsigned slot_ = 0;
};
// MEASUREMENTS as the keys show it (GitHub #201 menu map): the channel, its four readings, how they
// are measured, then Frequency counter's page (Display's Counter group). Each input keeps its own
// readings: the Channel row only selects which ones the rows below edit. A plugin that reads the Scope adds a last row
// while it runs, its name with Off/On: its numbers in the footer and its marks on the trace, no part of the selection.
class MeasurementsMenu final : public MappedList {
public:
    static constexpr unsigned PerChannel = MeasurementEditor::PerChannel;
    enum Entry : unsigned { ChannelRow = 0, BasisRow = 1 + PerChannel, ShortWindowRow, CounterRow, Rows, PluginRow = Rows };
    explicit MeasurementsMenu(MeasurementEditor &editor) : MappedList(editor), editor_(editor) {}
    unsigned count() const override { return Rows + (plot::PluginChoice::numbers() ? 1 : 0); }
    unsigned map(unsigned row) const override {
        if (row > ChannelRow && row < BasisRow) return editor_.slot() * PerChannel + row - 1;
        return row == BasisRow ? MeasurementEditor::BasisRow : row == ShortWindowRow ? MeasurementEditor::ShortWindowRow
             : MeasurementEditor::ShortWindowRow + 1; // The Channel, counter and plugin rows: none of the editor's.
    }
    PropertyKind kind(unsigned row) const override {
        return row == ChannelRow ? PropertyKind::Choice : row == CounterRow ? PropertyKind::Page
             : row == PluginRow ? PropertyKind::Toggle : MappedList::kind(row);
    }
    TextId nameId(unsigned row) const override {
        return row == ChannelRow ? TextId::Channel : row == CounterRow ? TextId::ControlsCounter
             : row == PluginRow ? TextId::Count : MappedList::nameId(row);
    }
    void name(unsigned row, char *output, size_t capacity) const override {
        if (row == ChannelRow || row == CounterRow) i18n::copy(output, capacity, nameId(row));
        else if (row == PluginRow) {
            const char *plugin = plot::PluginChoice::numbers();
            std::snprintf(output, capacity, "%s", plugin ? plugin : "");
        } else MappedList::name(row, output, capacity);
    }
    void value(unsigned row, char *output, size_t capacity) const override {
        if (row == ChannelRow || row == PluginRow) optionName(row, option(row), output, capacity);
        else if (row == CounterRow) { if (capacity) output[0] = 0; }
        else MappedList::value(row, output, capacity);
    }
    unsigned options(unsigned row) const override { return row == ChannelRow || row == PluginRow ? 2 : row == CounterRow ? 0 : MappedList::options(row); }
    unsigned option(unsigned row) const override {
        return row == ChannelRow ? editor_.slot() : row == PluginRow ? unsigned(plot::PluginChoice::numbersShown()) : MappedList::option(row);
    }
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override {
        if (row == ChannelRow) std::snprintf(output, capacity, "CH%u", (index & 1U) + 1);
        else if (row == PluginRow) i18n::copy(output, capacity, index ? TextId::On : TextId::Off);
        else MappedList::optionName(row, index, output, capacity);
    }
    bool choose(unsigned row, unsigned index) override {
        if (row != ChannelRow && row != PluginRow) return MappedList::choose(row, index);
        if (index > 1) return false;
        if (row == PluginRow) plot::PluginChoice::showNumbers(index != 0);
        else editor_.slot(index);
        return true;
    }
private:
    MeasurementEditor &editor_;
};
} // namespace openosc::ui
