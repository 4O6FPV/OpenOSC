#if OPENOSC_PLUGINS
#include "openosc/application/plugin_control.hpp"
#include "openosc/acquisition/timebases.hpp"
#include "openosc/application/controller.hpp"
#include "openosc/generator/capabilities.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/session.hpp"
#include "openosc/settings/instrument_state.hpp"
#include "openosc/ui/scope/trace_move.hpp"
#include "lvgl.h"
#include <cmath>
#include <new>
#include <type_traits>

// The operations of an extension on the Scope and the generator (docs/PLUGINS.md): a setting at a time, through
// the same drivers and limits as the keys and SCPI, for a user who allowed it on the instrument itself and as long
// as its picture stays on the screen. It never turns the output or a channel on, and a HOLD stays the user's.
namespace openosc {
namespace {
template <class T> void back(T &value, const T &set, const T &before) { if (value == set) value = before; }
// Frames of their own: applyScope() and the views run below their callers.
template <class Output> [[gnu::noinline]] uint32_t clockOf(const Output &output) { return output.snapshot().timerHz; }
// Another V/div of the trigger's channel: the trigger keeps its voltage, as with the keys (applyFollowing).
[[gnu::noinline]] bool keepVoltage(const DataAccess &data, const scope::TriggerFollow &follow, const scope::TriggerFollow::Place &place,
                                   ScopeRequest &next, scope::TriggerFollow::Proposal &proposal) {
    const unsigned source = unsigned(next.trigger.channel);
    const auto before = data.scopeChannelFor(data.scopeRequest(), source), after = data.scopeChannelFor(next, source);
    if (!before.calibrated || !after.calibrated || !(before.voltsPerCode > 0) || !(after.voltsPerCode > 0)) return false;
    proposal = follow.propose(place, next.frontend.position[source], next.frontend.range[source],
                              {before.zeroCode, before.voltsPerCode}, {after.zeroCode, after.voltsPerCode});
    next.trigger.level = proposal.level;
    if (next.trigger.twoLevels())
        next.trigger.level2 = scope::TriggerLevel::Bounds{}.nearest(scope::TriggerLevel::inFrame(next.trigger.level2, before, after));
    return true;
}
} // namespace

// Every setting an operation or Auto Setup can change.
ScopeRequest PluginControl::restored(ScopeRequest now, const ScopeRequest &set, const ScopeRequest &before) {
    back(now.timebaseNs, set.timebaseNs, before.timebaseNs);
    for (unsigned c = 0; c < 2; ++c) {
        back(now.frontend.range[c], set.frontend.range[c], before.frontend.range[c]);
        back(now.frontend.position[c], set.frontend.position[c], before.frontend.position[c]);
    }
    auto &t = now.trigger;
    back(t.channel, set.trigger.channel, before.trigger.channel);
    back(t.edge, set.trigger.edge, before.trigger.edge);
    back(t.mode, set.trigger.mode, before.trigger.mode);
    back(t.type, set.trigger.type, before.trigger.type);
    back(t.level, set.trigger.level, before.trigger.level);
    back(t.level2, set.trigger.level2, before.trigger.level2);
    back(t.holdoffUs, set.trigger.holdoffUs, before.trigger.holdoffUs);
    now.followChannels(); // The trigger's own channel may be off by now.
    return now;
}
generator::Settings PluginControl::restored(generator::Settings now, const generator::Settings &set, const generator::Settings &before) {
    if (generator::Frequency::millihertz(now.frequencyHz) == generator::Frequency::millihertz(set.frequencyHz))
        now.frequencyHz = before.frequencyHz;
    back(now.arbitrarySamplesPerSecond, set.arbitrarySamplesPerSecond, before.arbitrarySamplesPerSecond);
    back(now.program.mode, set.program.mode, before.program.mode);
    return now;
}

uint32_t PluginControl::prepare(const OscControl &control, ScopeRequest &request) {
    const double value = control.value;
    switch (control.op) {
    case OSC_CONTROL_TIMEBASE:
        if (!(value >= 10 && value <= 2e10)) return OSC_RESULT_INVALID;
        request.timebaseNs = scope::Timebases::nearest(value); // As TIMebase:SCALe.
        return 0;
    case OSC_CONTROL_RANGE: {
        const unsigned c = control.channel - 1;
        if (c > 1) return OSC_RESULT_INVALID;
        if (!request.frontend.enabled[c]) return OSC_RESULT_DENIED;
        // At the probe tip, as the screen and CHANnel:SCALe have it: a range of the input behind it.
        const double input = value * request.probeDenominator[c] / request.probeNumerator[c], rounded = std::round(input);
        if (!(input >= 1 && input <= 1e5) || std::abs(input - rounded) > 1e-6 ||
            !scope::VoltageRanges::index(uint32_t(rounded), request.frontend.range[c])) return OSC_RESULT_INVALID;
        return 0;
    }
    case OSC_CONTROL_TRIGGER: // The module's own codes, 0..255 around 128. The comparator's are signed.
        if (!(value >= 0 && value <= 255)) return OSC_RESULT_INVALID;
        request.trigger.setComparatorLevel(int16_t(std::lround(value) - 128));
        return 0;
    case OSC_CONTROL_SINGLE:
        request.trigger.mode = scope::TriggerMode::Single;
        return 0;
    default: return OSC_RESULT_UNSUPPORTED;
    }
}
bool PluginControl::tune(double hertz, unsigned points, uint32_t timerHz, generator::Settings &settings) {
    using generator::Tuning;
    if (settings.program.sweeping()) settings.continuous();
    const double milli = settings.arbitrary() ? std::round(hertz * points) * 1000 : std::round(hertz * 1000);
    if (!(milli >= double(Tuning::minimum(settings)) && milli <= double(Tuning::maximum(settings, timerHz)))) return false;
    Tuning::set(settings, uint64_t(milli));
    return generator::Capabilities::accepts(settings, timerHz);
}

// Every pass, whatever else is busy: an operation goes on, or what was changed goes back.
void ApplicationController::servicePluginControl(uint32_t now, bool available) {
    static_assert(std::is_trivially_destructible_v<PluginControl>, "lv_free() alone ends it");
    const auto &session = plugin::Session::instance();
    auto *extension = session.extension();
    const bool allowed = available && extension && session.armed() && pluginPicture();
    const auto *request = extension ? extension->control() : nullptr;
    const auto answer = [&](uint32_t result) {
        if (request) extension->complete(result);
        request = nullptr;
        if (pluginControl_) pluginControl_->op = 0;
    };
    if (!allowed) answer(OSC_RESULT_DENIED);
    if (!pluginControl_) {
        if (!request) return;
        // A capture chosen for the plugin before this one is still on its way back.
        void *memory = pluginCapture_ ? nullptr : lv_malloc(sizeof(PluginControl));
        if (!memory) { answer(OSC_RESULT_BUSY); return; }
        pluginControl_ = new (memory) PluginControl;
        pluginControl_->nextAt = now;
    }
    auto &c = *pluginControl_;
    if (!allowed) {
        c.release(now);
        c.revoked = false; // Allowing it is the user's new word.
        if (c.setup && autoBusy() && !cancelAuto(now)) return; // Its record is in use: in the next pass.
    }
    // The settings in force are a calibration's, a sweep's or Auto Setup's: neither read nor changed.
    if (autoBusy() || data_.zeroBusy() || bodeOwns() || data_.interleaveMeasurement().active()) {
        if (!c.setup) answer(OSC_RESULT_BUSY);
        return;
    }
    if (c.setup) {
        c.setup = false;
        const auto &active = data_.scopeRequest();
        const bool found = !autoCancelled_ && active.same(autoSetup_.request());
        if (found) c.scope.set = active;
        else if (autoCancelled_ && allowed) { c.revoked = true; c.release(now); }
        answer(found ? OSC_RESULT_OK : autoCancelled_ ? OSC_RESULT_STALE : OSC_RESULT_UNSUPPORTED);
    }
    const bool scopeEdited = c.scope.follow(data_.scopeRequest()), outputEdited = c.output.follow(data_.generator().settings());
    // Whoever applied a setting stored the plugin's others with it.
    if (c.scope.held) InstrumentState::capture(c.scope.before, prefs_);
    if (c.output.held) InstrumentState::capture(c.output.before, prefs_);
    if (scopeEdited || outputEdited) {
        changed(now);
        c.release(now);
        if (allowed) {
            c.revoked = true;
            answer(OSC_RESULT_STALE);
            view_.notify(Tooltip::Advisory, "Settings changed: plugin control is off", now);
        }
    }
    if (c.restoring) {
        if (!c.due(now)) return;
        if (!restorePluginControl(now)) { c.nextAt = now + PluginControl::RetryMs; return; }
        c.restoring = false;
        if (c.op == OSC_CONTROL_RESTORE) answer(OSC_RESULT_OK);
    }
    if (!allowed) {
        lv_free(pluginControl_);
        pluginControl_ = nullptr;
        return;
    }
    if (!request) return;
    if (c.revoked) { answer(OSC_RESULT_DENIED); return; }
    if (!c.op) { c.op = request->op; c.since = now; c.tuned = false; }
    if (!c.due(now)) return;
    uint32_t result = runPluginControl(*request, now);
    if (!result && !c.restoring && !c.setup && now - c.since >= PluginControl::WaitMs) result = OSC_RESULT_BUSY;
    if (result) answer(result);
}
// A shutdown: the settings saved next are the user's, whether or not the capture takes them back now. If the
// shutdown is given up, servicePluginControl() goes on with the rest.
void ApplicationController::stopPluginControl(uint32_t now) {
    if (pluginControl_) servicePluginControl(now, false);
}

// One step of the operation. 0: not done yet.
uint32_t ApplicationController::runPluginControl(const OscControl &control, uint32_t now) {
    auto &c = *pluginControl_;
    if (control.op == OSC_CONTROL_RESTORE) { c.release(now); return 0; }
    if (control.op == OSC_CONTROL_FREQUENCY) return tunePluginOutput(control.value, now);
    if (!data_.scopeEnabled()) return OSC_RESULT_DENIED;
    const bool finished = data_.scopeSingleDone(); // Held by itself: a change is for the next record, SINGLE takes it.
    if (data_.scopeHeld() && !finished) return OSC_RESULT_BUSY;
    if (data_.scopeRecording()) return 0;
    const auto &active = data_.scopeRequest();
    if (!c.scope.held) c.scope.before = active;
    if (control.op == OSC_CONTROL_AUTO) {
        if (!plugin::Session::instance().extension()->has(OSC_PORT_RANGE)) return OSC_RESULT_DENIED; // It sets V/div too.
        if (finished) return OSC_RESULT_BUSY; // Its failure would put the record back in HOLD, as if the user's.
        c.scope.set = active;
        startAuto(now);
        if (!autoBusy()) return OSC_RESULT_BUSY; // It said why.
        c.scope.held = c.setup = true;
        c.follow.forget();
        return 0;
    }
    auto next = active;
    if (const uint32_t refused = PluginControl::prepare(control, next)) return refused;
    const auto wanted = next.timebaseNs;
    plot::XyMode::constrain(view_.waveform().options(), next);
    if (next.timebaseNs != wanted) return OSC_RESULT_UNSUPPORTED;
    scope::TriggerFollow::Proposal proposal;
    const bool following = control.op == OSC_CONTROL_RANGE && unsigned(next.trigger.channel) == control.channel - 1 &&
                           keepVoltage(data_, c.follow, triggerPlace(active), next, proposal);
    const bool applied = control.op == OSC_CONTROL_SINGLE ? data_.resumeScope(next)
        : finished ? data_.stageScope(next) : data_.configureScope(next);
    c.nextAt = now + (applied ? PluginControl::GapMs : PluginControl::RetryMs);
    if (!applied) return 0;
    if (following) c.follow.commit(proposal);
    else if (control.op == OSC_CONTROL_TRIGGER) c.follow.forget();
    c.scope.taken(data_.scopeRequest());
    dataRefresh_ = true;
    return OSC_RESULT_OK;
}
// Only an output the user has turned on. The ZT706S module answers for the frequency it plays.
uint32_t ApplicationController::tunePluginOutput(double hertz, uint32_t now) {
    auto &c = *pluginControl_;
    auto &output = data_.generator();
    if (!output.enabled()) return OSC_RESULT_DENIED;
    if (!c.tuned) {
        auto table = output.snapshot();
        if (!PluginControl::tune(hertz, table.arbitraryPoints, table.timerHz, table.requested)) return OSC_RESULT_INVALID;
        if (!c.output.held) c.output.before = output.settings();
        if (!output.configure(table.requested)) { c.nextAt = now + PluginControl::RetryMs; return 0; }
        c.output.taken(output.settings());
        c.tuned = dataRefresh_ = true;
    }
    return output.onConfirmed() ? OSC_RESULT_OK : 0;
}
// The user's settings back in force. False: something is in the way, again later.
bool ApplicationController::restorePluginControl(uint32_t now) {
    auto &c = *pluginControl_;
    if (auto &loan = c.output; loan.held) {
        auto &output = data_.generator();
        // The user's new shape or clock may not play the old frequency: then the one that plays is kept.
        if (!generator::Capabilities::accepts(loan.before, clockOf(output))) loan.before = output.settings();
        if (!output.configure(loan.before)) return false;
        InstrumentState::capture(loan.before, prefs_);
        loan.returned();
        dataRefresh_ = true;
    }
    if (auto &loan = c.scope; loan.held) {
        // The record of the plugin's Single gives way to the user's running capture. A HOLD stays.
        const bool run = data_.scopeSingleDone() && loan.before.trigger.mode != scope::TriggerMode::Single;
        const auto mode = run ? ScopeApply::Resume : ScopeApply::StageIfHeld;
        // The very settings from before have their own level. Mixed with the user's new ones it keeps its voltage.
        if (!(loan.edited ? applyFollowing(loan.before, now, mode) : applyScope(loan.before, now, mode))) return false;
        loan.returned();
        c.follow.forget();
    }
    return true;
}
} // namespace openosc
#endif
