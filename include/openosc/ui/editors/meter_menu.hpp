#pragma once
#include "openosc/ui/editors/mapped_list.hpp"
#include "openosc/ui/editors/meter_properties.hpp"

namespace openosc::ui {
// DMM > MENU > Measurement as the menu shows it (GitHub #201): the first page holds what a
// measurement needs (Range, HOLD, Relative, Display, Logging), groups open the rest. Every field is a
// row of MeterProperties, the flat list SYST:DMM:CONT and the controller bind to; a group and Saved
// sessions are rows of this view alone. Rows the board does not have (MeterProperties::count) are
// left out of their page.
class MeterMenu final : public MappedList {
public:
    enum class Page : uint8_t { Root, Logging, Statistics, Alerts, Temperature, Appearance, FunctionKeys, Count };
    // What a shown row is: a MeterProperties::Row below Group, a group (Group plus its Page), or
    // Saved sessions (the Session log's list, opened without starting a session).
    enum Entry : uint8_t { Group = 0x40, SavedSessions = 0x80, CsvFiles, None = 0xFF };
    static constexpr unsigned group(Page page) { return Group + unsigned(page); }

    explicit MeterMenu(MeterProperties &source) : MappedList(source), meter_(source) {}
    Page page() const { return page_; }
    void page(Page page) { page_ = page < Page::Count ? page : Page::Root; }
    unsigned entry(unsigned row) const; // None past the last row.
    unsigned row(unsigned entry) const; // Its shown row on this page; 0 when the page has no such row.
    bool opensGroup(unsigned row, Page &page) const; // The row opens one of the pages below the first.

    unsigned map(unsigned row) const override; // MeterProperties::Count for a row of this view.
    const char *title() const override;
    unsigned count() const override;
    PropertyKind kind(unsigned row) const override;
    TextId nameId(unsigned row) const override;
    void name(unsigned row, char *output, size_t capacity) const override;
    void value(unsigned row, char *output, size_t capacity) const override;
    unsigned options(unsigned row) const override;
    unsigned option(unsigned row) const override;
    bool choose(unsigned row, unsigned index) override;

private:
    bool own(unsigned row) const { return entry(row) >= Group; }
    MeterProperties &meter_;
    Page page_ = Page::Root;
};
} // namespace openosc::ui
