#include "openosc/ui/editors/scope_editor.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/acquisition/timebases.hpp"
#include "openosc/acquisition/record_depths.hpp"
#include "openosc/ui/scope/format.hpp"
#include "openosc/board/current.hpp"
#include <cstdio>

namespace openosc::ui {
namespace {
constexpr unsigned Timebases = sizeof scope::Timebases::Values / sizeof *scope::Timebases::Values;
// Off, On, and Auto where the board chooses the interleave itself (as Settings > Device > Performance).
constexpr unsigned InterleaveModes = board::Current::Features.interleaveControl() ? 3 : 2;
}
PropertyKind AcquisitionEditor::kind(unsigned row) const {
    switch (row) {
    case Timebase: case Memory: case DeepMemory: case Interleave: return PropertyKind::Choice;
    case Rolling: return PropertyKind::Toggle;
    default: return PropertyKind::Info;
    }
}
TextId AcquisitionEditor::nameId(unsigned row) const {
    static constexpr TextId names[] = {TextId::TimePerDivision, TextId::SettingsRecordMemory, TextId::Captured, TextId::CounterSampleRate,
                                       TextId::Rolling, TextId::DeepMemory, TextId::SettingsInterleaveCh1};
    return row < Rows ? names[row] : TextId::Count;
}
unsigned AcquisitionEditor::options(unsigned row) const {
    return row == Timebase ? Timebases : row == Memory ? scope::RecordBudget::StepCount : row == Rolling || row == DeepMemory ? 2
         : row == Interleave ? InterleaveModes : 0;
}
unsigned AcquisitionEditor::option(unsigned row) const {
    if (row == Timebase) {
        for (unsigned i = 0; i < Timebases; ++i) if (scope::Timebases::Values[i] == request_.timebaseNs) return i;
        return Timebases;
    }
    if (row == Memory) {
        for (unsigned i = 0; i < scope::RecordBudget::StepCount; ++i) if (scope::RecordBudget::Steps[i] == request_.recordPoints) return i;
        return scope::RecordBudget::StepCount;
    }
    return row == Rolling ? request_.rollAuto : row == DeepMemory ? !request_.longerRecord : row == Interleave ? interleave_ : 0;
}
void AcquisitionEditor::optionName(unsigned row, unsigned index, char *output, size_t capacity) const {
    if (row == Timebase && index < Timebases) plot::Format::quantity(scope::Timebases::Values[index] / 1000000000.0, "s", output, capacity);
    else if (row == Memory && index < scope::RecordBudget::StepCount) {
        char total[16]; plot::Format::points(scope::RecordBudget::Steps[index], total, sizeof total);
        i18n::format<TextId::TotalPoints>(output, capacity, total);
    } else if (row == Rolling) i18n::copy(output, capacity, index ? TextId::Auto : TextId::Off);
    else if (row == DeepMemory) i18n::copy(output, capacity, index ? TextId::DeepHigherRate : TextId::DeepLongerRecord);
    else if (row == Interleave) // On says when it runs.
        i18n::copy(output, capacity, index == 2 ? (board::Current::Features.adcInterleave ? TextId::InterleaveAutoFactory : TextId::InterleaveAutoCh1)
                                     : index ? TextId::InterleaveOnAlone : TextId::Off);
    else if (capacity) output[0] = 0;
}
void AcquisitionEditor::value(unsigned row, char *output, size_t capacity) const {
    if (row == Timebase) plot::Format::quantity(request_.timebaseNs / 1000000000.0, "s", output, capacity);
    else if (row == Memory) {
        char total[16]; plot::Format::points(request_.recordPoints, total, sizeof total);
        i18n::format<TextId::TotalPoints>(output, capacity, total);
    } else if (row == Captured) {
        // The real per-channel length of the last record, which may differ from the budget split.
        const unsigned channels = scope::RecordBudget::channels(metadata_.channels[0].enabled, metadata_.channels[1].enabled);
        if (metadata_.samples) std::snprintf(output, capacity, "%lu x %u ch", (unsigned long)metadata_.samples, channels);
        else i18n::copy(output, capacity, TextId::NoDataValue);
    } else if (row == Rate) {
        char rate[48];
        i18n::copy(rate, sizeof rate, TextId::NoDataValue);
        if (metadata_.samplesPerSecond.valid()) plot::Format::quantity(metadata_.samplesPerSecond.value(), "S/s", rate, sizeof rate);
        std::snprintf(output, capacity, "%s%s", metadata_.samplesPerSecond.valid() && !metadata_.timingVerified ? "~" : "", rate);
    } else PropertyList::value(row, output, capacity);
}
bool AcquisitionEditor::choose(unsigned row, unsigned index) {
    if (index >= options(row)) return false;
    if (row == Timebase) request_.timebaseNs = scope::Timebases::Values[index];
    else if (row == Memory) request_.recordPoints = scope::RecordBudget::Steps[index];
    else if (row == Rolling) request_.rollAuto = index;
    else if (row == DeepMemory) request_.longerRecord = index == 0;
    else if (row == Interleave) interleave_ = uint8_t(index);
    else return false;
    return true;
}
} // namespace openosc::ui
