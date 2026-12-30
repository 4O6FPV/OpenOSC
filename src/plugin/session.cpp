#if OPENOSC_PLUGINS
#include "openosc/plugin/session.hpp"
#include "openosc/generator/waveform.hpp"
#include "openosc/instrument/data_access.hpp"
#include "openosc/plugin/block_job.hpp"
#include "openosc/plugin/catalog.hpp"
#include "openosc/plugin/inputs.hpp"
#include "openosc/plugin/package.hpp"
#include "openosc/plugin/profile.hpp"
#include "openosc/plugin/runtime.hpp"
#include "openosc/plugin/startup.hpp"
#ifdef OPENOSC_GD32H737
#include "runtime/workspace.hpp"
#include "openosc/display/display.hpp"
#endif
#include "openosc/storage/filesystem.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <new>
#include <utility>

namespace openosc::plugin {
namespace {
static_assert(Session::Files == Catalog::Capacity && Session::Parameters == OSC_BLOCK_PARAMS && Session::Readouts == OSC_READOUTS &&
              Session::Width == OSC_CANVAS_WIDTH && Session::Height == OSC_CANVAS_HEIGHT);
constexpr const char *NoStorage = "Storage is not available";
// A record of a running capture stays for a few passes only. After one that went too soon the next is not
// tried at once, and one that was done leaves the main loop some time.
constexpr uint32_t RunRetryMs = 1000, RunGapMs = 200;
constexpr uint32_t TickMs = 250; // Between the end of a job and an idle call, and between two of them.
constexpr const char *NoRecord = "Waiting for a Scope record";

#ifdef OPENOSC_GD32H737
struct Workspace {
    InterpreterStorage runtime;
    BlockJob::Output output;
};
static_assert(sizeof(Workspace) <= Display::Width * Display::Height * sizeof(uint16_t));
#else
alignas(32) __attribute__((section(".plugin_arena"))) BlockJob::Output output;
#endif
struct State final : scope::BackgroundReader {
    scope::FrameLease captured;
    void revoke() override {
        if (captured.valid()) abandon(true, 0);
    }
    Catalog catalog;
    Startup startup;
    bool starting = false;
    PackageFile file;
#ifdef OPENOSC_GD32H737
    BlockJob job;
#else
    BlockJob job{output};
#endif
    Extension *extension = nullptr;
    Profile::Store saved{};
    Manifest manifest{};
    double params[OSC_BLOCK_PARAMS]{};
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
    float recordScale[2] = {}; // Its channels' (perCode): a clamp's sensitivity may change in HOLD.
    // ABI 0.2, off but for the source until the application sets it on a running module.
    uint8_t source = 0;      // OSC_SOURCE_*: the manifest's, or the Scope channel chosen.
    bool armed = false, keyed = false, referenced = false;
    bool rerun = false;      // One of them changed during the job: its record comes again.
    bool ticked = false;     // The result is of a tick.
    uint32_t actions = 0;    // OSC_ACTION_* of the last job done, until they are taken.
    uint32_t recordMs = 0, endedAt = 0; // The last record given to the module; the end of its last job.

