#include "openosc/ui/scope/controls.hpp"
#include "openosc/i18n/text.hpp"

namespace openosc::plot {
namespace {
constexpr unsigned rows[][7] = {
    {Controls::View, Controls::Channel, Controls::Visible, Controls::Invert, Controls::Gain, Controls::Position},
    {Controls::TraceStyle, Controls::SampleReduction, Controls::TraceInterpolation, Controls::Average, Controls::PeakHold,
     Controls::Glow},
    {Controls::GridStyle, Controls::SquareGrid, Controls::GridBrightness},
    {Controls::MathTrace, Controls::MathCoupling},
    {Controls::Zoom, Controls::Pan, Controls::CenterTrigger, Controls::ResetPan},
    {Controls::FftSource, Controls::FftWindow, Controls::FftScale, Controls::FftDc, Controls::FftFullRate,
     Controls::FftAverages, Controls::FftThd},
    {Controls::Channel, Controls::TimeCursors, Controls::VoltageCursors, Controls::CursorAX,
     Controls::CursorBX, Controls::CursorAY, Controls::CursorBY},
    {Controls::Persistence, Controls::Channel, Controls::Reference, Controls::Clear},
    {Controls::CounterSource, Controls::CounterAverage, Controls::CounterDecimals, Controls::CounterPpm, Controls::CounterEstimate,
     Controls::CounterTimed}
};
constexpr unsigned counts[] = {6, 6, 3, 2, 4, 7, 7, 4, 6};
constexpr TextId names[] = {TextId::ControlsView, TextId::ControlsTrace, TextId::ControlsGrid, TextId::Count, TextId::ScopeZoomAndPan,
                            TextId::AnalyzeSpectrumSettings, TextId::ShortcutCursorSettings, TextId::ControlsHistory, TextId::ControlsCounter};
static_assert(sizeof counts / sizeof *counts == unsigned(Controls::Group::Count) && sizeof names / sizeof *names == unsigned(Controls::Group::Count));
}
TextId Controls::groupId(unsigned g) { return g < unsigned(Group::Count) ? names[g] : TextId::Count; }
const char *Controls::groupName(unsigned g) { return g == unsigned(Group::Math) ? "MATH" : tr(groupId(g)); }
const char *Controls::section() const { return groupName(unsigned(group)); }
unsigned Controls::count() const { return counts[unsigned(group)]; }
unsigned Controls::row(unsigned index) const { return index < count() ? rows[unsigned(group)][index] : unsigned(Section); }
unsigned Controls::index(unsigned selected) const {
    for (unsigned i=0; i<count(); ++i) if (row(i)==selected) return i;
    return 0;
}
// The first group holding `selected` (Channel: the Channel group, also the Cursors' and History's row).
void Controls::open(unsigned selected) {
    if (selected==Section) return;
    listing = false;
    for (unsigned g=0; g<unsigned(Group::Count); ++g)
        for (unsigned i=0; i<counts[g]; ++i) if (rows[g][i]==selected) { group=Group(g); return; }
}
} // namespace openosc::plot
