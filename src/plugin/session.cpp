#if OPENOSC_PLUGINS
#include "openosc/plugin/session.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/instrument/data_access.hpp"
#include "openosc/plugin/block_job.hpp"
#include "openosc/plugin/catalog.hpp"
#include "openosc/plugin/inputs.hpp"
#include "openosc/plugin/package.hpp"
#include "openosc/plugin/runtime.hpp"
#include "openosc/storage/filesystem.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <new>

namespace openosc::plugin {
namespace {
static_assert(Session::Files == Catalog::Capacity && Session::Parameters == OSC_MAX_PARAMS && Session::Readouts == OSC_READOUTS &&
              Session::Width == OSC_CANVAS_WIDTH && Session::Height == OSC_CANVAS_HEIGHT);
constexpr const char *NoStorage = "Storage is not available";
// A record of a running capture stays for a few passes only. After one that went too soon the next is not
// tried at once, and one that was done leaves the main loop some time.
constexpr uint32_t RunRetryMs = 1000, RunGapMs = 200;

struct State {
    explicit State(BlockJob::Output &output) : job(output) {}
    Catalog catalog;
    PackageFile file;
    BlockJob job;
    Manifest manifest{};
    double params[OSC_MAX_PARAMS]{};
    char name[Catalog::NameBytes]{}; // The selected file ("": none).
    char error[144]{};
    const char *waiting = "";        // Why no result is being made ("": it is, or it is there).
    Filesystem *fs = nullptr;
    uint32_t wasmBytes = 0, crc = 0, revision = 0;
    bool browsing = false, checked = false; // checked: manifest describes a file read whole.
    bool intact = false; // The interpreter's buffer holds that file's module as read: load() rewrites it.
    bool again = false;  // The reading under way is that file's again, after a run.
    bool active = false;
    // The result is of the settings and of what was measured: a reading, or a record.
    bool settled = false, hasValue = false;
    double input = 0, value = 0;
    uint32_t record = 0;
    uint32_t pausedAt = 0, pause = 0; // A running capture's next job waits this long.
    uint64_t recordUs = 0; // Of the record of the job under way, else of `record`.

