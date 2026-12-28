// Frequency response analysis (GitHub #72): Analyze -> Bode (FRA), on the ZT703S (DAC2) and the ZT706S
// (the USART3 module, ModuleOutput), one session and one controller for both. The sweep itself is
// scope::BodeSweep (acquisition/bode.cpp), its results scope::BodeResults (acquisition/bode_analysis.cpp),
// its CSV BodeCsvFile (bode_csv_file.cpp); here its session, the instrument behind it and the UI.
// - The generator and the capture are set through DataAccess directly, never applyGenerator/applyScope:
//   no preference changes, no saves, and GeneratorStartup follows no request (the output's ON/OFF is
//   not the user's). The sweep plays a sine at the drive chosen in its setup, set at Run only: ZT703S the
//   generator's own level, or Dedicated/Low/High, or Custom DAC codes; ZT706S the generator's amplitude
//   (the module has no DAC codes or level profiles: Drive is that one choice, no Custom rows).
// - The generator is asked once a point (BodePort::tune) and polled (tuned): the DAC is confirmed at
//   once, the module only by its acknowledge of exactly that frame with the output ON; the settle counts
//   from it. Its bounded retries are ModuleRecovery's; Failed or MaximumTuneMs fails the sweep.
// - ZT706S gating: the module's control-word bit 10 is in every Scope word (frontend 0x1600 and the
//   channels' words); only the DMM word needs generator::controlBits. Bode runs in the Scope only: no
//   enable of its own.
// - The original capture request (its channels' couplings too: the sweep's are AC, GitHub #87) and
//   generator settings and output state are kept when the sweep starts
//   and put back when it ends (done, stopped, failed) and whenever the panel goes: Exit/MODE, a mode
//   change by any path (selectMode), a shutdown (requestShutdown), Remote (setRemote), the Scope taken
//   over (HOLD, a recording, a calibration, AutoSetup), recovery. An original OFF output is switched off
//   before anything else (the old excitation never plays again). The generator's original is asked once
//   and then polled until confirmed (ON acknowledged with the original settings, or OFF confirmed): a
//   request refused is asked again (RetryMs, RetryLimit times), one the generator gave up on (or that
//   MaximumTuneMs did not confirm) ends the restore with a notice. The capture's request is tried again
//   (RetryMs) while refused. Until the restore is whole (bodeOwns) the SCPI paths that would change the
//   generator or the capture or hold its records are refused, no new sweep starts, and a mode or Remote
//   change waits for it.
// - The run as it ran (its settings, the drive that played) is kept apart from the setup: the results,
//   the Results page and the CSV are of it, whatever the setup says after. While its CSV is written the
//   points stay as they are: no new sweep starts.
// - The setup is the user's (GitHub #124): Preferences::bode, saved with the other settings at power-off.
//   Each opening of the panel takes it from there (the boot's, a Reload's or the factory defaults); a
//   committed row writes its own field back, and only a changed value asks for the save. The drive's
//   limit clamps what plays and what the rows show; the saved start and stop stay as chosen (a lower
//   drive and back keeps them).
#include "openosc/application/controller.hpp"
#include "openosc/application/menu_rows.hpp"
#include "openosc/application/scpi_backend.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/acquisition/bode.hpp"
#include "openosc/acquisition/bode_analysis.hpp"
#include "openosc/application/bode_csv_file.hpp"
#include "openosc/generator/capabilities.hpp"
#include "openosc/generator/frequency.hpp"
#include "openosc/generator/module_link.hpp"
#include "openosc/generator/module_recovery.hpp"
#include "openosc/platform/input.hpp"
#include "openosc/settings/bode_preferences.hpp"
#include "openosc/ui/editors/scope_actions.hpp"
#include "openosc/ui/scope/format.hpp"
#include <algorithm>
#include <cstdio>
#include <new>
#include <utility>

