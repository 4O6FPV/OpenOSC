#include "openosc/application/session_browser.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/storage/layout.hpp"
#include "openosc/ui/editors/meter_log_properties.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace openosc {
ui::ImageList SessionBrowser::list() const {
    if (csv() && viewing_) return readings();
    ui::ImageList page;
    static_assert(ui::ImageList::Rows == dmm::SessionCatalog::PageSize);
    page.visible = catalog_.visible();
    page.selected = catalog_.selected();
    page.first = catalog_.first();
    page.total = catalog_.count();
    page.empty = catalog_.error() ? catalog_.error() : tr(csv() ? TextId::MsgNoCsvFiles : TextId::MsgNoDmmSessions);
    page.location = storage::Layout::Logs;
    for (unsigned i = 0; i < page.visible; ++i) {
        const auto &entry = catalog_.entry(i);
        page.names[i] = entry.name;
        char *value = values_[i];
        if (csv()) {
            if (entry.bytes < 1024) std::snprintf(value, sizeof values_[i], "%lu B", static_cast<unsigned long>(entry.bytes));
            else std::snprintf(value, sizeof values_[i], "%lu KiB", static_cast<unsigned long>(1 + (entry.bytes - 1) / 1024));
        } else if (!entry.described) i18n::copy(value, sizeof values_[i], entry.bytes ? TextId::SessionNotASession : TextId::SessionEmpty);
        else {
            char span[16];
            const auto &info = entry.info;
            ui::MeterLogProperties::clock(info.ended ? info.summary.elapsedUs : 0, span, sizeof span);
            const char *mode = ui::MeterLogProperties::modeName(info.settings.mode());
            if (!info.ended) i18n::format<TextId::SessionUnfinished>(value, sizeof values_[i], mode);
            else i18n::format<TextId::SessionModeSpan>(value, sizeof values_[i], mode, span);
        }
        page.values[i] = value;
    }
    return page;
}
ui::ImageList SessionBrowser::readings() const {
    ui::ImageList page;
    static_assert(ui::ImageList::Rows == dmm::CsvReadings::PageSize);
    const auto &rows = scan_.readings();
    if (scan_.busy() || error() || !rows.visible) {
        page.empty = trend().status;
        page.location = "";
        return page;
    }
    page.visible = rows.visible;
    page.first = rows.first;
    page.selected = selectedReading_;
    page.total = scan_.records();
    for (unsigned i = 0; i < rows.visible; ++i) {
        const auto &r = rows.rows[i];
        const auto start = scan_.firstUs();
        const uint64_t ms = (r.timestampUs >= start ? r.timestampUs - start : start - r.timestampUs) / 1000;
        // The target's newlib-nano only prints 32-bit integers.
        if (ms / 3600000 > UINT32_MAX) std::strcpy(times_[i], "--");
        else std::snprintf(times_[i], sizeof times_[i], "%s%02u:%02u:%02u.%03u", r.timestampUs < start ? "-" : "",
                           unsigned(ms / 3600000), unsigned(ms / 60000 % 60), unsigned(ms / 1000 % 60), unsigned(ms % 1000));
        std::snprintf(values_[i], sizeof values_[i], "%s %s%s%s%s%s%s", r.display[0] ? r.display : "--", r.unit,
                      *r.percent ? " " : "", r.percent, *r.percent ? "%" : "", r.held ? " H" : "", r.relative ? " R" : "");
        page.names[i] = times_[i];
        page.values[i] = values_[i];
    }
    return page;
}
bool SessionBrowser::moveReading(int delta) {
    if (!csv() || scan_.state() != dmm::SessionScan::State::Ready || !scan_.records()) return false;
    const uint32_t last = scan_.records() - 1;
    const uint32_t next = uint32_t(std::clamp<int64_t>(int64_t(selectedReading_) + delta, 0, last));
    if (next == selectedReading_) return false;
    selectedReading_ = next;
    const uint32_t first = next - next % dmm::CsvReadings::PageSize;
    if (first != scan_.readings().first) scan_.page(first);
    return true;
}
bool SessionBrowser::open() {
    const auto *entry = catalog_.current();
    char path[dmm::SessionCatalog::PathBytes];
    if (!entry || !catalog_.path(path, sizeof path)) return false;
    std::snprintf(name_, sizeof name_, "%s", entry->name);
    selectedReading_ = 0;
    pending_ = windowed_ = false;
    shownProgress_ = ~0U;
    viewing_ = scan_.open(path, catalog_.kind());
    return viewing_;
}
bool SessionBrowser::fit() {
    if (!windowed_ && !scan_.records()) return false;
    const bool fitted = navigator_.fitted();
    navigator_.fit(scan_.firstUs(), scan_.lastUs());
    return change(!fitted);
}
bool SessionBrowser::cursor(int columns) {
    bool panned = false;
    const bool moved = navigator_.cursor(columns, panned);
    if (panned) pending_ = true;
    return moved;
}
// The index pass first; once it ends the whole session is fitted. A view change while a window pass
// runs starts that pass again for the new window.
bool SessionBrowser::service(uint32_t budget) {
    if (!viewing_) return false;
    using State = dmm::SessionScan::State;
    const State before = scan_.state();
    if (!csv() && before == State::Ready && !windowed_ && scan_.records()) {
        navigator_.fit(scan_.firstUs(), scan_.lastUs());
        pending_ = true;
    }
    if (pending_ && (scan_.state() == State::Ready || scan_.state() == State::Windowing)) {
        pending_ = false;
        windowed_ = scan_.window(navigator_.startUs(), navigator_.endUs());
        shownProgress_ = ~0U;
        return true;
    }
    if (!scan_.busy()) return false;
    scan_.step(budget);
    if (!scan_.busy()) return true; // A pass ended (or failed): the view shows it.
    if (csv() && scan_.state() == State::Windowing) return false; // Leave the previous page on screen until ready.
    const unsigned progress = scan_.progress() / 10;
    if (progress == shownProgress_) return false;
    shownProgress_ = progress;
    return true;
}
ui::SessionTrendData SessionBrowser::trend() const {
    ui::SessionTrendData data;
    data.info = &scan_.info();
    data.records = scan_.records();
    data.invalid = scan_.invalid();
    data.firstUs = scan_.firstUs();
    data.lastUs = scan_.lastUs();
    data.cursor = navigator_.cursorColumn();
    data.zoom = navigator_.zoomFactor();
    data.trend = windowed_ ? &scan_.trend() : nullptr;
    char *status = status_;
    using State = dmm::SessionScan::State;
    if (scan_.state() == State::Failed) data.status = scan_.error();
    else if (scan_.state() == State::Indexing) { i18n::format<TextId::SessionReadingPercent>(status, sizeof status_, i18n::Integer(long(scan_.progress()))); data.status = status; }
    else if (scan_.state() == State::Windowing || pending_) data.status = tr(TextId::MsgDrawing);
    else if (!scan_.records()) data.status = tr(TextId::MsgNoRecords);
    return data;
}
} // namespace openosc