    Runtime &runtime() const { return Runtime::instance(); }
    bool block() const { return manifest.kind == OSC_KIND_BLOCK; }
    bool refuse(const char *reason);
    void wait(const char *reason);
    void forgetResult();
    void stop();
    void crash(const char *what, const char *reason);
    // The module's bytes are gone with its last run: they are read again while the plugins are on the screen.
    bool stale() const { return checked && !intact && !active; }
    void open();
    void lose(const char *reason);
    void adopt();
    void readFile();
    void evaluate(DataAccess &data);
    void scope(DataAccess &data, uint32_t now);
    void table();
    bool shows(const scope::FrameMetadata &m, uint32_t sequence) const { return m.sequence == sequence && m.timestampUs == recordUs; }
    void abandon(bool held, uint32_t now);
    void settle(uint32_t sequence, const char *reason);
};
static_assert(sizeof(State) <= 8192, "The plugins' share of AXI SRAM");
alignas(32) __attribute__((section(".plugin_arena"))) unsigned char stateStorage[sizeof(State)];
alignas(32) __attribute__((section(".plugin_arena"))) BlockJob::Output output;
bool built; // .bss: the arena is not cleared at reset.

State &state() { return *std::launder(reinterpret_cast<State *>(stateStorage)); }

bool State::refuse(const char *reason) {
    std::snprintf(error, sizeof error, "%s", reason);
    ++revision;
    return false;
}
void State::wait(const char *reason) {
    if (!std::strcmp(waiting, reason)) return;
    waiting = reason;
    ++revision;
}
void State::forgetResult() {
    job.clear();
    settled = hasValue = false;
    pause = 0;
    waiting = "";
    ++revision;
}
void State::stop() {
    runtime().reset();
    active = false;
    forgetResult();
}
// "Pressure stopped: ...". `reason` may be the interpreter's own text: taken before its reset().
void State::crash(const char *what, const char *reason) {
    std::snprintf(error, sizeof error, "%.23s %s: %.95s", manifest.name, what, reason);
    stop();
}
void State::lose(const char *reason) {
    checked = intact = false;
    refuse(reason);
}
// The selected file, for its first reading or (stale) for another one.
void State::open() {
    char path[Catalog::PathBytes];
    Catalog::path(name, path);
    again = checked;
    runtime().reset(); // The buffer is ours from here to load().
    if (!fs->mounted()) lose(NoStorage);
    else if (!file.open(path)) lose(file.error());
}
void State::adopt() {
    const auto &package = file.package();
    if (again) {
        // Another module never takes the place of the one on show: a question about that one may be open.
        if (package.crc != crc || package.wasmBytes != wasmBytes) { lose("The file has changed: select it again"); return; }
        intact = true; // The settings stay.
        ++revision;
        return;
    }
    manifest = package.manifest;
    wasmBytes = package.wasmBytes; crc = package.crc;
    for (unsigned i = 0; i < OSC_MAX_PARAMS; ++i) params[i] = manifest.params[i].initial;
    checked = intact = true;
    ++revision;
}
void State::readFile() {
    if (!fs->mounted()) { file.close(); lose(NoStorage); return; }
    const auto step = file.read(runtime().payload());
    if (step == PackageFile::Step::Done) adopt();
    else if (step == PackageFile::Step::Failed) lose(file.error());
}
void State::evaluate(DataAccess &data) {
    double x = 0;
    const char *reason = data.meterEnabled() ? meterInput(data.meter(), data.nowUs(), manifest.source, x) : "The DMM is off";
    if (reason) {
        if (hasValue) ++revision;
        settled = hasValue = false;
        wait(reason);
        return;
    }
    if (settled && x == input) return;
    double y = 0;
    if (!runtime().evaluate(x, params, y)) { crash("stopped", runtime().error()); return; }
    settled = true;
    input = x;
    const bool finite = std::isfinite(y);
    if (finite != hasValue || (finite && y != value)) ++revision;
    hasValue = finite;
    value = finite ? y : 0;
    wait(finite ? "" : "No result for this reading");
}
void State::abandon(bool held, uint32_t now) {
    const bool shown = job.pixels() != nullptr;
    job.abandon();
    if (shown != (job.pixels() != nullptr)) ++revision;
    if (held) return;
    pausedAt = now; pause = RunRetryMs;
    wait("Press HOLD: the records change too fast");
}
void State::settle(uint32_t sequence, const char *reason) {
    record = sequence;
    settled = true;
    wait(reason);
    ++revision;
}
// The record on show, a block a pass. The lease lasts for the copy alone: a running capture, a key or a
// change of settings never waits for the module, and a record that goes ends the job.
void State::scope(DataAccess &data, uint32_t now) {
    const bool held = data.scopeHeld();
    if (!data.scopeEnabled()) {
        abandon(true, now);
        wait("The oscilloscope is off");
        return;
    }
    if (!job.running() && !held && now - pausedAt < pause) return;
    scope::FrameLease lease;
    if (!data.acquireScope(lease, false)) {
        if (job.running()) abandon(held, now);
        else if (!job.pixels()) wait("Waiting for a Scope record");
        return;
    }
    const auto &m = lease.view().metadata();
    if (job.running() && !shows(m, job.input().sequence)) {
        abandon(held, now);
        if (!held) return;
    }
    if (!job.running()) {
        if (settled && shows(m, record)) return;
        recordUs = m.timestampUs;
        OscInput &input = job.prepare();
        if (const char *reason = scopeInput(m, manifest.source, input)) {
            job.clear(); // The picture was of this channel.
            settle(m.sequence, reason);
            return;
        }
        std::copy(std::begin(params), std::end(params), input.params);
        job.begin();
        settled = false;
    }
    if (!scopeSamples(lease.view(), manifest.source, job.offset(), job.samples(), BlockJob::samples(runtime()))) {
        abandon(held, now);
        return;
    }
    lease.release();
    switch (job.step(runtime())) {
    case BlockJob::Step::More: return;
    case BlockJob::Step::Failed: crash("stopped", job.error()); return;
    case BlockJob::Step::Done:
        settle(job.input().sequence, "");
        pausedAt = now; pause = RunGapMs;
        return;
    }
}
void State::table() {
    if (settled) return;
    if (!job.running()) {
        OscInput &input = job.prepare();
        input.sequence = ++record; // Each table is a job of its own.
        input.trigger = OSC_NO_TRIGGER;
        input.awg_min_points = generator::ArbitraryLimits::MinimumPoints;
        input.awg_max_points = std::min(generator::ArbitraryLimits::MaximumPoints, OSC_AWG_MAX_POINTS);
        std::copy(std::begin(params), std::end(params), input.params);
        job.begin();
    }
    const auto step = job.step(runtime());
    if (step == BlockJob::Step::Failed) crash("stopped", job.error());
    if (step != BlockJob::Step::Done) return;
    settled = true;
    ++revision;
}
} // namespace

Session &Session::instance() {
    static Session session;
    if (!built) session.init();
    return session;
}
void Session::init() {
    if (built) state().~State(); // An open file goes.
    new (stateStorage) State(output);
    built = true;
    state().runtime().reset();
}

void Session::browse(Filesystem &fs) {
    State &s = state();
    s.fs = &fs;
    s.browsing = true;
    s.file.close(); // One reading at a time. A stale file's comes after the list.
    if (fs.mounted()) s.catalog.begin();
    else { s.catalog.close(); s.refuse(NoStorage); }
    ++s.revision;
}
void Session::closeBrowser() {
    state().browsing = false;
    state().catalog.close();
    state().file.close(); // Nothing may call service() from here on.
}
bool Session::browsing() const { return state().browsing; }
unsigned Session::count() const { return state().catalog.count(); }
bool Session::truncated() const { return state().catalog.truncated(); }
const char *Session::filename(unsigned index) const { return state().catalog.name(index); }
void Session::select(unsigned index) {
    State &s = state();
    const char *name = filename(index);
    if (!*name) return;
    s.stop();
    s.file.close();
    s.checked = s.intact = false;
    s.error[0] = 0;
    std::memcpy(s.name, name, sizeof s.name); // A whole row of the list.
    s.open();
}
unsigned Session::selected() const {
    const State &s = state();
    const unsigned index = s.catalog.find(s.name);
    return index < s.catalog.count() ? index : Files;
}
bool Session::reading() const {
    const State &s = state();
    return s.catalog.reading() || s.file.reading() || (s.browsing && s.stale());
}

const Manifest *Session::manifest() const { return state().checked ? &state().manifest : nullptr; }
double Session::param(unsigned index) const { return index < OSC_MAX_PARAMS ? state().params[index] : 0; }
void Session::setParam(unsigned index, double value) {
    State &s = state();
    if (!s.checked || index >= s.manifest.paramCount || !std::isfinite(value)) return;
    const auto &param = s.manifest.params[index];
    value = std::clamp(value, param.low, param.high);
    if (value == s.params[index]) return;
    s.params[index] = value;
    // A number or a table of the old settings goes at once. A picture stays until the new one is drawn.
    if (s.manifest.kind == OSC_KIND_BLOCK && s.manifest.source != OSC_SOURCE_AWG) {
        s.abandon(true, 0);
        s.settled = false;
        s.pause = 0;
        ++s.revision;
    } else s.forgetResult();
}

bool Session::enable() {
    State &s = state();
    if (s.active) return true;
    if (s.file.reading() || s.stale()) return s.refuse("The file is still being read");
    if (!s.checked) return *s.error ? false : s.refuse("No plugin is selected"); // Why the file was let go stays.
    s.error[0] = 0;
    s.intact = false;
    if (!s.runtime().load(s.wasmBytes, s.block())) {
        s.crash("cannot run", s.runtime().error());
        return false;
    }
    s.forgetResult();
    s.active = true;
    return true;
}
void Session::disable() {
    State &s = state();
    s.file.close();
    s.stop();
    s.error[0] = 0;
}
bool Session::active() const { return state().active; }
void Session::service(DataAccess &data, uint32_t now) {
    State &s = state();
    if (s.file.reading()) s.readFile();
    else if (s.catalog.reading()) {
        s.catalog.service();
        if (s.catalog.reading()) return;
        if (*s.catalog.error()) s.refuse(s.catalog.error());
        ++s.revision;
    } else if (!s.active) {
        if (s.browsing && s.stale()) s.open();
    } else if (!s.block()) s.evaluate(data);
    else if (s.manifest.source == OSC_SOURCE_AWG) s.table();
    else s.scope(data, now);
}

const char *Session::error() const { return state().error; }
const char *Session::status() const { return *state().waiting ? state().waiting : state().job.result().status; }
uint32_t Session::revision() const { return state().revision; }
bool Session::hasValue() const { return state().hasValue; }
double Session::value() const { return state().value; }
const uint8_t *Session::pixels() const { return state().job.pixels(); }
uint32_t Session::record() const { return state().settled ? state().record : 0; }
unsigned Session::readouts() const { return state().job.result().readoutCount; }
const char *Session::readoutLabel(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].label : ""; }
const char *Session::readoutUnit(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].unit : ""; }
double Session::readout(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].value : 0; }
unsigned Session::readoutDecimals(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].decimals : 0; }
unsigned Session::awgCount() const { return state().job.codeCount(); }
const uint16_t *Session::awgCodes() const { return output.codes; }
} // namespace openosc::plugin
#endif
