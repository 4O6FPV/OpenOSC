#include "openosc/decode/job.hpp"
#include "openosc/decode/plugin_source.hpp"
#include <cmath>

namespace openosc::decoding {
void DecodeJob::configure(const Settings &settings) {
    if (settings == settings_) return;
    const bool same = settings.enabled && settings_.enabled && settings.hash() == settings_.hash();
    const bool start = settings.enabled && !settings_.enabled;
    settings_ = settings;
    if (!same && settings.protocol == Protocol::Plugin) {
        clearDcf77Roll();
        new (&scratch_.plugin) PluginWait{};
    }
    if (start) { invalidate(); return; } // A new start: no result of before.
    if (same) return;                    // The view only: the result stands, a running record goes on.
    revoke();
    clearDcf77Roll();
    if (!settings.enabled) results_.revoke(); // Off: an export lets go (its set may be rewritten next).
    results_.clear(); // Other parameters: a held set stays whole (its own settings hash) until released.
}
void DecodeJob::invalidate() {
    ++generation_;
    revoke();
    clearDcf77Roll();
    results_.revoke(); // A new source: no export of a record of before goes on.
    results_.clear();
}
void DecodeJob::keepForDisplay(bool keep) {
    keep_ = keep;
    if (!keep) decoded_.release();
}
bool DecodeJob::handOver(scope::FrameLease &out) {
    if (!decoded_.valid()) return false;
    out = std::move(decoded_);
    return true;
}
const ResultSet *DecodeJob::shows(const scope::FrameMetadata &metadata) const {
    const auto *shown = results_.published();
    return settings_.enabled && shown && shown->key() == keyOf(metadata) && shown->settingsHash() == settings_.hash() ? shown : nullptr;
}
RecordKey DecodeJob::keyOf(const scope::FrameMetadata &metadata) const { return RecordKey::of(metadata, generation_); }
bool DecodeJob::wants(const scope::FrameMetadata &metadata) const {
    if (!settings_.enabled || task_ != Task::Decode) return false; // A baud search runs: no record taken.
    if (lease_.valid()) { const auto key = keyOf(metadata); return key != running_ && key != skippedKey_; } // Skipped, once.
    if (!results_.buildingFree()) return false; // The set to write is held by an export: wait for it.
    if (fromPlugin() && (scratch_.plugin.idle || scratch_.plugin.again)) return !scratch_.plugin.idle;
    const auto *shown = results_.published();
    return !shown || shown->key() != keyOf(metadata) || shown->settingsHash() != settings_.hash();
}
// The record's sources against the settings (plan §5.3): each line's channel in the record, its
// threshold in codes (or the difference's scale), the protocol's timing at this Fs. Anything else is a
// status published at once, never a guess. Manual hysteresis: the streams begin now. Auto: each line's
// swing is measured first (measuring_, bounded slices of step()), then beginStreams().
DecodeStatus DecodeJob::sourceStatus(const scope::FrameMetadata &m) const {
    const unsigned sources = settings_.sources();
    if (!sources) return DecodeStatus::Unsupported;
    for (unsigned c = 0; c < 2; ++c)
        if ((sources >> c & 1) && (!m.channels[c].enabled || (m.layout == scope::Layout::InterleavedCh1 && c)))
            return DecodeStatus::ChannelOff;
    // A difference is read point by point from one word of both channels (FrameView::pairs).
    if (settings_.difference() && m.layout != scope::Layout::Linear && m.layout != scope::Layout::FourBanks) return DecodeStatus::ChannelOff;
    for (unsigned c = 0; c < 2; ++c)
        if (settings_.needsDc() && (sources >> c & 1) && m.channels[c].coupling != scope::Coupling::Dc) return DecodeStatus::Coupling;
    if (!settings_.oneProbeType(m.channels[0].probeKind, m.channels[1].probeKind)) return DecodeStatus::ProbeTypes;
    return DecodeStatus::Decoding;
}
DecodeStatus DecodeJob::prepare(const scope::FrameMetadata &m, ResultSet &set) {
    rollIncremental_ = false;
    if (settings_.protocol == Protocol::Plugin) { // It reads the record itself: no line, level or timing of ours.
        PluginSource::begin(set);
        scratch_.plugin.waiting = scratch_.plugin.again = false;
        lines_ = 1; measuring_ = false;
        return DecodeStatus::Decoding;
    }
    const unsigned sources = settings_.sources();
    if (const auto status = sourceStatus(m); status != DecodeStatus::Decoding) return status;
    minPulse_ = 0; // The minimum pulse in points of this record (0: off), rounded up.
    if (settings_.minPulseNs && m.samplesPerSecond.valid())
        minPulse_ = uint32_t(std::ceil(double(settings_.minPulseNs) * m.samplesPerSecond.value() / 1e9));
    const bool difference = settings_.difference();
    const bool automatic = settings_.hysteresis == Hysteresis::Auto;
    lines_ = difference ? 1 : uint8_t(sources == 3 ? 2 : 1);
    block_ = lines_ == 2 ? PairBlock : ThresholdStream::Block;
    set.lines = uint8_t(sources); set.difference = difference; set.hysteresisAuto = automatic;
    for (unsigned c = 0; c < 2; ++c) set.probeKind[c] = m.channels[c].probeKind;

    // Continuous Roll streaming for DCF77 (strictly gated on hasRollPhase(), so recalled RAW
    // captures with rolling=true and rollPhase=NoRollPhase take the normal single-record path).
    if (settings_.protocol == Protocol::Dcf77 && m.hasRollPhase()) {
        auto &roll = dcf77Roll();
        const unsigned c = settings_.channel;
        const bool carrier = settings_.dcf77Carrier != 0;
        const int32_t threshold = carrier ? 0 : settings_.threshold(c);
        const uint64_t winStart = m.rollPhase, winEnd = m.rollPhase + m.samples;
        set.thresholdMv[c] = threshold;
        lineChannel_[0] = uint8_t(c);
        // While the history fills (the same phase), the oldest point's time is a difference of integer
        // floors and can step back by exactly one microsecond. Any other step back is a new timeline.
        const auto timestampContinuous = [&](uint64_t prevStart, uint64_t prevTsUs) -> bool {
            if (winStart < prevStart) return false;
            if (!m.timestampUs && !prevTsUs) return true;
            if (m.timestampUs < prevTsUs) return winStart == prevStart && prevTsUs - m.timestampUs == 1;
            const double expectedUs = m.samplesPerSecond.valid()
                ? (double(winStart - prevStart) * 1e6 / m.samplesPerSecond.value())
                : 0.0;
            const double actualUs = double(m.timestampUs - prevTsUs);
            return std::fabs(actualUs - expectedUs) <= (expectedUs * 0.02 + 5000.0);
        };
        const bool sameFs = roll.fs.numerator == m.samplesPerSecond.numerator &&
                            roll.fs.denominator == m.samplesPerSecond.denominator;
        const bool tsOk = roll.hasTimeline && timestampContinuous(roll.lastWinStart, roll.lastWinTimestampUs);
        const bool sameStream = roll.streamActive &&
                                machine_.dcf77() != nullptr &&
                                roll.carrier == carrier &&
                                roll.settingsHash == settings_.hash() &&
                                roll.generation == generation_ &&
                                roll.channel == c &&
                                sameFs && tsOk &&
                                winStart <= roll.nextSample && roll.nextSample <= winEnd &&
                                (winEnd - roll.originSample) < 0xE0000000ULL;
        if (sameStream) {
            bool levelsMatch = carrier;
            if (!carrier) {
                const auto check = ThresholdCodes::of(m.channels[c], threshold, roll.hysteresisMv);
                levelsMatch = check.status == ThresholdCodes::Status::Ok &&
                              check.low == roll.codes.low && check.high == roll.codes.high;
            }
            if (levelsMatch) {
                rollIncremental_ = true;
                position_ = uint32_t(roll.nextSample - winStart);
                set.hysteresisMv[c] = carrier ? 0u : roll.hysteresisMv;
                set.levelsKnown = true;
                measuring_ = set.measuring = false;
                return DecodeStatus::Decoding;
            }
        }
        // Start or resume a Roll stream. Keep already-decoded completed minutes in history if
        // settings/source are unchanged, but detach their sample positions (so they always render
        // as `hist`) unless this window stays on the same continuous Roll timeline (skipped window,
        // 32-bit coordinate rebase, or resume after a brief non-Roll / revoked decode).
        if (roll.settingsHash != settings_.hash() || roll.generation != generation_ ||
            roll.channel != c || roll.carrier != carrier) {
            roll.clearAll();
        } else {
            const bool prevStreamActive = roll.streamActive;
            const uint64_t prevOrigin = roll.originSample;
            const uint64_t prevNext = roll.nextSample;
            const bool sameTimeline = !sameStream && sameFs && tsOk &&
                (winStart >= prevNext ||
                 (prevStreamActive && (winEnd - prevOrigin) >= 0xE0000000ULL) ||
                 (!prevStreamActive && winStart >= roll.lastWinStart));
            roll.restartStream();
            if (!sameTimeline) roll.detachHistory();
        }
        streams_[0] = streams_[1] = ThresholdStream{};
        if (carrier) {
            if (!EnvelopeStream::supportedRate(m.samplesPerSecond) || !machine_.configure(settings_, m))
                return DecodeStatus::Timing;
        } else {
            const auto codes = ThresholdCodes::of(m.channels[c], threshold, automatic ? 0 : settings_.hysteresisMv);
            if (codes.status != ThresholdCodes::Status::Ok)
                return codes.status == ThresholdCodes::Status::NoScale ? DecodeStatus::NoScale : DecodeStatus::OutOfRange;
            if (!machine_.configure(settings_, m)) return DecodeStatus::Timing;
        }
        roll.originSample = winStart;
        roll.nextSample = winStart;
        roll.fs = m.samplesPerSecond;
        roll.settingsHash = settings_.hash();
        roll.generation = generation_;
        roll.channel = uint8_t(c);
        roll.carrier = carrier;
        rollIncremental_ = true;
        levelGiven_[0] = levelGiven_[1] = false;
        if (carrier) {
            roll.envelope.begin(m.samplesPerSecond, scope::Channel(c));
            roll.started = false;
            position_ = 0; set.processed = 0;
            set.hysteresisMv[c] = 0;
            set.levelsKnown = true;
            measuring_ = set.measuring = false;
            return DecodeStatus::Decoding;
        }
        ranges_[0].begin(scope::Channel(c));
        measuring_ = set.measuring = automatic;
        return automatic ? DecodeStatus::Decoding : beginStreams(m, set);
    }

    // Non-Roll DCF77 (recalled capture, HOLD, finite record): restart Roll stream state while
    // keeping completed history intact; uses DecodeJob::envelope_ so Roll's envelope is untouched.
    if (settings_.protocol == Protocol::Dcf77 && dcf77ScratchInit_) scratch_.dcf77.restartStream();
    streams_[0] = streams_[1] = ThresholdStream{};
    if (settings_.protocol == Protocol::Dcf77 && settings_.dcf77Carrier) {
        const unsigned c = settings_.channel;
        if (!EnvelopeStream::supportedRate(m.samplesPerSecond) || !machine_.configure(settings_, m))
            return DecodeStatus::Timing;
        lineChannel_[0] = uint8_t(c);
        set.thresholdMv[c] = 0;
        set.hysteresisMv[c] = 0;
        set.levelsKnown = true;
        envelope_.begin(m.samplesPerSecond, scope::Channel(c));
        levelGiven_[0] = levelGiven_[1] = false;
        started_ = false;
        position_ = 0; set.processed = 0;
        measuring_ = set.measuring = false;
        return DecodeStatus::Decoding;
    }
    if (difference) {
        clearDcf77Roll();
        if (!DifferenceScale::of(m, scratch_.difference)) return DecodeStatus::NoScale; // Both enabled and calibrated.
        set.thresholdMv[0] = settings_.differenceThreshold();
        ranges_[0].beginDifference(scratch_.difference);
    } else {
        unsigned line = 0;
        for (unsigned c = 0; c < 2; ++c) {
            if (!(sources >> c & 1)) continue;
            // The scale and the threshold itself now (Auto: its band is known once the swing is).
            const int32_t threshold = settings_.threshold(c);
            const auto codes = ThresholdCodes::of(m.channels[c], threshold, automatic ? 0 : settings_.hysteresisMv);
            if (codes.status != ThresholdCodes::Status::Ok)
                return codes.status == ThresholdCodes::Status::NoScale ? DecodeStatus::NoScale : DecodeStatus::OutOfRange;
            set.thresholdMv[c] = threshold;
            lineChannel_[line] = uint8_t(c);
            ranges_[line++].begin(scope::Channel(c));
        }
    }
    if (!machine_.configure(settings_, m)) return DecodeStatus::Timing;
    levelGiven_[0] = levelGiven_[1] = false;
    measuring_ = set.measuring = automatic;
    return automatic ? DecodeStatus::Decoding : beginStreams(m, set);
}
// Each line's hysteresis (Auto: from the swing just measured; Manual: the setting) into the set, then
// its stream from the record's first point.
DecodeStatus DecodeJob::beginStreams(const scope::FrameMetadata &m, ResultSet &set) {
    const bool automatic = settings_.hysteresis == Hysteresis::Auto;
    const unsigned percent = Protocols::AutoHysteresisPercent;
    measuring_ = set.measuring = false;
    position_ = 0; set.processed = 0;
    if (set.difference) {
        const uint32_t h = automatic ? scratch_.difference.autoHysteresisMv(ranges_[0].swing(), percent) : settings_.hysteresisMv;
        set.hysteresisMv[0] = h;
        streams_[0].beginDifference(scratch_.difference, settings_.differenceThreshold(), h, minPulse_, 0);
    } else {
        for (unsigned line = 0; line < lines_; ++line) {
            const unsigned c = lineChannel_[line];
            const int32_t threshold = settings_.threshold(c);
            uint32_t h = settings_.hysteresisMv;
            const auto codes = automatic ? ThresholdCodes::automatic(m.channels[c], threshold, ranges_[line].lowest(), ranges_[line].highest(), percent,
                                                                     Protocols::autoHysteresisFloorMv(settings_.protocol, threshold), h)
                                         : ThresholdCodes::of(m.channels[c], threshold, h);
            set.hysteresisMv[c] = h;
            if (codes.status != ThresholdCodes::Status::Ok)
                return codes.status == ThresholdCodes::Status::NoScale ? DecodeStatus::NoScale : DecodeStatus::OutOfRange;
            streams_[line].begin(codes, minPulse_, scope::Channel(c));
            if (rollIncremental_ && line == 0) {
                auto &roll = dcf77Roll();
                roll.codes = codes;
                roll.hysteresisMv = h;
                roll.started = false;
            }
        }
    }
    set.levelsKnown = true;
    return DecodeStatus::Decoding;
}
// Auto hysteresis: the lines' swing, block by block (one line in blocks of 128, as the decode); true
// once the whole record was read.
bool DecodeJob::measure(const scope::FrameView &frame, const Budget &budget, uint32_t start) {
    const uint32_t samples = frame.metadata().samples;
    while (position_ < samples) {
        const uint32_t n = samples - position_ < ThresholdStream::Block ? samples - position_ : ThresholdStream::Block;
        for (unsigned line = 0; line < lines_; ++line) ranges_[line].scan(frame, position_, n);
        position_ += n;
        if (budget.cycles && budget.cycles() - start >= budget.limit) break;
    }
    return position_ >= samples;
}
bool DecodeJob::offer(scope::FrameLease &lease) {
    if (!settings_.enabled || !lease.valid()) return false;
    const auto &m = lease.view().metadata();
    // A sequence before the last record taken: a new capture session (its owner should also call
    // invalidate()). Records only looked at (skipped while one runs) never count here: in two slots
    // the newer one is seen first and HOLD may then keep the older one.
    if (seen_ && int32_t(m.sequence - lastSequence_) < 0) ++generation_;
    if (!wants(m)) return false;
    if (lease_.valid()) { skippedKey_ = keyOf(m); ++skipped_; return false; } // Complete: the running record goes on.
    if (!results_.buildingFree()) return false; // Held by an export (wants() is false too): nothing reset.
    seen_ = true; lastSequence_ = m.sequence;
    decoded_.release(); // Not taken by the display: the newer record replaces it.
    auto &set = results_.building();
    running_ = keyOf(m);
    set.reset(running_, settings_.hash(), settings_.protocol);
    set.samples = m.samples;
    set.channel = uint8_t(settings_.protocol == Protocol::Can ? (settings_.can.source == CanSource::RxdCh2)
                          : settings_.difference() ? 0u : settings_.channel);
    set.samplesPerSecond = m.samplesPerSecond; set.triggerIndex = m.triggerIndex; set.triggered = m.triggered;
    set.window = ProtocolMachine::window(m);
    position_ = 0;
    const auto status = prepare(m, set);
    if (status != DecodeStatus::Decoding) { set.status = status; results_.publish(); return false; }
    // Two lines: started now, each line's level given once known (giveLevels). One line: started when the
    // stream first knows its level (beginLine), from that point on.
    started_ = lines_ == 2;
    origin_ = 0;
    if (started_) machine_.decoder().start(set, -1);
    lease_ = std::move(lease);
    return true;
}
// One line (UART, LIN, CAN): the machine starts once, at the first point whose level the threshold knows
// (ThresholdStream::initialIndex), with that level, in coordinates from that point: an unclear prefix (in the
// hysteresis band) is never taken as the level held since the record began (a break from point 0, a long
// idle). Its events are moved back to record indices at the end (finishLine).
void DecodeJob::beginLine(ResultSet &set) {
    if (started_ || streams_[0].initialLevel() < 0) return;
    origin_ = streams_[0].initialIndex();
    machine_.decoder().start(set, streams_[0].initialLevel());
    started_ = true;
}
void DecodeJob::finishLine(ResultSet &set, uint32_t samples) {
    if (!started_) return; // No point of a known level: nothing to decode, nothing invented.
    machine_.decoder().finish(samples - origin_, set);
    if (!origin_) return;
    for (unsigned i = 0; i < set.count(); ++i) { auto &e = set.event(i); e.first += origin_; e.last += origin_; }
}
void DecodeJob::giveLevels() {
    if (lines_ != 2) return;
    for (unsigned k = 0; k < 2; ++k)
        if (!levelGiven_[k] && streams_[k].initialLevel() >= 0) {
            machine_.initialLevel(uint8_t(k), streams_[k].initialLevel()); // Line k is channel k (both read).
            levelGiven_[k] = true;
        }
}
unsigned DecodeJob::scanBlock(const scope::FrameView &frame, uint32_t n) {
    if (lines_ == 1) return streams_[0].scan(frame, position_, n, transitions_);
    // The first line to the top of transitions_, the second to second_; merged from the bottom up: an
    // output slot (i + j) never passes the first line's next unread one (PairBlock + 1 + i).
    Transition *a = transitions_ + PairBlock + 1;
    const unsigned na = streams_[0].scan(frame, position_, n, a), nb = streams_[1].scan(frame, position_, n, second_);
    unsigned i = 0, j = 0, k = 0;
    while (i < na || j < nb) {
        if (j == nb || (i < na && a[i].index <= second_[j].index)) { const Transition t = a[i++]; transitions_[k++] = t; }
        else transitions_[k++] = second_[j++];
    }
    return k;
}
bool DecodeJob::searchBaud(scope::FrameLease &lease, DecodeStatus *why) {
    const auto refuse = [why](DecodeStatus status) { if (why) *why = status; return false; };
    if (!settings_.enabled || !Protocols::baudSearch(settings_.protocol) || lease_.valid() || !lease.valid())
        return refuse(DecodeStatus::Unsupported);
    const auto &m = lease.view().metadata();
    const unsigned channel = settings_.channel;
    if (const auto status = sourceStatus(m); status != DecodeStatus::Decoding) return refuse(status);
    if (!m.samplesPerSecond.valid()) return refuse(DecodeStatus::Unsupported);
    const bool automatic = settings_.hysteresis == Hysteresis::Auto; // Auto: the swing first, as a decode.
    searchDifference_ = settings_.difference();
    searchHysteresisMv_ = automatic ? 0 : settings_.hysteresisMv;
    if (searchDifference_) { clearDcf77Roll(); if (!DifferenceScale::of(m, scratch_.difference)) return refuse(DecodeStatus::NoScale); }
    else {
        searchCodes_ = ThresholdCodes::of(m.channels[channel], settings_.threshold(channel), searchHysteresisMv_);
        if (searchCodes_.status != ThresholdCodes::Status::Ok)
            return refuse(searchCodes_.status == ThresholdCodes::Status::NoScale ? DecodeStatus::NoScale : DecodeStatus::OutOfRange);
    }
    decoded_.release();
    measuring_ = automatic;
    if (!automatic) beginSearchStream(); // No minimum pulse: the edges as they are.
    else if (searchDifference_) ranges_[0].beginDifference(scratch_.difference);
    else ranges_[0].begin(scope::Channel(channel));
    estimator_ = &machine_.estimator(); estimator_->reset();
    search_ = {}; search_.state = BaudSearch::State::Running; search_.key = keyOf(m); search_.settingsHash = settings_.hash();
    task_ = Task::Estimate; position_ = 0; lines_ = 1;
    lease_ = std::move(lease);
    return true;
}
void DecodeJob::beginSearchStream() {
    if (searchDifference_) streams_[0].beginDifference(scratch_.difference, settings_.differenceThreshold(), searchHysteresisMv_, 0, 0);
    else streams_[0].begin(searchCodes_, 0, scope::Channel(settings_.channel));
}
void DecodeJob::finishSearch(BaudSearch::State state) {
    search_.state = state;
    task_ = Task::Decode;
    estimator_ = nullptr; validator_ = nullptr; measuring_ = false;
    lease_.release();
}
bool DecodeJob::stepSearch(const Budget &budget) {
    const auto &frame = lease_.view();
    const auto &m = frame.metadata();
    const uint32_t start = budget.cycles ? budget.cycles() : 0;
    if (measuring_) {
        if (!measure(frame, budget, start)) return true;
        const unsigned channel = settings_.channel, percent = Protocols::AutoHysteresisPercent;
        if (searchDifference_) searchHysteresisMv_ = scratch_.difference.autoHysteresisMv(ranges_[0].swing(), percent);
        else {
            const int32_t threshold = settings_.threshold(channel);
            uint32_t h = 0;
            searchCodes_ = ThresholdCodes::automatic(m.channels[channel], threshold, ranges_[0].lowest(), ranges_[0].highest(), percent,
                                                     Protocols::autoHysteresisFloorMv(settings_.protocol, threshold), h);
            if (searchCodes_.status != ThresholdCodes::Status::Ok) {
                search_.miss = BaudSearch::Miss::Threshold;
                finishSearch(BaudSearch::State::Done);
                return false;
            }
        }
        beginSearchStream();
        measuring_ = false; position_ = 0;
        return true;
    }
    while (position_ < m.samples) {
        const uint32_t n = m.samples - position_ < ThresholdStream::Block ? m.samples - position_ : ThresholdStream::Block;
        const unsigned count = streams_[0].scan(frame, position_, n, transitions_);
        if (task_ == Task::Estimate) estimator_->feed(transitions_, count);
        else validator_->feed(transitions_, count);
        position_ += n;
        if (budget.cycles && budget.cycles() - start >= budget.limit) return true;
    }
    if (task_ == Task::Estimate) { // A candidate bit time, then every transition again at it, half and a third.
        const uint64_t q16 = estimator_->pointsQ16();
        const bool undersampled = !q16 && estimator_->undersampled(); // Before the validator takes its place.
        protocols::CharacterFormat format; // 8N1, LSB first: CRSF's. The framed protocols have their own.
        if (Protocols::uartFraming(settings_.protocol)) {
            format.dataBits = settings_.uart.dataBits; format.parity = protocols::Parity(settings_.uart.parity);
            format.stopHalfBits = settings_.uart.stopHalfBits; format.msbFirst = settings_.uart.msbFirst;
        }
        validator_ = &machine_.validator(); // In place of the estimator: its candidate is kept in q16.
        estimator_ = nullptr;
        if (!q16 || !validator_->begin(q16, format, settings_.uartInverted(), m.samplesPerSecond)) {
            // No candidate: bits under 2 points, else too few consistent edges. A candidate is at least
            // 2 points, so begin refuses it only for a format it cannot check.
            using Miss = BaudSearch::Miss;
            search_.miss = q16 ? Miss::NoCleanRate : undersampled ? Miss::BitsTooShort : Miss::FewEdges;
            finishSearch(BaudSearch::State::Done);
            return false;
        }
        beginSearchStream();
        task_ = Task::Validate; position_ = 0;
        return true;
    }
    validator_->finish(m.samples);
    search_.hint = validator_->result();
    if (!search_.hint.confirmed) search_.miss = search_.hint.passing > 1 ? BaudSearch::Miss::TwoRates : BaudSearch::Miss::NoCleanRate;
    finishSearch(BaudSearch::State::Done);
    return false;
}
bool DecodeJob::step(const Budget &budget) {
    if (!lease_.valid()) return false;
    if (task_ != Task::Decode) return stepSearch(budget);
    if (settings_.protocol == Protocol::Plugin) return stepPlugin(budget.nowMs);
    auto &set = results_.building();
    const auto &frame = lease_.view();
    const uint32_t samples = frame.metadata().samples;
    const uint32_t start = budget.cycles ? budget.cycles() : 0;
    if (measuring_) { // Auto hysteresis: the swing of this very record first (bounded, as the decode).
        const bool measured = measure(frame, budget, start);
        if (budget.cycles) set.cycles += budget.cycles() - start;
        set.processed = position_;
        if (!measured) return true;
        const auto status = beginStreams(frame.metadata(), set);
        if (status != DecodeStatus::Decoding) { finishRecord(status, budget.nowMs); return false; }
        return true; // The decode in the next slice.
    }
    if (rollIncremental_) {
        auto &roll = dcf77Roll();
        auto *dcf = machine_.dcf77();
        const auto &m = frame.metadata();
        while (position_ < samples) {
            const uint32_t n = samples - position_ < block_ ? samples - position_ : block_;
            const uint32_t baseIndex = uint32_t((m.rollPhase + position_) - roll.originSample);
            const unsigned count = roll.carrier
                ? roll.envelope.scanAt(frame, position_, n, transitions_, baseIndex)
                : streams_[0].scanAt(frame, position_, n, transitions_, baseIndex);
            const int initLvl = roll.carrier ? roll.envelope.initialLevel() : streams_[0].initialLevel();
            if (!roll.started && initLvl >= 0 && dcf) {
                dcf->start(set, initLvl);
                roll.started = true;
            }
            if (roll.started && count && dcf) dcf->feed(transitions_, count, set);
            position_ += n;
            if (budget.cycles && budget.cycles() - start >= budget.limit) break;
        }
        if (budget.cycles) set.cycles += budget.cycles() - start;
        set.processed = position_;
        if (position_ < samples) return true;
        publishRollDcf77(m, set, budget.nowMs);
        return false;
    }
    auto &decoder = machine_.decoder();
    if (settings_.protocol == Protocol::Dcf77 && settings_.dcf77Carrier) {
        while (position_ < samples) {
            const uint32_t n = samples - position_ < block_ ? samples - position_ : block_;
            const unsigned count = envelope_.scan(frame, position_, n, transitions_);
            if (!started_ && envelope_.initialLevel() >= 0) {
                decoder.start(set, envelope_.initialLevel());
                started_ = true;
            }
            if (started_ && count) decoder.feed(transitions_, count, set);
            position_ += n;
            if (budget.cycles && budget.cycles() - start >= budget.limit) break;
        }
        if (budget.cycles) set.cycles += budget.cycles() - start;
        set.processed = position_;
        if (position_ < samples) return true;
        if (started_) decoder.finish(samples, set);
        set.initialLevel = int8_t(envelope_.initialLevel());
        finishRecord(DecodeStatus::Done, budget.nowMs);
        return false;
    }
    while (position_ < samples) {
        const uint32_t n = samples - position_ < block_ ? samples - position_ : block_;
        const unsigned count = scanBlock(frame, n);
        if (lines_ == 2) giveLevels();
        else {
            beginLine(set);
            for (unsigned i = 0; i < count; ++i) transitions_[i].index -= origin_; // After the level is known.
        }
        if (started_) decoder.feed(transitions_, count, set);
        position_ += n;
        if (budget.cycles && budget.cycles() - start >= budget.limit) break;
    }
    if (budget.cycles) set.cycles += budget.cycles() - start;
    set.processed = position_;
    if (position_ < samples) return true;
    if (lines_ == 2) { giveLevels(); decoder.finish(samples, set); }
    else finishLine(set, samples);
    set.initialLevel = int8_t(streams_[0].initialLevel());
    finishRecord(DecodeStatus::Done, budget.nowMs);
    return false;
}
bool DecodeJob::stepPlugin(uint32_t nowMs) {
    auto &wait = scratch_.plugin;
    auto status = PluginSource::read(lease_.view().metadata(), results_.building());
    if (!wait.waiting || status == DecodeStatus::Decoding) { wait.waiting = true; wait.since = nowMs; }
    if (status == DecodeStatus::Decoding) return true;
    if (status == DecodeStatus::Idle) {
        if (nowMs - wait.since < PluginWaitMs) return true;
        status = DecodeStatus::Cancelled;
        wait.idle = true; wait.since = nowMs;
    }
    wait.revision = PluginSource::revision();
    finishRecord(status, nowMs);
    return false;
}
void DecodeJob::followPlugin(uint32_t nowMs) {
    if (!fromPlugin()) return;
    auto &wait = scratch_.plugin;
    const uint32_t revision = PluginSource::revision();
    if (wait.idle && (revision != wait.revision || nowMs - wait.since >= PluginWaitMs)) wait.idle = false;
    if (revision == wait.revision || lease_.valid()) return; // A record kept is read once the plugin has done it.
    wait.revision = revision;
    const auto *shown = results_.published();
    if (shown && PluginSource::changed(*shown)) wait.again = true;
}
void DecodeJob::pausePlugin(uint32_t nowMs) {
    if (!fromPlugin()) return;
    if (lease_.valid()) revoke();
    scratch_.plugin.idle = true; scratch_.plugin.since = nowMs;
}
void DecodeJob::publishRollDcf77(const scope::FrameMetadata &m, ResultSet &set, uint32_t nowMs) {
    auto &roll = dcf77Roll();
    auto *dcf = machine_.dcf77();
    // 1. Harvest completed DCF77 minutes emitted during this incremental feed (skip incomplete
    // frames and any minute already harvested on this timeline after a rebase/revoke/non-Roll pause).
    for (unsigned i = 0; i < set.count(); ++i) {
        const auto &ev = set.event(i);
        if (ev.kind != protocols::Dcf77Frame) continue;
        const unsigned bits = protocols::Dcf77Decoder::bits(ev);
        if (bits < protocols::Dcf77Decoder::FrameBits) continue;
        Dcf77Roll::Entry entry;
        entry.absFirst = roll.originSample + ev.first;
        entry.span = ev.last >= ev.first ? ev.last - ev.first : 0u;
        const uint64_t absEnd = entry.absFirst + entry.span;
        if (roll.hasHarvested && entry.absFirst <= roll.lastHarvestedEnd) continue;
        entry.flags = uint16_t(ev.flags & ~protocols::Note);
        entry.bits = uint8_t(bits);
        const unsigned rawBytes = ev.count <= 8u ? ev.count : 8u;
        if (rawBytes && ev.payload != 0xFFFF) {
            const uint8_t *src = set.pool(ev.payload);
            for (unsigned b = 0; b < rawBytes; ++b) entry.raw[b] = src[b];
        }
        roll.push(entry);
        roll.lastHarvestedEnd = absEnd;
        roll.hasHarvested = true;
    }
    roll.nextSample = m.rollPhase + m.samples;
    roll.lastWinStart = m.rollPhase;
    roll.lastWinTimestampUs = m.timestampUs;
    roll.hasTimeline = true;
    roll.streamActive = true;

    // 2. Rebuild the ResultSet chronologically: retained completed minutes + current live minute.
    const uint32_t savedSamples = set.samples, savedWindow = set.window, savedCycles = set.cycles;
    const uint8_t savedChannel = set.channel, savedLines = set.lines;
    const Rational savedFs = set.samplesPerSecond;
    const bool savedHystAuto = set.hysteresisAuto, savedLevelsKnown = set.levelsKnown;
    const int32_t savedThr0 = set.thresholdMv[0], savedThr1 = set.thresholdMv[1];
    const uint32_t savedHyst0 = set.hysteresisMv[0], savedHyst1 = set.hysteresisMv[1];

    set.reset(running_, settings_.hash(), Protocol::Dcf77);
    set.samples = savedSamples; set.processed = savedSamples;
    set.channel = savedChannel; set.lines = savedLines;
    set.samplesPerSecond = savedFs; set.window = savedWindow; set.cycles = savedCycles;
    set.hysteresisAuto = savedHystAuto; set.levelsKnown = savedLevelsKnown;
    set.thresholdMv[0] = savedThr0; set.thresholdMv[1] = savedThr1;
    set.hysteresisMv[0] = savedHyst0; set.hysteresisMv[1] = savedHyst1;

    const uint64_t winStart = m.rollPhase, winEnd = m.rollPhase + m.samples;
    const auto appendMapped = [&](DecodeEvent ev, uint64_t absFirst, uint64_t absLast,
                                  const uint8_t *raw, unsigned rawBytes, uint8_t group) {
        const bool detached = (absFirst == 0 && absLast == 0);
        if (detached || absLast <= winStart || absFirst >= winEnd) {
            // Detached from an earlier Roll session or scrolled off the current Roll window:
            // mark explicitly with Note (t = hist in Table/CSV).
            ev.first = 0; ev.last = 0;
            ev.flags |= protocols::Note;
        } else {
            ev.first = absFirst > winStart ? uint32_t(absFirst - winStart) : 0u;
            ev.last = absLast < winEnd ? uint32_t(absLast - winStart) : m.samples;
            if (ev.last < ev.first) ev.last = ev.first;
        }
        ev.aux = (ev.aux & ~(0xFFu << protocols::GroupShift)) | (uint32_t(group) << protocols::GroupShift);
        ev.payload = 0xFFFF;
        ev.count = uint8_t(rawBytes);
        if (rawBytes) {
            const uint16_t off = set.reserve(rawBytes);
            if (off == 0xFFFF) return;
            uint8_t *dst = set.pool(off);
            for (unsigned b = 0; b < rawBytes; ++b) dst[b] = raw[b];
            ev.payload = off;
        }
        set.append(ev);
    };

    uint8_t group = 0;
    for (unsigned i = 0; i < roll.histCount; ++i) {
        const auto &e = roll.history[(roll.histHead + i) % Dcf77Roll::History];
        DecodeEvent ev;
        protocols::Dcf77Decoder::buildFrameFromBits(e.raw, e.bits, 0, 0, e.flags, group, ev);
        const unsigned rawBytes = e.bits ? ((e.bits + 7u) / 8u) : 0u;
        appendMapped(ev, e.absFirst, e.absFirst + e.span, e.raw, rawBytes > 8u ? 8u : rawBytes, group++);
    }
    DecodeEvent liveEv;
    uint8_t liveRaw[8] = {};
    unsigned liveBytes = 0;
    if (roll.started && dcf && dcf->snapshot(liveEv, liveRaw, liveBytes, group)) {
        appendMapped(liveEv, roll.originSample + liveEv.first, roll.originSample + liveEv.last,
                     liveRaw, liveBytes, group++);
    }
    set.initialLevel = int8_t(roll.carrier ? roll.envelope.initialLevel() : streams_[0].initialLevel());
    finishRecord(DecodeStatus::Done, nowMs);
}
void DecodeJob::finishRecord(DecodeStatus status, uint32_t nowMs) {
    auto &set = results_.building();
    set.status = status;
    set.glitches = set.skipped = set.clipped = 0;
    if (rollIncremental_) {
        auto &roll = dcf77Roll();
        const uint32_t g = roll.carrier ? 0u : streams_[0].glitches();
        const uint32_t sk = roll.carrier ? 0u : streams_[0].skippedPoints();
        const uint32_t cl = roll.carrier ? roll.envelope.clipped() : streams_[0].clipped();
        const uint32_t dr = machine_.dropped();
        set.glitches = g - roll.prevGlitches;
        set.skipped = sk - roll.prevSkipped;
        set.clipped = cl - roll.prevClipped;
        set.dropped = dr - roll.prevDropped;
        roll.prevGlitches = g;
        roll.prevSkipped = sk;
        roll.prevClipped = cl;
        roll.prevDropped = dr;
        set.overflows = 0;
    } else if (settings_.protocol == Protocol::Dcf77 && settings_.dcf77Carrier) {
        set.clipped = envelope_.clipped();
        set.dropped = machine_.dropped();
        set.overflows = machine_.overflows();
    } else if (settings_.protocol != Protocol::Plugin) { // A plugin's own losses are in the set already.
        for (unsigned k = 0; k < lines_; ++k) {
            set.glitches += streams_[k].glitches(); set.skipped += streams_[k].skippedPoints(); set.clipped += streams_[k].clipped();
        }
        set.dropped = machine_.dropped();
        set.overflows = machine_.overflows();
    }
    rollIncremental_ = false;
    set.flagsSeen = 0;
    for (unsigned i = 0; i < set.count(); ++i) set.flagsSeen |= set.event(i).flags;
    results_.publish();
    if (hostDemand_) { // Before the display takes it or it is let go: the hosts' copy of this very record.
        hostShare_.release();
        if (lease_.share(hostShare_)) hostSharedAt_ = nowMs;
    }
    if (keep_) decoded_ = std::move(lease_);
    else lease_.release();
}
void DecodeJob::revoke() {
    hostShare_.release(); // Whatever revokes the job (HOLD, configuration, a new source, Off) frees the hosts' copy.
    measuring_ = false;
    if (task_ != Task::Decode) { finishSearch(BaudSearch::State::Cancelled); return; } // Never the result sets.
    decoded_.release();
    if (!lease_.valid()) return;
    if (rollIncremental_) {
        if (dcf77ScratchInit_) scratch_.dcf77.restartStream();
        rollIncremental_ = false;
    }
    lease_.release(); // Abandoned: the published result is the one before it.
    results_.building().status = DecodeStatus::Cancelled;
}
} // namespace openosc::decoding
