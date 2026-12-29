#include "openosc/ui/editors/meter_menu.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/ui/editors/meter_log_properties.hpp"
#endif
#include "openosc/i18n/utf8.hpp"
#include <cstring>

namespace openosc::ui {
namespace {
using R = MeterProperties::Row;
using P = MeterMenu::Page;
constexpr uint8_t group(P page) { return uint8_t(MeterMenu::group(page)); }
struct Layout { TextId title; const uint8_t *entries; uint8_t count; };
// Each page's rows in their order; a page of the board's rows only shows those it has.
#if defined(OPENOSC_LITE)
constexpr uint8_t Root[] = {R::Range, R::Relative, R::Display, group(P::Statistics), group(P::Alerts), group(P::Appearance), group(P::FunctionKeys)};
#else
constexpr uint8_t Root[] = {R::Range, R::Hold, R::Relative, R::Display, group(P::Logging), group(P::Statistics), group(P::Alerts),
                            group(P::Temperature), R::CurrentLoop, R::CurrentClamp, R::DbmReference, R::DbmCustom, MeterMenu::QcCheck, group(P::Appearance), group(P::FunctionKeys)};
constexpr uint8_t Logging[] = {R::SessionLog, MeterMenu::SavedSessions, MeterMenu::CsvFiles, R::SerialOutput};
#endif
constexpr uint8_t Statistics[] = {R::Statistics, R::ResetStatistics};
constexpr uint8_t Alerts[] = {R::VoltageWarning, R::DiodeTones};
#if defined(OPENOSC_LITE)
constexpr uint8_t Appearance[] = {R::Colors, R::Digits, R::ReadingSize, R::BarGraph, R::BarUnit};
constexpr uint8_t FunctionKeys[] = {R::RememberFunction, R::F2Priority};
#else
constexpr uint8_t Temperature[] = {R::TemperatureSensor, R::ThermocoupleType, R::JunctionSource, R::ColdJunction, R::LeadResistance,
                                   R::TemperatureOffset, R::TemperatureUnit};
constexpr uint8_t Appearance[] = {R::Colors, R::Digits, R::Appearance, R::ReadingSize, R::Layout, R::BarGraph, R::BarUnit};
constexpr uint8_t FunctionKeys[] = {R::RememberFunction, R::F2Priority, R::F4Temperature, R::F4CurrentLoop};
#endif
template <size_t N> constexpr Layout page(TextId title, const uint8_t (&entries)[N]) { return {title, entries, uint8_t(N)}; }
constexpr Layout Pages[] = {
#if defined(OPENOSC_LITE)
    page(TextId::MeasurementTitle, Root), page(TextId::MeterStatisticsTitle, Statistics), page(TextId::MeterAlertsTitle, Alerts),
    page(TextId::PageAppearance, Appearance), page(TextId::MeterFunctionKeysTitle, FunctionKeys)};
#else
    page(TextId::MeasurementTitle, Root), page(TextId::MeterLoggingTitle, Logging), page(TextId::MeterStatisticsTitle, Statistics),
    page(TextId::MeterAlertsTitle, Alerts), page(TextId::MeterTemperatureTitle, Temperature), page(TextId::PageAppearance, Appearance),
    page(TextId::MeterFunctionKeysTitle, FunctionKeys)};
#endif
static_assert(sizeof Pages / sizeof *Pages == unsigned(P::Count), "a layout per page");
// A group's row name, by its page.
#if defined(OPENOSC_LITE)
constexpr TextId GroupNames[] = {TextId::MeasurementTitle, TextId::MeterStatistics, TextId::MeterAlerts, TextId::SettingsAppearance,
                                 TextId::MeterFunctionKeys};
#else
constexpr TextId GroupNames[] = {TextId::MeasurementTitle, TextId::MeterLogging, TextId::MeterStatistics, TextId::MeterAlerts,
                                 TextId::Temperature, TextId::SettingsAppearance, TextId::MeterFunctionKeys};
#endif
static_assert(sizeof GroupNames / sizeof *GroupNames == unsigned(P::Count), "a name per group");
} // namespace