    Runtime &runtime() const { return Runtime::instance(); }
    bool block() const { return manifest.kind != OSC_KIND_SCALAR; }
    bool has(unsigned features) const { return active && (manifest.scope() || extension) && (manifest.features & features); }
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
    void serviceExtension(DataAccess &data, uint32_t now);
    void scope(DataAccess &data, uint32_t now);
    void tick(bool held, uint32_t now);
    void table(uint32_t now);
    OscInput &prepare() { return job.prepare(manifest.abiMinor, manifest.features); }
    void begin(OscInput &input, uint32_t flags, uint32_t now);
    void restart();
    void refresh();
    void dropReference();
    static float perCode(const scope::ChannelMetadata &c) { return float(c.voltsPerCode * c.probeNumerator / c.probeDenominator); }
    bool shows(const scope::FrameMetadata &m, uint32_t sequence) const {
        return (!extension || extension->same(m)) && m.sequence == sequence && m.timestampUs == recordUs && perCode(m.channels[0]) == recordScale[0] && perCode(m.channels[1]) == recordScale[1];
    }
    void abandon(bool held, uint32_t now);
    void settle(uint32_t sequence, const char *reason);
    void ended(bool idle, uint32_t now);
};
static_assert(sizeof(State) <= 8192, "The plugins' share of AXI SRAM");
alignas(32) __attribute__((section(".plugin_arena"))) unsigned char stateStorage[sizeof(State)];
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
    captured.release();
    if (extension) extension->cancelRecord();
    job.clear();
    settled = hasValue = ticked = false;
    actions = 0;
    pause = 0;
    waiting = "";
    ++revision;
}
void State::stop() {
    runtime().reset();
    extension = nullptr;
    active = armed = keyed = false;
    recordMs = 0;
    dropReference();
    forgetResult();
}
void State::dropReference() {
    referenced = false;
    std::memset(job.context().ref_low, 0, sizeof job.context().ref_low);
    std::memset(job.context().ref_high, 0, sizeof job.context().ref_high);
}
// What the job under way works with has changed: from the start of its record. The picture stays until the new one is drawn.
void State::restart() {
    abandon(true, 0);
    if (extension) extension->cancelRecord();
    settled = false;
    pause = 0;
    ++revision;
}
// As restart(), but a job under way is of use: it ends first.
void State::refresh() {
    if (job.running()) rerun = true;
    else { settled = false; pause = 0; }
    ++revision;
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
    if (starting && !startup.matches(name, package.crc, package.wasmBytes)) {
        lose("Startup plugin changed: enable it again");
        return;
    }
    if (again) {
        // Another module never takes the place of the one on show: a question about that one may be open.
        if (package.crc != crc || package.wasmBytes != wasmBytes) { lose("The file has changed: select it again"); return; }
        intact = true; // The settings stay.
        ++revision;
        return;
    }
    manifest = package.manifest;
    wasmBytes = package.wasmBytes; crc = package.crc;
    source = manifest.source;
    for (unsigned i = 0; i < OSC_BLOCK_PARAMS; ++i) params[i] = manifest.params[i].initial;
    saved.size = 0;
    if (manifest.abiMinor >= 2)
        Profile(crc).restore(manifest, params, source, manifest.has(OSC_PORT_STORE) ? &saved : nullptr);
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
    captured.release();
    const bool shown = job.picture();
    job.abandon();
    if (shown != job.picture()) ++revision;
    if (held || job.streaming()) return;
    pausedAt = now; pause = RunRetryMs;
    wait("Press HOLD: the records change too fast");
}
void State::settle(uint32_t sequence, const char *reason) {
    record = sequence;
    settled = true;
    wait(reason);
    ++revision;
}
// What all steps of a job share beside its input: the settings and, for ABI 0.2, the context.
void State::begin(OscInput &input, uint32_t flags, uint32_t now) {
    OscContext &context = job.context();
    std::copy_n(params, OSC_MAX_PARAMS, input.params);
    std::copy(std::begin(params), std::end(params), context.params);
    context.now_ms = now;
    context.record_ms = recordMs;
    context.flags |= flags | (armed ? unsigned(OSC_CONTEXT_ARMED) : 0U) | (keyed ? unsigned(OSC_CONTEXT_KEY) : 0U) |
                     (referenced ? unsigned(OSC_CONTEXT_REFERENCE) : 0U);
    rerun = false;
    job.begin();
}
// A job is done. Its actions count if the user let them through at its start and does so still.
void State::ended(bool idle, uint32_t now) {
    ticked = idle;
    endedAt = now;
    actions = armed && (job.context().flags & OSC_CONTEXT_ARMED) ? job.actions() : 0;
}
// No new record: a module that asked for it gets a call of its own, for the time that passes.
void State::tick(bool held, uint32_t now) {
    if (extension || !has(OSC_FEATURE_TICKS) || now - endedAt < TickMs) return;
    OscInput &input = prepare();
    input.flags = OSC_INPUT_TICK;
    input.channel = source;
    input.trigger = OSC_NO_TRIGGER;
    begin(input, held ? OSC_CONTEXT_HELD : 0, now);
    keyed = false;
    if (job.step(runtime()) != BlockJob::Step::Done) { crash("stopped", job.error()); return; }
    ended(true, now);
    if (job.changed()) ++revision;
    if (waiting == NoRecord && *job.result().status) wait(""); // It knows more.
}
// A key or a measurement may arrive while a long record is being read. Never overwrite an
// unfinished job. The next event gets the latest reading, including its sequence and any gap.
void State::serviceExtension(DataAccess &data, uint32_t now) {
    if (actions || extension->control()) return;
    if (!job.running() && extension->next(data, now)) {
        OscInput &input = prepare();
        input.flags = OSC_INPUT_TICK;
        input.channel = source;
        input.trigger = OSC_NO_TRIGGER;
        begin(input, data.scopeHeld() ? OSC_CONTEXT_HELD : 0, now);
        if (job.step(runtime()) != BlockJob::Step::Done) { crash("stopped", job.error()); return; }
        ended(true, now);
        wait("");
        ++revision;
    } else if (manifest.scope() && data.scopeEnabled()) scope(data, now);
    else if (job.running()) abandon(true, now);
}
// Ordinary jobs release each copy immediately. Only a foreground stream retains a revocable
// lease across steps. DataAccess reclaims it synchronously before a capture or clock change.
void State::scope(DataAccess &data, uint32_t now) {
    const bool held = data.scopeHeld();
    if (!data.scopeEnabled()) {
        abandon(true, now);
        wait("The oscilloscope is off");
        return;
    }
    if (!job.running() && (actions || (!held && now - pausedAt < pause))) return; // The application acts on the last one first.
    auto &lease = captured;
    if (!lease.valid() && !data.acquireScope(lease, false)) {
        if (job.running()) { abandon(held, now); return; }
        if (!job.picture() && !(has(OSC_FEATURE_TICKS) && *job.result().status)) wait(NoRecord);
        tick(held, now);
        return;
    }
    const auto &m = lease.view().metadata();
    if (job.running() && !shows(m, job.input().sequence)) {
        // A held replacement can start in this same pass. Keep its lease until the copy.
        if (!held) { abandon(false, now); return; }
        job.abandon();
    }
    if (!job.running()) {
        if (settled && shows(m, record)) {
            lease.release();
            tick(held, now);
            return;
        }
        recordUs = m.timestampUs;
        for (unsigned c = 0; c < 2; ++c) recordScale[c] = perCode(m.channels[c]);
        OscInput &input = prepare();
        if (extension) extension->beginRecord(m);
        if (const char *reason = scopeInput(m, source, input)) {
            job.clear(); // The picture was of this channel.
            settle(m.sequence, reason);
            lease.release();
            return;
        }
        recordMs = uint32_t(recordUs / 1000); // DataAccess counts from the same start as `now`.
        if (has(OSC_FEATURE_DUAL)) {
            otherInput(m, source, job.context());
            if (extension && (job.context().flags & OSC_CONTEXT_OTHER) &&
                m.channels[otherChannel(source) - 1].probeKind == scope::ProbeKind::Current)
                job.context().flags |= OSC_CONTEXT_OTHER_AMPERES;
        }
        begin(input, held ? OSC_CONTEXT_HELD : 0, now);
        settled = false;
    }
    const auto copy = [&](uint8_t channel, uint8_t *codes) { return scopeSamples(lease.view(), channel, job.offset(), job.samples(), codes); };
    uint8_t previous = 0;
    if ((extension && extension->has(OSC_PORT_EDGES) && job.offset() &&
         !scopeSamples(lease.view(), source, job.offset() - 1, 1, &previous)) ||
        !copy(source, BlockJob::samples(runtime())) ||
        (job.context().flags & OSC_CONTEXT_OTHER && !copy(otherChannel(source), BlockJob::others(runtime())))) {
        abandon(held, now);
        return;
    }
    job.previous(previous);
    if (!job.streaming()) lease.release();
    if (!job.input().step) keyed = false; // This call has it.
    switch (job.step(runtime())) {
    case BlockJob::Step::More: return;
    case BlockJob::Step::Failed: crash("stopped", job.error()); return;
    case BlockJob::Step::Done:
        lease.release();
        settle(job.input().sequence, "");
        ended(false, now);
        pausedAt = now; pause = job.streaming() ? 0U : RunGapMs;
        if (rerun) refresh();
        return;
    }
}
void State::table(uint32_t now) {
    if (settled) return;
    if (!job.running()) {
        OscInput &input = prepare();
        input.sequence = ++record; // Each table is a job of its own.
        input.trigger = OSC_NO_TRIGGER;
        if (manifest.face()) input.flags = OSC_INPUT_FACE;
        else {
            input.awg_min_points = generator::ArbitraryLimits::MinimumPoints;
            input.awg_max_points = std::min(generator::ArbitraryLimits::MaximumPoints, OSC_AWG_MAX_POINTS);
        }
        begin(input, 0, now);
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
    new (stateStorage) State;
    built = true;
    state().runtime().reset();
}
bool Session::boot(Filesystem &fs, bool skip) {
    State &s = state();
    s.fs = &fs;
    if (!fs.mounted()) return false;
    s.startup.load();
    if (!*s.startup.name() || skip || fs.readOnly()) return false;
    s.starting = true;
    s.catalog.begin();
    return true;
}
bool Session::starting() const { return state().starting; }
const char *Session::startupName() const { return state().startup.name(); }
bool Session::startsSelected() const {
    const State &s = state();
    return s.checked && s.startup.matches(s.name, s.crc, s.wasmBytes);
}
bool Session::setStartup(bool enabled) {
    State &s = state();
    if (!s.fs || !s.fs->mounted() || s.fs->readOnly() || reading() || s.armed) return false;
    if (enabled && !s.active) return false;
    ++s.revision;
    return enabled ? s.startup.save(s.name, s.crc, s.wasmBytes) : s.startup.clear();
}
#ifdef OPENOSC_GD32H737
void Session::attach(uint16_t *frame) {
    auto *workspace = new (frame) Workspace;
    interpreter = &workspace->runtime;
    state().job.bind(&workspace->output);
}
bool Session::release() {
    auto &s = state();
    if (s.active || s.browsing || s.starting || s.file.reading()) return false;
    s.runtime().reset();
    s.job.bind(nullptr);
    interpreter = nullptr;
    s.intact = false; // The payload belonged to the display. Re-read and check it before the next enable.
    return true;
}
#endif

void Session::browse(Filesystem &fs) {
    State &s = state();
    s.starting = false; // Opening the browser takes precedence over an unfinished startup.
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
double Session::param(unsigned index) const { return index < OSC_BLOCK_PARAMS ? state().params[index] : 0; }
void Session::setParam(unsigned index, double value) {
    State &s = state();
    if (!s.checked || index >= s.manifest.paramCount || !std::isfinite(value)) return;
    const auto &param = s.manifest.params[index];
    value = std::clamp(value, param.low, param.high);
    if (value == s.params[index]) return;
    s.params[index] = value;
    // A number or a table of the old settings goes at once. A picture stays until the new one is drawn.
    if (s.extension) { s.extension->settings(); s.forgetResult(); }
    else if (s.manifest.scope()) s.restart();
    else s.forgetResult();
}

bool Session::saveProfile() {
    State &s = state();
    if (!s.checked || s.manifest.abiMinor < 2 || !s.fs || !s.fs->mounted() || s.fs->readOnly() || s.armed || reading()) return false;
    const bool store = s.manifest.has(OSC_PORT_STORE);
    if (store && s.extension) {
        s.saved.size = s.extension->storeSize();
        std::memcpy(s.saved.bytes, s.extension->store(), s.saved.size);
    }
    if (store) std::memset(s.saved.bytes + s.saved.size, 0, sizeof s.saved.bytes - s.saved.size);
    return Profile(s.crc).save(s.params, s.source, store ? &s.saved : nullptr);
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
    if (s.manifest.extension()) {
        s.extension = &s.job.install(s.manifest.ports, s.manifest.abiMinor);
        s.extension->storeSize() = s.saved.size;
        std::memcpy(s.extension->store(), s.saved.bytes, s.saved.size);
    }
    s.active = true;
    return true;
}
void Session::disable() {
    State &s = state();
    if (s.starting) { s.starting = false; s.catalog.close(); }
    s.file.close();
    s.stop();
    s.error[0] = 0;
}
bool Session::active() const { return state().active; }
void Session::service(DataAccess &data, uint32_t now) {
    State &s = state();
    if (s.file.reading()) {
        s.readFile();
        if (s.starting && !s.file.reading()) {
            s.starting = false;
            if (s.checked) enable();
        }
    }
    else if (s.catalog.reading()) {
        s.catalog.service();
        if (s.catalog.reading()) return;
        if (*s.catalog.error()) { s.starting = false; s.refuse(s.catalog.error()); }
        else if (s.starting) {
            // Only use a listed name. Never turn the contents of a settings file into a path.
            const unsigned index = s.catalog.find(s.startup.name());
            if (index < s.catalog.count()) select(index);
            else s.refuse("Startup plugin not found");
            if (!s.file.reading()) s.starting = false;
        }
        ++s.revision;
    } else if (!s.active) {
        if (s.browsing && s.stale()) s.open();
    } else if (s.manifest.stream() && !s.job.streaming()) return;
    else if (s.extension) s.serviceExtension(data, now);
    else if (!s.block()) s.evaluate(data);
    else if (s.manifest.scope()) s.scope(data, now);
    else s.table(now);
}
bool Session::working() const { return state().job.running() && !state().catalog.reading(); }

const char *Session::error() const { return state().error; }
const char *Session::status() const { return *state().waiting ? state().waiting : state().job.result().status; }
void Session::meterPacket(DataAccess &data, uint32_t now) {
    if (!built) return;
    auto &s = state();
    if (s.extension && s.extension->observing() && s.extension->observe(data, now, true)) ++s.revision;
}
uint32_t Session::revision() const { return state().revision; }
bool Session::hasValue() const { return state().hasValue; }
double Session::value() const { return state().value; }
const uint8_t *Session::pixels() const { return state().job.pixels(); }
void Session::stream(DataAccess &data, uint8_t *history) {
    State &s = state();
    if (history && (!s.active || !s.manifest.stream())) return;
    if (!history && !s.job.streaming()) return;
    data.attachStream(history ? &s : nullptr);
    s.forgetResult();
    s.job.stream(history);
}
StreamFrame Session::frame() const { return state().job.frame(); }
uint32_t Session::record() const { return state().settled ? state().record : 0; }
unsigned Session::readouts() const { return state().job.result().readoutCount; }
const char *Session::readoutLabel(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].label : ""; }
const char *Session::readoutUnit(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].unit : ""; }
double Session::readout(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].value : 0; }
unsigned Session::readoutDecimals(unsigned index) const { return index < readouts() ? state().job.result().readouts[index].decimals : 0; }
unsigned Session::awgCount() const { return state().job.codeCount(); }
const uint16_t *Session::awgCodes() const { return state().job.codes(); }
uint32_t Session::awgRate() const { return state().job.codeRate(); }

