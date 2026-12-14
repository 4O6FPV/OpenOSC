#pragma once
#include "openosc/ui/editors/property_list.hpp"

namespace openosc::ui {
// A view of another PropertyList whose rows are a reordered or partial selection of the source's:
// row r here is the source's row map(r). The source stays the flat list that Remote, SCPI and JSON
// bind to; a menu shows its fields in another order or splits them into nested pages by wrapping it
// once per page. An heir sets count() and map(), and may answer itself for rows of its own (a Page
// that opens a group, say) by overriding the methods below for those rows and forwarding the rest.
class MappedList : public PropertyList {
public:
    explicit MappedList(PropertyList &source) : source_(source) {}
    // The source row that shown row `row` edits.
    virtual unsigned map(unsigned row) const = 0;
    PropertyList &source() const { return source_; }

    const char *title() const override { return source_.title(); }
    int softKey() const override { return source_.softKey(); }
    const char *notice() const override { return source_.notice(); }
    const generator::Settings *preview() const override { return source_.preview(); }
    const uint16_t *previewSamples(unsigned &points, uint32_t &revision) const override {
        return source_.previewSamples(points, revision);
    }
    PropertyKind kind(unsigned row) const override { return source_.kind(map(row)); }
    TextId nameId(unsigned row) const override { return source_.nameId(map(row)); }
    void name(unsigned row, char *output, size_t capacity) const override { source_.name(map(row), output, capacity); }
    void value(unsigned row, char *output, size_t capacity) const override { source_.value(map(row), output, capacity); }
    unsigned options(unsigned row) const override { return source_.options(map(row)); }
    unsigned option(unsigned row) const override { return source_.option(map(row)); }
    void optionName(unsigned row, unsigned index, char *output, size_t capacity) const override {
        source_.optionName(map(row), index, output, capacity);
    }
    bool choose(unsigned row, unsigned index) override { return source_.choose(map(row), index); }
    void adjust(unsigned row, int direction) override { source_.adjust(map(row), direction); }
    int coarseStep(unsigned row) const override { return source_.coarseStep(map(row)); }
    bool optionSwatch(unsigned row, unsigned index, uint32_t &rgb) const override {
        return source_.optionSwatch(map(row), index, rgb);
    }
    bool valueSwatch(unsigned row, uint32_t &rgb) const override { return source_.valueSwatch(map(row), rgb); }
    int32_t number(unsigned row) const override { return source_.number(map(row)); }
    void setNumber(unsigned row, int32_t value) override { source_.setNumber(map(row), value); }
    bool range(unsigned row, int32_t &low, int32_t &high) const override { return source_.range(map(row), low, high); }
    bool edited(unsigned row, int32_t saved) const override { return source_.edited(map(row), saved); }
    void beginEdit(unsigned row) override { source_.beginEdit(map(row)); }
    void cancelEdit(unsigned row, int32_t saved) override { source_.cancelEdit(map(row), saved); }

private:
    PropertyList &source_;
};
} // namespace openosc::ui