namespace openosc {
namespace {
using Sweep = scope::BodeSweep;
using Settings = scope::BodeSettings;
using Drive = ui::BodeDrive;
using Setup = BodePreferences;
// The setup's pages (Analyze > Bode): the range, the density and Run first, the drive and the sampling in
// pages of their own, then the result's rows. All: every row in one list, the one BODE:CONT serves.
enum class SetupPage : uint8_t { Main, Drive, Sampling, All };
// The saved setup's lists are the sweep's (indices into its choices) and its defaults the sweep's.
static_assert(Setup::Densities == sizeof Settings::PointsChoices / sizeof *Settings::PointsChoices &&
              Setup::Settles == sizeof Settings::SettleChoices / sizeof *Settings::SettleChoices &&
              Setup::Averages == sizeof Settings::AverageChoices / sizeof *Settings::AverageChoices &&
              Setup::Drives == unsigned(Drive::Custom) + 1, "BodePreferences' lists are the setup's");
static_assert(Setup::Steps[Setup{}.start] == Settings{}.startMillihertz && Setup::Steps[Setup{}.stop] == Settings{}.stopMillihertz &&
              Settings::PointsChoices[Setup{}.density] == Settings{}.pointsPerDecade &&
              Settings::SettleChoices[Setup{}.settle] == Settings{}.settleMs &&
              Settings::AverageChoices[Setup{}.averages] == Settings{}.averages, "BodePreferences' defaults are the sweep's");
// The session: ITCM (.bode, zeroed at reset), built in place on first use. Nothing of it in DTCM.
struct BodeSession {
    Settings settings;
    Sweep sweep;
    scope::BodePoint points[Settings::MaximumPoints];
    ScopeRequest original;
    generator::Settings generator;
    bool generatorOn = false, touched = false;
    scope::BodeCursor cursor;  // The active cursor's point, the named marker, Plot or Table.
    unsigned other = 0;        // The other cursor's point.
    bool second = false;       // B active (A otherwise): MENU swaps them. A sweep starts with B (followB).
    bool results = false;      // The Results page (over Plot/Table).
    ui::BodeGraphs graphs = ui::BodeGraphs::Both; // The plot's graphs (F3: Both, Gain, Phase, then Table).
    bool setupFromResult = false;
    SetupPage page = SetupPage::Main; // The setup's page on show.
    // The setup's drive and Custom DAC codes (with `settings`: Preferences::bode as of the panel's opening, adopt()).
    Drive drive = Drive::FromGen;
    uint16_t customLow = 0, customHigh = 0;
    // The run as it ran: its settings and the drive that played (Results, CSV), its results.
    Settings run;
    generator::Settings excitation;
    Drive runDrive = Drive::FromGen;
    scope::BodeResults analysis;
    bool saving = false;       // A CSV of it being written: no new sweep.
    unsigned measured = 0;
    uint32_t sweepId = 0;
    uint32_t timerHz = 0;      // ZT703S: the DAC timer's clock when the setup opened (the module has none).
    uint64_t maximum = 0;      // Millihertz: the sine's limit for the chosen drive (Drives::maximum).
    uint64_t tuning = 0;       // Millihertz: the frequency asked of the generator (tuned() confirms it).
    uint32_t retryAt = 0;      // A refused restore's next attempt (ms).
    uint32_t askedAt = 0;      // When the generator's original was asked (ms): MaximumTuneMs to confirm it.
    unsigned attempts = 0;     // Refused restores in a row: RetryLimit of them give up (a fault, not Busy).
    bool asked = false;        // The generator's original asked (and not refused): polled, never sent again.
    const char *abandoned = nullptr; // Given up, and why: said once.
    char status[64] = "";
};
constexpr uint32_t RetryMs = 50;
constexpr unsigned RetryLimit = 100; // 5 s of refusals: the instrument is not busy but faulty.
// The module's own bound (an exchange from submit, ModuleRecovery's rounds and their delays) under the
// sweep's backstop for a confirmation, which the restore uses too.
static_assert(board::Current::Features.generator != board::GeneratorDriver::SerialModule ||
              (generator::ModuleRecovery::Rounds + 1) * generator::ModuleLink::ExchangeMs +
              generator::ModuleRecovery::Rounds * generator::ModuleRecovery::DelayMs < Sweep::MaximumTuneMs,
              "A sweep's confirmation deadline below the module's own bounded retries");
// A request the generator took, from its driver's state alone (both drivers: the DAC confirms at once,
// the module by its acknowledge): Done once that state is confirmed, Pending while a frame or a recovery
// round is under way, Failed once the driver stopped trying. Reads only: never a send.
enum class Confirmation : uint8_t { Pending, Done, Failed };
template <class Output> Confirmation confirmation(const Output &output, bool on) {
    if (on ? output.onConfirmed() : output.offConfirmed()) return Confirmation::Done;
    if (output.busy() || output.recovering() || output.status() == DataStatus::Busy) return Confirmation::Pending;
    return Confirmation::Failed;
}
constexpr int32_t CodeMax = Setup::CodeMax, CodeCoarse = 100; // Custom DAC codes: 0..4095, Left/Right 1, Up/Down 100.
alignas(8) __attribute__((section(".bode"))) unsigned char storage[sizeof(BodeSession)];
bool built = false;
BodeSession &session() {
    if (!built) { new (storage) BodeSession(); built = true; }
    return *reinterpret_cast<BodeSession *>(storage);
}
// The frequencies offered for the start and the stop (BodePreferences::Steps below the limit, then the
// limit). frequencyAt: a saved step at or above the limit, or Setup::Limit, plays at the limit.
unsigned frequencies(uint64_t maximum) {
    unsigned n = 0;
    while (n < Setup::StepCount && Setup::Steps[n] < maximum) ++n;
    return n + 1;
}
uint64_t frequencyAt(unsigned index, uint64_t maximum) {
    return index < Setup::StepCount && Setup::Steps[index] < maximum ? Setup::Steps[index] : maximum;
}
unsigned indexOf(uint64_t millihertz, uint64_t maximum) {
    const unsigned n = frequencies(maximum);
    for (unsigned i = 0; i < n; ++i) if (frequencyAt(i, maximum) >= millihertz) return i;
    return n - 1;
}
// A start or stop as the setup saves it: its step, or Setup::Limit when it is the limit on offer.
uint8_t savedStep(uint64_t millihertz, uint64_t maximum) {
    const unsigned index = indexOf(millihertz, maximum);
    return index + 1 < frequencies(maximum) ? uint8_t(index) : Setup::Limit;
}
template <size_t N> unsigned choiceOf(const uint32_t (&values)[N], uint32_t value) {
    for (unsigned i = 0; i < N; ++i) if (values[i] == value) return i;
    return 0;
}
// The drives a board's generator offers and what each plays (one place for the board's difference):
// - ZT703S (Levels): the generator's own settings (From GEN), or them at another level; Custom with the
//   setup's codes (Levels::codes: what WaveTable spans). The limit: the DAC's for that level at the
//   timer clock the setup saw, which must be known.
// - ZT706S (the module's amplitude): From GEN only, the generator's amplitude as set. The limit: the
//   highest sine the module represents at that amplitude without lowering it; no clock of its own.
struct Drives {
    static constexpr bool Levels = generator::Capabilities::Levels;
    static constexpr unsigned Count = Levels ? unsigned(Drive::Custom) + 1 : 1;
    static constexpr bool NeedsClock = Levels;
    static generator::Settings excitation(const generator::Settings &gen, Drive drive, uint16_t low, uint16_t high) {
        auto s = gen;
        s.continuous();
        s.shape = generator::Shape::Sine;
        if (!Levels) return s;
        if (drive == Drive::Dedicated) s.level = generator::Level::Dedicated;
        else if (drive == Drive::Low) s.level = generator::Level::Low;
        else if (drive == Drive::High) s.level = generator::Level::High;
        else if (drive == Drive::Custom) { s.level = generator::Level::Custom; s.minimumCode = low; s.maximumCode = high; }
        return s;
    }
    static uint64_t maximum(const generator::Settings &excitation, uint32_t timerHz) {
        if (Levels) return generator::DacCapabilities::maximumMillihertz(generator::Shape::Sine, excitation.level, timerHz);
        return generator::ModuleCapabilities::sineMaximumMillihertz(excitation.amplitudeMillivolts);
    }
    // Why a drive cannot play at all (nullptr: it can).
    static const char *refusal(const generator::Settings &excitation) {
        if (!excitation.valid()) return tr(TextId::MsgBodeTheDriveSCodesAreNot);
        if (!Levels && !excitation.amplitudeMillivolts) return tr(TextId::MsgBodeGenAmplitudeIs0V);
        return nullptr;
    }
};
generator::Settings excitationOf(const BodeSession &s, const generator::Settings &gen) {
    return Drives::excitation(gen, s.drive, s.customLow, s.customHigh);
}
// The saved setup into the session (the panel's opening): the lists and the drive (a drive this board
// does not offer plays From GEN, the saved one kept); the start and the stop follow with limit().
void adopt(BodeSession &s, const Setup &setup) {
    s.settings.pointsPerDecade = Settings::PointsChoices[setup.density % Setup::Densities];
    s.settings.settleMs = Settings::SettleChoices[setup.settle % Setup::Settles];
    s.settings.averages = Settings::AverageChoices[setup.averages % Setup::Averages];
    s.drive = setup.drive < Drives::Count ? Drive(setup.drive) : Drive::FromGen;
    s.customLow = setup.customLow; s.customHigh = setup.customHigh;
}
// The sine's highest frequency for the drive chosen, at the clock the setup saw (ZT703S), and the saved
// start and stop under it.
void limit(BodeSession &s, const generator::Settings &gen, const Setup &setup) {
    s.maximum = Drives::maximum(excitationOf(s, gen), s.timerHz);
    s.settings.startMillihertz = frequencyAt(setup.start, s.maximum);
    s.settings.stopMillihertz = frequencyAt(setup.stop, s.maximum);
}
// The generator's timer clock the limits need: true with it read (or none needed, the ZT706S module).
bool readClock(DataAccess &data, BodeSession &s) {
    s.timerHz = data.generator().snapshot().timerHz; // The DAC timer's clock as the output last read it.
    return !Drives::NeedsClock || s.timerHz;
}
// The generator and the capture for the sweep (BodePort), straight through DataAccess.
class Instrument final : public scope::BodePort {
public:
    Instrument(DataAccess &data, BodeSession &s) : data_(data), s_(s) {}
    bool tune(uint64_t millihertz) override {
        auto &output = data_.generator();
        s_.touched = true;
        s_.tuning = millihertz;
        const auto settings = asked();
        if (!output.configure(settings)) return false; // Changed while ON: the module's frame is queued.
        return output.enabled() || output.enable();    // OFF before: ON (with them) is queued.
    }
    Tuning tuned(double &hz) override {
        const auto &output = data_.generator();
        if (!output.enabled() || !output.settings().same(asked())) return Tuning::Failed; // Not the sweep's any more.
        switch (confirmation(output, true)) {
        case Confirmation::Pending: return Tuning::Pending;
        case Confirmation::Failed: return Tuning::Failed;
        case Confirmation::Done: break;
        }
        const auto &actual = output.plan().actualHz; // What it plays (the DAC's plan, the module's frame), not the setting.
        if (!actual.valid()) return Tuning::Failed;
        hz = actual.value();
        return hz > 0 ? Tuning::Ready : Tuning::Failed;
    }
    BodePort::Drive drive() const override {
        const auto &output = data_.generator();
        if (output.onConfirmed()) return BodePort::Drive::Playing;
        return output.status() == DataStatus::HardwareError && output.snapshot().fault == generator::OutputFault::Underrun
            ? BodePort::Drive::Underrun : BodePort::Drive::Stopped;
    }
    bool configure(const ScopeRequest &request) override { s_.touched = true; return data_.configureScope(request); }
    uint64_t nowUs() const override { return data_.nowUs(); }
    bool frame(scope::FrameLease &lease) override { return data_.acquireScope(lease); }
private:
    DataAccess &data_;
    BodeSession &s_;
    generator::Settings asked() const { // The drive chosen at Run at the frequency asked.
        auto settings = s_.excitation;
        settings.frequencyHz = generator::Frequency::rational(s_.tuning);
        return settings;
    }
};
// SETUP: the start and stop frequencies, the density, Run sweep, Drive (its codes when Custom) and Sampling
// (settle, averages) as pages, then with a result: the plot, the Results page and its CSV. Rows shown are
// listed (Custom's codes only for Custom). Custom's codes are numbers over the DAC's whole range, each kept
// inside its pair (low 0..high-1, high low+1..4095): the pair always spans, no edit moves the other code
// (a cancelled edit restores exactly).
class Rows final : public ui::PropertyList {
public:
    enum Row : uint8_t { Start, Stop, Density, Settle, Averages, Level, LowCode, HighCode, Run, Plot, Results, SaveCsv, DrivePage, SamplingPage, Count };
    Rows(BodeSession &s, const generator::Settings &gen, const Setup &setup, SetupPage page) : s_(s), gen_(gen), setup_(setup), page_(page) {
        static constexpr Row MainRows[] = {Start, Stop, Density, Run, DrivePage, SamplingPage, Plot, Results, SaveCsv};
        static constexpr Row DriveRows[] = {Level, LowCode, HighCode};
        static constexpr Row SamplingRows[] = {Settle, Averages};
        static constexpr Row AllRows[] = {Start, Stop, Density, Settle, Averages, Level, LowCode, HighCode, Run, Plot, Results, SaveCsv};
        const auto list = [this](const Row *rows, unsigned n) {
            for (unsigned i = 0; i < n; ++i) {
                const Row r = rows[i];
                const bool custom = r == LowCode || r == HighCode, result = r == Plot || r == Results || r == SaveCsv;
                if ((custom && s_.drive != Drive::Custom) || (result && !s_.measured)) continue;
                rows_[n_++] = r;
            }
        };
        switch (page) {
        case SetupPage::Main: list(MainRows, sizeof MainRows / sizeof *MainRows); break;
        case SetupPage::Drive: list(DriveRows, sizeof DriveRows / sizeof *DriveRows); break;
        case SetupPage::Sampling: list(SamplingRows, sizeof SamplingRows / sizeof *SamplingRows); break;
        case SetupPage::All: list(AllRows, sizeof AllRows / sizeof *AllRows); break;
        }
    }
    Rows(BodeSession &s, const generator::Settings &gen, const Setup &setup) : Rows(s, gen, setup, s.page) {}
    // The page a Page row opens, and the row of Main that opens a page.
    static SetupPage opens(Row row) { return row == DrivePage ? SetupPage::Drive : row == SamplingPage ? SetupPage::Sampling : SetupPage::Main; }
    static Row opener(SetupPage page) { return page == SetupPage::Sampling ? SamplingPage : DrivePage; }
    Row at(unsigned index) const { return index < n_ ? rows_[index] : Count; }
    unsigned index(Row row) const { for (unsigned i = 0; i < n_; ++i) if (rows_[i] == row) return i; return 0; }
    const char *title() const override {
        return tr(page_ == SetupPage::Drive ? TextId::BodeDriveTitle : page_ == SetupPage::Sampling ? TextId::BodeSamplingTitle : TextId::MsgBodeFra);
    }
    const char *notice() const override { return tr(TextId::MsgCh1DutInputCh2DutOutput); }
    unsigned count() const override { return n_; }
    ui::PropertyKind kind(unsigned i) const override {
        const auto row = at(i);
        if (row == DrivePage || row == SamplingPage) return ui::PropertyKind::Page;
        return row == LowCode || row == HighCode ? ui::PropertyKind::Number : row < Run ? ui::PropertyKind::Choice : ui::PropertyKind::Action;
    }
    void value(unsigned i, char *out, size_t capacity) const override {
        if (kind(i) == ui::PropertyKind::Number) std::snprintf(out, capacity, "%ld", long(number(i)));
        // The drive that will play, on its page's row and beside Run sweep: in view before the start.
        else if (at(i) == DrivePage || (at(i) == Run && page_ == SetupPage::Main)) driveName(s_.drive, out, capacity);
        else if (at(i) == SamplingPage) // "20 ms, x3": the settle and the averages.
            std::snprintf(out, capacity, "%u ms, x%u", unsigned(s_.settings.settleMs), unsigned(s_.settings.averages));
        else PropertyList::value(i, out, capacity);
    }
    int32_t number(unsigned i) const override { return at(i) == LowCode ? s_.customLow : at(i) == HighCode ? s_.customHigh : 0; }
    bool range(unsigned i, int32_t &low, int32_t &high) const override {
        if (at(i) == LowCode) { low = 0; high = s_.customHigh - 1; return true; }
        if (at(i) == HighCode) { low = s_.customLow + 1; high = CodeMax; return true; }
        return false;
    }
    void setNumber(unsigned i, int32_t value) override {
        int32_t low, high;
        if (!range(i, low, high)) return;
        (at(i) == LowCode ? s_.customLow : s_.customHigh) = uint16_t(std::clamp(value, low, high));
    }
    void adjust(unsigned i, int delta) override { setNumber(i, number(i) + delta); }
    int coarseStep(unsigned) const override { return CodeCoarse; }
    TextId nameId(unsigned i) const override {
        using T = TextId;
        static constexpr T Names[] = {T::BodeStartFrequency, T::BodeStopFrequency, T::BodePointsPerDecade, T::BodeSettle, T::BodeAverages,
                                      T::BodeDrive, T::BodeCustomLow, T::BodeCustomHigh, T::BodeRunSweep, T::BodeShowPlot, T::BodeResults,
                                      T::BodeSaveCsv, T::BodeDrive, T::BodeSampling};
        static_assert(sizeof Names / sizeof *Names == Count);
        return at(i) < Count ? Names[at(i)] : T::Count;
    }
    unsigned options(unsigned i) const override {
        switch (at(i)) {
        case Start: case Stop: return frequencies(s_.maximum);
        case Density: return sizeof Settings::PointsChoices / sizeof *Settings::PointsChoices;
        case Settle: return sizeof Settings::SettleChoices / sizeof *Settings::SettleChoices;
        case Averages: return sizeof Settings::AverageChoices / sizeof *Settings::AverageChoices;
        case Level: return Drives::Count;
        default: return 0;
        }
    }
    unsigned option(unsigned i) const override {
        switch (at(i)) {
        case Start: return indexOf(s_.settings.startMillihertz, s_.maximum);
        case Stop: return indexOf(s_.settings.stopMillihertz, s_.maximum);
        case Density: return choiceOf(Settings::PointsChoices, s_.settings.pointsPerDecade);
        case Settle: return choiceOf(Settings::SettleChoices, s_.settings.settleMs);
        case Averages: return choiceOf(Settings::AverageChoices, s_.settings.averages);
        case Level: return unsigned(s_.drive);
        default: return 0;
        }
    }
    void optionName(unsigned i, unsigned index, char *out, size_t capacity) const override {
        switch (at(i)) {
        case Start: case Stop: plot::Format::quantity(frequencyAt(index, s_.maximum) / 1000.0, "Hz", out, capacity, 3); break;
        case Density: std::snprintf(out, capacity, "%u", unsigned(Settings::PointsChoices[index % 4])); break;
        case Settle: std::snprintf(out, capacity, "%u ms", unsigned(Settings::SettleChoices[index % 8])); break;
        case Averages: std::snprintf(out, capacity, "%u", unsigned(Settings::AverageChoices[index % 3])); break;
        case Level: case DrivePage: driveName(Drive(index), out, capacity); break;
        default: if (capacity) out[0] = 0;
        }
    }
    bool choose(unsigned i, unsigned index) override {
        auto &t = s_.settings;
        switch (at(i)) {
        case Start: t.startMillihertz = frequencyAt(index, s_.maximum); return true;
        case Stop: t.stopMillihertz = frequencyAt(index, s_.maximum); return true;
        case Density: if (index >= 4) return false; t.pointsPerDecade = Settings::PointsChoices[index]; return true;
        case Settle: if (index >= 8) return false; t.settleMs = Settings::SettleChoices[index]; return true;
        case Averages: if (index >= 3) return false; t.averages = Settings::AverageChoices[index]; return true;
        case Level:
            if (index >= Drives::Count) return false;
            s_.drive = Drive(index); limit(s_, gen_, setup_); return true;
        default: return false;
        }
    }
    // Row i's value as committed into the saved setup; true when that changed it (a save is due). Out of
    // line: a leaf, its frame off bodeKeys' (the start of a sweep below it is that chain's deepest).
    [[gnu::noinline]] bool keep(unsigned i, Setup &setup) const {
        const auto before = setup;
        const auto &t = s_.settings;
        switch (at(i)) {
        case Start: setup.start = savedStep(t.startMillihertz, s_.maximum); break;
        case Stop: setup.stop = savedStep(t.stopMillihertz, s_.maximum); break;
        case Density: setup.density = uint8_t(choiceOf(Settings::PointsChoices, t.pointsPerDecade)); break;
        case Settle: setup.settle = uint8_t(choiceOf(Settings::SettleChoices, t.settleMs)); break;
        case Averages: setup.averages = uint8_t(choiceOf(Settings::AverageChoices, t.averages)); break;
        case Level: setup.drive = uint8_t(s_.drive); break;
        case LowCode: case HighCode: setup.customLow = s_.customLow; setup.customHigh = s_.customHigh; break;
        default: break;
        }
        return setup != before;
    }
private:
    void driveName(Drive drive, char *out, size_t capacity) const {
        if (drive == Drive::FromGen) { // "GEN: Low": the generator's own level, as set now.
            char level[24]; generator::LevelText::name(gen_, level, sizeof level);
            i18n::format<TextId::BodeDriveFromGenerator>(out, capacity, level);
        } else std::snprintf(out, capacity, "%s", ui::BodeView::driveName(drive));
    }
    BodeSession &s_;
    const generator::Settings &gen_;
    const Setup &setup_;
    SetupPage page_;
    Row rows_[Count]{};
    unsigned n_ = 0;
};
// The instrument as it was before the sweep; true once all of it is back (or nothing was changed). The
// sweep's lease goes first. The generator's original is asked once: an original OFF is switched off
// before its settings return (a configure while off plays nothing: the DAC halted, the module's
// settings kept for its next ON), an original ON gets its settings (while on: the DAC restarts with
// them, the module's frame is queued) and is switched on. Then it is only polled (confirmation(): no
// disable() or enable() again, which after a module failure would be a new request): a refused ask is
// asked again (RetryMs, RetryLimit), a request the driver gave up on or MaximumTuneMs did not confirm
// ends the restore (abandoned, said once). The capture's request returns (staged for the next RUN while
// HOLD keeps a record), tried again while refused. Ownership (`touched`) ends only with all of it.
bool restore(DataAccess &data, BodeSession &s, uint32_t now) {
    s.sweep.cancel();
    if (!s.touched) return true;
    auto &output = data.generator();
    bool refused = false;
    if (!s.asked) {
        if (!s.generatorOn) {
            // An interrupted DAC holds the jack quiet until OFF. Release that hold when
            // restoring the original OFF output so the Scope reference can run again.
            if (output.enabled() || (Drives::NeedsClock && output.status() == DataStatus::HardwareError)) output.disable();
            s.asked = !output.enabled() && output.configure(s.generator);
        } else s.asked = output.configure(s.generator) && output.enable();
        if (s.asked) s.askedAt = now;
        else refused = true;
    }
    bool generator = false;
    if (s.asked) {
        const bool kept = output.enabled() == s.generatorOn && output.settings().same(s.generator);
        const auto state = kept ? confirmation(output, s.generatorOn) : Confirmation::Failed;
        if (state == Confirmation::Done) generator = true;
        else if (state == Confirmation::Failed || now - s.askedAt >= Sweep::MaximumTuneMs) {
            s.abandoned = tr(TextId::MsgBodeGenDidNotConfirmItsRestore);
            generator = true; // The generator's part ends here (its driver keeps the original as the request).
        }
    }
    const bool scope = data.scopeRequest().same(s.original) ||
        (data.scopeHeld() ? data.stageScope(s.original) : data.configureScope(s.original));
    if (!scope) refused = true;
    if (generator && scope) { s.touched = false; s.asked = false; s.attempts = 0; return true; }
    if (refused && ++s.attempts >= RetryLimit) { // Never a lock for ever.
        s.touched = false; s.asked = false; s.attempts = 0;
        s.abandoned = tr(TextId::MsgBodeRestoreRefusedCheckGenAndThe);
    }
    s.retryAt = refused ? now + RetryMs : now; // A confirmation is polled every pass.
    return false;
}
// The sweep's end in the header: how many of its points are valid of those measured (and of all).
void ended(BodeSession &s, TextId word) {
    unsigned valid = 0;
    for (unsigned i = 0; i < s.measured; ++i) valid += s.points[i].valid();
    const i18n::Integer good{long(valid)}, measured{long(s.measured)}, count{long(s.sweep.count())};
    if (s.measured == s.sweep.count()) i18n::format<TextId::BodeEndedAll>(s.status, sizeof s.status, tr(word), good, measured);
    else i18n::format<TextId::BodeEndedPart>(s.status, sizeof s.status, tr(word), measured, count, good);
}
void sweeping(BodeSession &s) {
    i18n::format<TextId::BodeSweepProgress>(s.status, sizeof s.status, i18n::Integer(long(s.measured)), i18n::Integer(long(s.sweep.count())));
}
// GitHub #79: A stays where it is (the sweep's first point, until moved); B follows the newest point while it
// is on it, whichever cursor is active: moved elsewhere, or put on a named marker, it stays there.
void followB(BodeSession &s, unsigned before) {
    scope::BodeCursor b = s.cursor;
    if (!s.second) { b.point = s.other; b.marker = scope::BodeMarkers::None; }
    if (b.marker != scope::BodeMarkers::None) return;
    b.follow(before, s.measured);
    (s.second ? s.cursor.point : s.other) = b.point;
}
// Up/Down on the plot: the next named marker the graphs shown can show (the gain's Peak and -3 dB, the
// phase's crossings); false (nothing changed) when there is none.
bool jumpShown(scope::BodeCursor &cursor, bool up, const BodeSession &s) {
    auto at = cursor;
    for (unsigned k = 0; k < scope::BodeMarkers::Named; ++k) {
        if (!at.jump(up, s.points, s.measured)) return false;
        const bool phase = at.marker >= scope::BodeMarkers::Phase0;
        if (phase ? ui::showsPhase(s.graphs) : ui::showsGain(s.graphs)) { cursor = at; return true; }
    }
    return false;
}
// F3 on the result: Results back to the plot; the plot's graphs Both, Gain, Phase, then the table, then the plot.
void nextView(BodeSession &s) {
    auto &cursor = s.cursor;
    if (s.results) { s.results = false; cursor.table = false; return; }
    if (cursor.table) { cursor.table = false; s.graphs = ui::BodeGraphs::Both; return; }
    if (s.graphs == ui::BodeGraphs::Phase) { cursor.table = true; return; } // The same points in the other form.
    s.graphs = s.graphs == ui::BodeGraphs::Both ? ui::BodeGraphs::Gain : ui::BodeGraphs::Phase;
    // A marker the new graph does not show is no longer where Up/Down went.
    const bool phase = cursor.marker >= scope::BodeMarkers::Phase0;
    if (cursor.marker != scope::BodeMarkers::None && !(phase ? ui::showsPhase(s.graphs) : ui::showsGain(s.graphs)))
        cursor.marker = scope::BodeMarkers::None;
}
const char *failure(Sweep::Failure f) {
    return f == Sweep::Failure::Generator ? tr(TextId::MsgBodeStoppedGeneratorRefusedTheFrequency)
        : f == Sweep::Failure::Underrun ? tr(TextId::MsgBodeStoppedRepeatedDacUnderrun)
        : f == Sweep::Failure::Unconfirmed ? tr(TextId::MsgBodeStoppedGeneratorDidNotConfirmThe) : tr(TextId::MsgBodeStoppedCaptureRefused);
}
} // namespace

bool ApplicationController::bodeRunning() const { return built && panel_ == Panel::Bode && session().sweep.running(); }
bool ApplicationController::bodeOwns() const { return built && (session().touched || session().sweep.running()); }
bool ApplicationController::bodeRestoring() const { return bodeOwns() && !session().sweep.running(); }
void ApplicationController::openBode(uint32_t now) {
    if (generator::PwmOnly) { view_.notify(Tooltip::Unavailable, tr(TextId::SettingsActionUnavailable), now); return; } // No sine.
    const auto &request = data_.scopeRequest();
    const TextId why = state_.mode != MeasurementMode::Oscilloscope || remote_ ? TextId::MsgBodeNeedsScope
        : data_.scopeHeld() ? TextId::MsgBodeNeedsRun
        : !request.frontend.enabled[0] || !request.frontend.enabled[1] ? TextId::MsgBodeNeedsChannels
        : data_.scopeMetadata().layout == scope::Layout::InterleavedCh1 ? TextId::MsgBodeNeedsNoInterleave
        : data_.scopeRecording() || data_.zeroBusy() || autoBusy() ? TextId::MsgFinishRunningOperation
        : TextId::Count;
    if (why != TextId::Count) { view_.notify(Tooltip::Unavailable, tr(why), now); return; }
    if (data_.generator().status() == DataStatus::HardwareError) { view_.notify(Tooltip::Critical, tr(TextId::MsgGeneratorFaultSwitchItOffAndOn), now); return; }
    if (data_.generator().busy()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgGeneratorBusyTryAgainWhenGenIs), now); return; } // A ZT706S frame on its way.
    auto &s = session();
    if (!restore(data_, s, now)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeTheLastSweepSRestoreIs), now); return; } // Never two sessions' originals.
    if (!readClock(data_, s)) { view_.notify(Tooltip::Critical, tr(TextId::MsgGeneratorClockUnknownSwitchGenOnAnd), now); return; }
    adopt(s, prefs_.bode); // The saved setup (GitHub #124): the boot's, a Reload's or the defaults.
    limit(s, data_.generator().settings(), prefs_.bode);
    panel_ = Panel::Bode;
    s.cursor.table = false; s.cursor.marker = scope::BodeMarkers::None; s.results = false; // The plot first.
    s.setupFromResult = false;
    showBode(false);
}
void ApplicationController::showBode(bool plot) {
    auto &s = session();
    if (!plot) {
        view_.bode().hide();
        s.page = SetupPage::Main;
        const Rows rows(s, data_.generator().settings(), prefs_.bode);
        navigator_.reset(rows.index(Rows::Run));
        view_.properties(rows, navigator_);
        return;
    }
    ui::BodeViewData d;
    d.points = s.points; d.count = s.sweep.count(); d.measured = s.measured;
    d.cursor = s.cursor; d.other = s.other; d.second = s.second; d.results = s.results; d.graphs = s.graphs;
    d.running = s.sweep.running();
    d.markers = scope::BodeMarkers::of(s.points, s.measured);
    d.analysis = &s.analysis; d.run = &s.run; d.excitation = &s.excitation; d.drive = s.runDrive;
    d.status = s.status;
    d.startHz = s.sweep.grid().start / 1000.0; d.stopHz = s.sweep.grid().stop / 1000.0;
    view_.bodePlot(d); // The host's overlay: nothing of the Scope drawn under it.
}
void ApplicationController::finishBode(uint32_t now, Tooltip kind, const char *notice) {
    if (panel_ != Panel::Bode) return;
    // Not whole yet: serviceBode polls a confirmation (a ZT706S acknowledge) or tries a refusal again.
    if (!restore(data_, session(), now)) { // The restore goes on (serviceBode): what the output does now matters.
        notice = session().asked ? tr(TextId::MsgBodeClosedRestoringGen) : tr(TextId::MsgBodeInstrumentBusyRestoring);
        kind = Tooltip::Critical;
    }
    view_.bode().hide();
    closePanel();
    dataRefresh_ = true;
    if (notice) view_.notify(kind, notice, now);
}
void ApplicationController::startBodeSweep(uint32_t now) {
    auto &s = session();
    if (s.saving || bodeCsvFile().busy()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeSavingTheCsvTheNextSweep), now); return; }
    // The DAC clock and the generator's level (amplitude) as they are now (a host may have changed either
    // since the setup opened, e.g. over SCPI while the result showed): the limit, then the grid, from them.
    if (!readClock(data_, s)) { view_.notify(Tooltip::Critical, tr(TextId::MsgGeneratorClockUnknownSwitchGenOnAnd), now); return; }
    limit(s, data_.generator().settings(), prefs_.bode);
    const auto grid = scope::BodeGrid::of(s.settings, 1000, s.maximum);
    if (!grid.valid()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeStopMustBeAboveStart), now); return; }
    if (!restore(data_, s, now)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeTheLastSweepSRestoreIs), now); return; }
    // The originals only from a settled generator: a ZT706S frame still on its way (the user's, or a
    // recovery round) would make enabled() an intent, not the state the restore must return to.
    const auto &output = data_.generator();
    const auto original = confirmation(output, output.enabled());
    if (original == Confirmation::Pending) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgGeneratorBusyTryAgainWhenGenIs), now); return; }
    if (original == Confirmation::Failed) { view_.notify(Tooltip::Critical, tr(TextId::MsgGeneratorStateUnconfirmedSetOutputInGen), now); return; }
    s.original = data_.scopeRequest();
    s.generator = output.settings();
    s.generatorOn = output.enabled();
    const auto excitation = excitationOf(s, s.generator);
    if (const char *why = Drives::refusal(excitation)) { view_.notify(Tooltip::Unavailable, why, now); return; }
    if (!s.original.voltageOnly()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgNeedsVoltageProbe), now); return; }
    if (!s.sweep.start(s.settings, grid, s.original, s.points)) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeCannotStart), now); return; }
    if (++s.sweepId == 0) ++s.sweepId;
    s.run = s.settings; s.excitation = excitation; s.runDrive = s.drive; // The run as it runs.
    s.analysis = {};
    // A and B at the first point, B active: B follows the sweep, B - A from its start (GitHub #79).
    s.measured = 0; s.cursor.point = 0; s.other = 0; s.second = true; s.cursor.marker = scope::BodeMarkers::None;
    i18n::format<TextId::BodeSweepProgress>(s.status, sizeof s.status, "0", i18n::Integer(long(grid.count)));
    showBode(true);
}
// Setup's Save CSV: the run as it ran, its points (unchanged while it is written: no sweep starts).
void ApplicationController::saveBodeCsv(uint32_t now) {
    auto &s = session();
    auto &csv = bodeCsvFile();
    // No new file once a power off, restart or Recovery is under way (or queued): as saveDecoderCsv.
    if (shutdown_ != Shutdown::None || shutdownSequence_.active() || recoveryPending_) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeNoCsvWhileShuttingDown), now); return; }
    if (csv.busy()) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeACsvIsBeingSaved), now); return; }
    if (s.sweep.running() || !s.measured) { view_.notify(Tooltip::Unavailable, tr(TextId::MsgBodeNothingFinishedToSave), now); return; }
    BodeCsvRun run;
    run.settings = s.run; run.grid = s.sweep.grid(); run.excitation = s.excitation;
    run.points = s.points; run.count = s.measured; run.complete = s.sweep.state() == Sweep::State::Done && s.measured == s.sweep.count();
    if (!csv.start(fs_, run)) {
        char text[128]; i18n::format<TextId::BodeCsvNotSaved>(text, sizeof text, csv.errorText() ? csv.errorText() : tr(TextId::Refused));
        view_.notify(Tooltip::Critical, text, now);
        return;
    }
    s.saving = true;
    view_.notify(Tooltip::Progress, tr(TextId::MsgBodeSavingCsv), now);
}
void ApplicationController::bodeKeys(const KeyEvents &events, uint32_t keys, uint32_t now) {
    auto &s = session();
    if (events.shortPress & Keypad::Mode) { finishBode(now, Tooltip::Done, tr(TextId::MsgBodeClosedScopeRestored)); return; }
    // HOLD/SAVE held: the screenshot, as on every screen (GitHub #76), from the setup, plot, table or results;
    // the sweep goes on (its CSV waits while the image is written). A short HOLD stays as it was: nothing here.
    if (events.longPress & Keypad::HoldSave) { startScreenshot(now); return; }
    if (!view_.bode().visible()) { // SETUP rows.
        using Outcome = ui::PropertyNavigator::Outcome;
        Outcome outcome;
        Rows::Row row;
        { // The rows the keys act on end here: `shown` below takes their stack slot.
            Rows rows(s, data_.generator().settings(), prefs_.bode);
            outcome = navigator_.keys(keys, rows);
            row = rows.at(navigator_.row());
            // A committed row into the saved setup (GitHub #124): saved at power-off, a value that is already saved asks nothing.
            if (outcome == Outcome::Changed && rows.keep(navigator_.row(), prefs_.bode)) changed(now);
        }
        if (outcome == Outcome::Back && s.page != SetupPage::Main) { // Drive or Sampling: Main on its row.
            const auto opener = Rows::opener(s.page);
            s.page = SetupPage::Main;
            const Rows parent(s, data_.generator().settings(), prefs_.bode);
            navigator_.reset(parent.index(opener));
            view_.properties(parent, navigator_);
            return;
        }
        if (outcome == Outcome::Open) { // Drive or Sampling: its page from its first row.
            s.page = Rows::opens(row);
            navigator_.reset();
            const Rows page(s, data_.generator().settings(), prefs_.bode);
            view_.properties(page, navigator_);
            return;
        }
        if (outcome == Outcome::Back) {
            if (s.setupFromResult) showBode(true);
            else openAnalyze(ui::ScopeActions::Bode);
            return;
        }
        if (outcome == Outcome::Activate) {
            if (row == Rows::Run) { startBodeSweep(now); return; }
            if (row == Rows::Plot || row == Rows::Results) { s.results = row == Rows::Results; showBode(true); return; }
            if (row == Rows::SaveCsv) saveBodeCsv(now);
        }
        const Rows shown(s, data_.generator().settings(), prefs_.bode); // A drive's change shows or hides Custom's codes.
        view_.properties(shown, navigator_);
        return;
    }
    // The result: F1 Run/Stop, F2 setup, F3 the view (nextView), F4 exit; MENU swaps the active cursor (A/B);
    // Left/Right move it one point; Up/Down the named markers of the graphs shown (Plot) or a page (Table).
    if (keys & Keypad::F4) { finishBode(now, Tooltip::Done, tr(TextId::MsgBodeClosedScopeRestored)); return; }
    if (keys & Keypad::F1) {
        if (bodeRunning()) {
            restore(data_, s, now);
            ended(s, TextId::BodeStopped);
        } else { startBodeSweep(now); return; }
    }
    if ((keys & Keypad::F2) && !bodeRunning()) {
        s.setupFromResult = true;
        showBode(false);
        return;
    }
    auto &cursor = s.cursor;
    if (keys & Keypad::Menu) { std::swap(cursor.point, s.other); s.second = !s.second; cursor.marker = scope::BodeMarkers::None; }
    if (keys & Keypad::F3) nextView(s);
    if (!s.results) {
        if (keys & Keypad::Left) cursor.step(-1, s.measured);
        if (keys & Keypad::Right) cursor.step(1, s.measured);
        if (keys & (Keypad::Up | Keypad::Down)) {
            const bool up = keys & Keypad::Up;
            if (cursor.table) cursor.page(up ? -1 : 1, s.measured);
            else if (!jumpShown(cursor, up, s)) view_.notify(Tooltip::Unavailable, tr(TextId::MsgNoMarkersInThisSweepYet), now);
        }
    }
    showBode(true);
}
void ApplicationController::serviceBode(uint32_t now) {
    // The CSV's writer: a bounded step a pass, whatever is on show; its outcome said once.
    auto &csv = bodeCsvFile();
    if (!shots_.busy()) csv.service(); // A screenshot's file first: one writer at a time, as the decoder's CSV.
    if (!built) return;
    auto &s = session();
    if (s.saving && !csv.busy()) {
        s.saving = false;
        char text[128];
        if (csv.savedPath()) i18n::format<TextId::BodeCsvSaved>(text, sizeof text, csv.savedPath());
        else i18n::format<TextId::BodeCsvNotSaved>(text, sizeof text, csv.errorText() ? csv.errorText() : tr(TextId::OutcomeCancelled));
        view_.notify(csv.savedPath() ? Tooltip::Done : Tooltip::Critical, text, now);
    }
    // A refused restore again (after the panel went too: a path that closed it); not while the instrument
    // shuts down (it stops everything itself and keeps the user's preferences, which the sweep never changed).
    // A confirmation still pending (the ZT706S module's acknowledge) is polled every pass, nothing sent.
    const bool retry = s.touched && !s.sweep.running() && int32_t(now - s.retryAt) >= 0 && shutdown_ == Shutdown::None;
    if (retry && restore(data_, s, now)) dataRefresh_ = true; // Whole: Run is offered again.
    if (s.abandoned) { view_.notify(Tooltip::Critical, s.abandoned, now); s.abandoned = nullptr; }
    if (panel_ != Panel::Bode) return;
    const char *taken = shutdown_ != Shutdown::None || recoveryPending_ ? "" : remote_ ? tr(TextId::MsgBodeStoppedRemote)
        : state_.mode != MeasurementMode::Oscilloscope ? "" : nullptr;
    if (taken) { finishBode(now, Tooltip::Advisory, *taken ? taken : nullptr); return; }
    if (!s.sweep.running()) return;
    if (data_.scopeHeld() || data_.scopeRecording() || data_.zeroBusy() || autoBusy()) {
        restore(data_, s, now);
        ended(s, TextId::BodeStopped);
        view_.notify(Tooltip::Advisory, tr(TextId::MsgBodeStoppedTheCaptureWasTakenOver), now);
        showBode(true);
        return;
    }
    decoder_.dropHostRecord(); // A host's decoded record would hold the capture's one slot.
    // A USB host keeps the record it last read leased for 10 s, and that lease makes the sweep's capture fail.
    data_.frameHosts().releaseWaveforms();
    Instrument port(data_, s);
    s.sweep.step(port);
    if (s.sweep.index() != s.measured) {
        const unsigned before = s.measured;
        s.measured = s.sweep.index();
        followB(s, before); // B on the newest point: the next one; A, or B placed elsewhere: stays.
        s.analysis = scope::BodeResults::of(s.points, s.measured);
        sweeping(s);
        if (view_.bode().visible()) showBode(true);
    }
    if (s.sweep.state() == Sweep::State::Done) {
        restore(data_, s, now);
        ended(s, TextId::BodeDone);
        showBode(true);
    } else if (s.sweep.state() == Sweep::State::Failed) {
        const auto f = s.sweep.failure();
        restore(data_, s, now);
        ended(s, TextId::BodeFail);
        view_.notify(Tooltip::Critical, failure(f), now);
        showBode(true);
    }
}
scpi::BodeReading InstrumentBackend::bodeReading() const {
    if (!built) return {};
    const auto &s = session();
    const char *state = "IDLE";
    if (s.sweep.running()) state = "RUN";
    else switch (s.sweep.state()) {
        case Sweep::State::Done: state = "DONE"; break;
        case Sweep::State::Cancelled: state = "STOPPED"; break;
        case Sweep::State::Failed: state = "FAILED"; break;
        default: break;
    }
    return {s.points, state, s.sweep.count(), s.measured, s.sweepId};
}
// BODE:CONT (GitHub #333, remote/menus.cpp): the setup's rows while the panel is open and no sweep runs
// (closed or running: -221), each committed into the saved setup as its keys commit it.
int16_t ApplicationController::remoteBodeSetup(const char *name, const MenuRequest &request, uint32_t now) {
    static constexpr MenuRows::Token Tokens[] = {
        {"START", Rows::Start}, {"STOP", Rows::Stop}, {"DENSITY", Rows::Density}, {"SETTLE", Rows::Settle},
        {"AVERAGES", Rows::Averages}, {"DRIVE", Rows::Level}, {"LOWCODE", Rows::LowCode}, {"HIGHCODE", Rows::HighCode}};
    const auto *token = MenuRows::find(name, Tokens);
    if (!token) return -224;
    if (panel_ != Panel::Bode || bodeRunning()) return -221;
    auto &s = session();
    const bool setup = !view_.bode().visible(); // The rows on show (else the plot, results or table).
    const bool write = request.op == MenuRequest::Op::Write;
    if (write && setup) { Rows shown(s, data_.generator().settings(), prefs_.bode); cancelPanelEdit(Panel::Bode, shown); }
    Rows rows(s, data_.generator().settings(), prefs_.bode, SetupPage::All); // Every row, whichever page is on show.
    const unsigned index = rows.index(Rows::Row(token->row));
    if (rows.at(index) != token->row) return -221; // Custom's codes for the Custom drive only.
    MenuRows::Outcome outcome;
    const int16_t code = MenuRows::serve(rows, index, request, outcome);
    if (outcome == MenuRows::Outcome::Changed && rows.keep(index, prefs_.bode)) changed(now);
    if (outcome != MenuRows::Outcome::None && setup) { // A drive's change shows or hides Custom's codes.
        const Rows shown(s, data_.generator().settings(), prefs_.bode);
        if (navigator_.row() >= shown.count()) navigator_.reset(shown.count() ? shown.count() - 1 : 0);
        view_.properties(shown, navigator_);
    }
    return code;
}
// BODE:ACT: the panel's own actions as its keys run them (Analyze > Bode, Run, F1 Stop, F2 setup, the
// setup's Plot, Results and Save CSV, F4/MODE exit). Refused (-221) where the keys could not run them.
int16_t ApplicationController::remoteBodeAction(const char *name, const MenuRequest &request, uint32_t now) {
    enum : uint8_t { Open, Run, Stop, Setup, Plot, Results, SaveCsv, Exit };
    static constexpr MenuRows::Token Tokens[] = {{"OPEN", Open}, {"RUN", Run}, {"STOP", Stop}, {"SETUP", Setup}, {"PLOT", Plot},
                                                 {"RESULTS", Results}, {"SAVECSV", SaveCsv}, {"EXIT", Exit}};
    const auto *token = MenuRows::find(name, Tokens);
    if (!token) return -224;
    if (generator::PwmOnly) return -241; // Hardware missing: the jack has no sine for a sweep.
    const bool busy = shutdown_ != Shutdown::None || data_.zeroBusy() || autoBusy() || data_.interleaveMeasurement().active();
    if (token->row == Open) {
        if (panel_ == Panel::Bode) return 0;
        // Over a property panel as from Analyze; never over Settings, a list of files, a confirmation or a wizard.
        const bool modal = state_.settingsOpen || panel_ == Panel::Confirmation || panel_ == Panel::Images || panel_ == Panel::Captures ||
                           panel_ == Panel::Sessions || panel_ == Panel::QcFiles || panel_ == Panel::AwgFiles || panel_ == Panel::Zero ||
                           panel_ == Panel::InterleaveMatch || panel_ == Panel::GainMatch || panel_ == Panel::Companion || panel_ == Panel::Themes ||
                           panel_ == Panel::Plugins;
        if (busy || modal) return -221;
        openBode(now); // Or a notice why not (RUN, both channels, no interleave, the last restore whole).
        return panel_ == Panel::Bode ? 0 : -221;
    }
    if (panel_ != Panel::Bode) return -221;
    auto &s = session();
    switch (token->row) {
    case Run:
        if (busy || bodeRunning()) return -221;
        startBodeSweep(now);
        if (!bodeRunning()) return -221;
        request.releaseCapture(); // The first capture change is on the next sweep service pass.
        return 0;
    case Stop:
        if (!bodeRunning()) return -221;
        restore(data_, s, now);
        ended(s, TextId::BodeStopped);
        showBode(true);
        return 0;
    case Setup:
        if (bodeRunning()) return -221;
        if (view_.bode().visible()) { s.setupFromResult = true; showBode(false); }
        return 0;
    case Plot: case Results:
        if (!s.measured) return -221;
        s.results = token->row == Results;
        showBode(true);
        return 0;
    case SaveCsv:
        if (bodeRunning() || !s.measured) return -221;
        saveBodeCsv(now);
        return s.saving ? 0 : -221;
    case Exit: finishBode(now, Tooltip::Done, tr(TextId::MsgBodeClosedScopeRestored)); return 0;
    default: return -224;
    }
}
} // namespace openosc