void Session::arm(bool enabled) {
    State &s = state();
    if (enabled == s.armed || (enabled && !(s.extension && s.manifest.controls()) && !s.has(OSC_FEATURE_HOLD | OSC_FEATURE_LOG | OSC_FEATURE_SAVE))) return;
    s.armed = enabled;
    if (s.extension) {
        s.extension->revoke(); // Never carry queued commands or key presses across an authorization change.
        s.restart();
    }
    s.actions = 0;
    if (!s.extension) s.refresh();
}
bool Session::armed() const { return state().armed; }
uint32_t Session::takeActions() { return std::exchange(state().actions, 0); }
bool Session::tick() const { return state().ticked; }
Extension *Session::extension() const { return state().extension; }
void Session::cursors(uint32_t a, uint32_t b) {
    State &s = state();
    if (s.extension && s.extension->cursors(a, b)) s.forgetResult();
}
void Session::key(uint32_t code) {
    State &s = state();
    if (s.extension) { s.extension->key(code); return; }
    if (!s.has(OSC_FEATURE_KEY)) return;
    s.keyed = true;
    s.refresh();
}
void Session::reference(const uint8_t *low, const uint8_t *high) {
    State &s = state();
    if (!s.has(OSC_FEATURE_REFERENCE)) return;
    OscContext &context = s.job.context();
    const bool given = low && high;
    if (given == s.referenced && (!given || (!std::memcmp(context.ref_low, low, Width) && !std::memcmp(context.ref_high, high, Width)))) return;
    if (given) {
        std::memcpy(context.ref_low, low, Width);
        std::memcpy(context.ref_high, high, Width);
        s.referenced = true;
    } else s.dropReference();
    s.restart();
}
uint8_t Session::channel() const { return state().checked ? state().source : 0; }
void Session::channel(uint8_t source) {
    State &s = state();
    if (!s.checked || !s.manifest.scope() || s.manifest.abiMinor < 2 || source == s.source ||
        (source != OSC_SOURCE_SCOPE_CH1 && source != OSC_SOURCE_SCOPE_CH2)) return;
    s.source = source;
    if (s.extension) s.extension->settings();
    s.dropReference(); // Of the other channel's codes.
    s.forgetResult();
}
} // namespace openosc::plugin
#endif