unsigned MeterMenu::entry(unsigned row) const {
    const auto &layout = Pages[unsigned(page_)];
    const unsigned rows = meter_.count(); // The board's rows: those below it.
    for (unsigned i = 0; i < layout.count; ++i) {
        const unsigned shown = layout.entries[i];
        if (shown < Group && shown >= rows) continue;
#if !defined(OPENOSC_LITE)
        if (shown == group(P::Temperature) && !visible_.temperature) continue;
        if (shown == R::CurrentLoop && !visible_.currentLoop) continue;
        // The sensor's own rows: a thermocouple's type and cold junction, or an RTD's lead resistance.
        const bool rtd = meter_.temperature().rtd();
        if ((shown == R::ThermocoupleType || shown == R::JunctionSource || shown == R::ColdJunction) && rtd) continue;
        if (shown == R::LeadResistance && !rtd) continue;
#endif
        if (!row--) return shown;
    }
    return None;
}
unsigned MeterMenu::row(unsigned wanted) const {
    for (unsigned row = 0, shown; (shown = entry(row)) != None; ++row)
        if (shown == wanted) return row;
    return 0;
}
unsigned MeterMenu::count() const {
    unsigned rows = 0;
    while (entry(rows) != None) ++rows;
    return rows;
}
bool MeterMenu::opensGroup(unsigned row, Page &page) const {
    const unsigned shown = entry(row);
    if (shown <= Group || shown >= Group + unsigned(Page::Count)) return false;
    page = Page(shown - Group);
    return true;
}
unsigned MeterMenu::map(unsigned row) const {
    const unsigned shown = entry(row);
    return shown < Group ? shown : unsigned(MeterProperties::Count);
}
const char *MeterMenu::title() const { return tr(Pages[unsigned(page_)].title); }
#if !defined(OPENOSC_LITE)
const char *MeterMenu::notice() const {
    if (page_ != Page::Temperature) return MappedList::notice();
    meter_.temperatureLine(notice_, sizeof notice_);
    return notice_;
}
#endif
PropertyKind MeterMenu::kind(unsigned row) const { return own(row) ? PropertyKind::Page : MappedList::kind(row); }
TextId MeterMenu::nameId(unsigned row) const {
    const unsigned shown = entry(row);
    Page opened;
    if (opensGroup(row, opened)) return GroupNames[unsigned(opened)];
#if !defined(OPENOSC_LITE)
    if (shown == SavedSessions) return TextId::LogSavedSessions;
    if (shown == CsvFiles) return TextId::LogCsvFiles;
    if (shown == QcCheck) return TextId::QcTitle;
#endif
    // Fields named for the group they are in: Appearance's own list, Statistics' switch.
#if !defined(OPENOSC_LITE)
    if (shown == R::Appearance) return TextId::MeterCustomize;
#endif
    if (shown == R::Statistics) return TextId::MeterShowStatistics;
    return shown < Group ? MappedList::nameId(row) : TextId::Count;
}
void MeterMenu::name(unsigned row, char *output, size_t capacity) const { i18n::copy(output, capacity, nameId(row)); }
void MeterMenu::value(unsigned row, char *output, size_t capacity) const {
    if (!own(row)) { MappedList::value(row, output, capacity); return; }
    if (capacity) output[0] = 0;
#if !defined(OPENOSC_LITE)
    if (entry(row) == QcCheck) { utf8::copy(output, capacity, tr(meter_.qc() ? TextId::On : TextId::Off)); return; }
    if (entry(row) != MeterMenu::group(P::Logging)) return;
    // Logging: a session's REC and how long it has run, else CSV while CSV logging writes.
    if (meter_.session()) {
        char clock[16];
        MeterLogProperties::clock(uint64_t(meter_.sessionElapsed()) * 1000000, clock, sizeof clock);
        size_t used = 0;
        utf8::append(output, capacity, used, "REC ", 4);
        utf8::append(output, capacity, used, clock, std::strlen(clock));
    } else if (meter_.logging()) utf8::copy(output, capacity, "CSV");
#endif
}
unsigned MeterMenu::options(unsigned row) const { return own(row) ? 0 : MappedList::options(row); }
unsigned MeterMenu::option(unsigned row) const { return own(row) ? 0 : MappedList::option(row); }
bool MeterMenu::choose(unsigned row, unsigned index) { return !own(row) && MappedList::choose(row, index); }
} // namespace openosc::ui
