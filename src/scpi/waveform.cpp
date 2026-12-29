#include "openosc/scpi/engine.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/acquisition/readouts.hpp"
#include "openosc/acquisition/record_depths.hpp"
#if !defined(OPENOSC_LITE)
#include "openosc/acquisition/bode.hpp"
#include "openosc/acquisition/spectrum.hpp"
#include "openosc/acquisition/spectrum_level.hpp"
#include "openosc/acquisition/spectrum_thd.hpp"
#endif
#include "openosc/ui/scope/plot_frame.hpp"
#include "openosc/ui/scope/screen_readouts.hpp"
#include <algorithm>
#include <limits>
#include <new>
#include <cstdio>
#include <cstring>

namespace openosc::scpi {
namespace {
// START..STOP (1-based) as at most WAV:POIN points or buckets of stride samples; range: within the record.
struct Span { uint32_t first, end, stride, sent; bool range; };
Span span(uint32_t start, uint32_t stop, uint32_t points, uint32_t samples) {
    const uint32_t end = stop ? stop : samples, first = start - 1;
    const bool range = start <= end && end <= samples;
    const uint32_t stride = points && range && end - first > points ? (end - first + points - 1) / points : 1;
    return {first, end, stride, range ? (end - first + stride - 1) / stride : 0, range};
}
// f, Amp (band), Vpp and Duty, so every pass runs; only channel c.
scope::ReadoutSelection selection(unsigned c, scope::ReadoutBasis basis) {
    using scope::Measurement;
    scope::ReadoutSelection s;
    s.basis = basis;
    for (auto &v : s.values[1 - c]) v = unsigned(Measurement::Off);
    s.values[c][0] = unsigned(Measurement::Frequency); s.values[c][1] = unsigned(Measurement::Amplitude);
    s.values[c][2] = unsigned(Measurement::PeakToPeak); s.values[c][3] = unsigned(Measurement::Duty);
    return s;
}
// The columns WAV:MEAS? SCReen reduces to: the active plot's (Backend::screenColumns), else the stock plot's.
uint16_t plotColumns(unsigned columns) {
    return uint16_t(columns >= 2 && columns <= plot::MaximumWidth ? columns : plot::PlotFrame::PlotWidth);
}
// WAV:MEAS? SCReen: START..STOP reduced to the plot's columns as the display's projection reduces its
// window (each column's first code, its envelope's span, the extremes and the robust band), then the
// Screen basis' own ScreenReadouts. It is the display's reading only when that window is the viewport's.
struct ScreenJob {
    plot::ScreenSeries series;
    scope::BandEstimate band;
    uint32_t first = 0, end = 0, column = 0, width = plot::PlotFrame::PlotWidth;
    unsigned channel = 0;
    bool clipped = false;
    void add(int16_t low, int16_t high) {
        const unsigned c = channel;
        series.minimum[c] = std::min(series.minimum[c], low); series.maximum[c] = std::max(series.maximum[c], high);
        band.add(low, high); clipped |= low <= -128 || high >= 127;
    }
    // At most budget record points (and one column); true once every column is in.
    bool step(const scope::FrameView &frame, uint32_t budget, bool &failed) {
        const unsigned c = channel;
        const uint32_t n = end - first;
        if (!series.aggregated) { // At most a column's worth of points: each as it is.
            for (uint32_t i = first; i < end; ++i) {
                int16_t code;
                if (!frame.signedCode(scope::Channel(c), i, code)) { failed = true; return true; }
                series.codes[c][series.count[c]++] = int8_t(code);
                add(code, code);
            }
            return true;
        }
        for (uint32_t used = 0; column < width && used < budget; ++column) {
            const uint32_t a = first + uint32_t(uint64_t(n) * column / width), b = first + uint32_t(uint64_t(n) * (column + 1) / width);
            scope::ColumnStats s;
            auto cursor = frame.cursor(scope::Channel(c), a);
            if (cursor.column(b - a, s) != b - a) { failed = true; return true; }
            series.codes[c][column] = int8_t(s.first); series.spans[c][column] = uint8_t(s.high - s.low);
            add(s.low, s.high);
            used += b - a;
        }
        series.count[c] = column;
        return column == width;
    }
};
// One ITCM workspace for readouts, a tone fit, a complete preview or an analysis snapshot.
constexpr size_t MeasureBytes = std::max(sizeof(scope::RecordReadouts), sizeof(ScreenJob));
alignas(8) __attribute__((section(".scpi_measure"))) unsigned char measureStorage[MeasureBytes];
static_assert(alignof(scope::RecordReadouts) <= 8 && alignof(ScreenJob) <= 8);
#if !defined(OPENOSC_LITE)
static_assert(alignof(scope::BodeTone) <= 8 && sizeof(scope::BodeTone) <= MeasureBytes);
scope::BodeTone *toneJob = nullptr;
#endif
scope::RecordReadouts *recordJob = nullptr;
ScreenJob *screenJob = nullptr;
const void *measureOwner = nullptr;          // The engine running a measurement or tone fit,
uint32_t measureUntil = 0;                   // its bound (an owner not polled 1 s past it loses the job).
const Engine *previewOwner = nullptr;
#if defined(OPENOSC_LITE)
void dropJob() { if (recordJob) recordJob->cancel(); recordJob = nullptr; screenJob = nullptr; measureOwner = nullptr; }
#else
void dropJob() { if (recordJob) recordJob->cancel(); recordJob = nullptr; screenJob = nullptr; toneJob = nullptr; measureOwner = nullptr; }
#endif
// Another session's job still running (taken over 1 s past its bound); a query waits to ownerUntil_, then -230.
bool otherOwner(const void *self, uint32_t now) {
    if (previewOwner) return true; // Only the preview's output or its timeout can return the buffer.
    if (!measureOwner || measureOwner == self) return false;
    if (int32_t(now - measureUntil) < 1000) return true;
    dropJob(); return false; // Its owner's stepMeasure sees the job gone (-230).
}
constexpr uint32_t MeasureSlice = 32768;     // Record positions a poll (ReadoutScheduler::SlicePoints).
#if !defined(OPENOSC_LITE)
constexpr unsigned BodeRowBytes = 16;
static_assert(BodeRowBytes * scope::BodeSettings::MaximumPoints <= MeasureBytes);
static_assert(4 * (scope::SpectrumStorage::Capacity / 2 + 1) <= MeasureBytes);
void littleWord(uint8_t *out, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) out[i] = uint8_t(value >> (8 * i));
}
void littleFloat(uint8_t *out, float value) {
    static_assert(sizeof(float) == sizeof(uint32_t));
    uint32_t word;
    std::memcpy(&word, &value, sizeof word);
    littleWord(out, word);
}
#endif
}
#if !defined(OPENOSC_LITE)
void Engine::openAnalysisBlock(const char *metadata, unsigned bytes) {
    char length[12];
    const int digits = std::snprintf(length, sizeof length, "%u", unsigned(std::strlen(metadata)) + bytes);
    reply("#%d%s%s", digits, length, metadata);
    previewOwner = this;
    waveStage_ = measureStorage;
    waveAt_ = 0;
    waveEnd_ = uint16_t(bytes);
    binaryBytes_ = bytes;
    binarySent_ = 0;
    binary_ = true; // A complete staged block. No frame or refill is needed.
}

bool Engine::analysisDataCommand(const Command &c) {
    if (Header::matches(c.header, "WAVeform:SPECtrum:DISTortion")) {
        if (!c.query) { error(-109); return true; }
        const auto d = backend_.spectrumDistortion();
        if (!d.valid) { error(-221, true); return true; }
        const auto field = [](bool known, double value, char *out, size_t size) {
            if (!known || !Decimal::number(value, out, size, 6)) std::snprintf(out, size, "NAN");
        };
        scope::SpectrumThd thdn;
        thdn.noisePercent = d.thdnPercent;
        const bool noise = d.noiseCodes > 0;
        char thd[24], plusNoise[24], sinad[24], dbfs[24], volts[24], band[24], low[24];
        field(d.harmonic >= 2, d.thdPercent, thd, sizeof thd);
        field(thdn.noiseValid(), d.thdnPercent, plusNoise, sizeof plusNoise);
        field(thdn.noiseValid(), thdn.sinad(), sinad, sizeof sinad);
        field(noise, scope::SpectrumLevel::dbfs(d.noiseCodes), dbfs, sizeof dbfs);
        field(noise && d.voltsPerCode > 0, d.noiseCodes * d.voltsPerCode / std::sqrt(2.0), volts, sizeof volts);
        field(d.bandHz > 0, d.bandHz, band, sizeof band);
        field(d.bandLowHz > 0, d.bandLowHz, low, sizeof low);
        reply("%lu,%s,%u,%s,%s,%s,%s,%s,%s", static_cast<unsigned long>(d.revision), thd, d.harmonic, plusNoise, sinad,
              dbfs, volts, band, low);
        return true;
    }
    const bool spec = Header::matches(c.header, "WAVeform:SPECtrum");
    const bool bode = Header::matches(c.header, "BODE:DATA");
    const bool status = Header::matches(c.header, "BODE:STATus");
    if (!spec && !bode && !status) return false;
    if (!c.query) { error(-109); return true; }
    if (!status && (previewOwner || measureOwner)) { error(-200, true); return true; }

    if (spec) {
        const auto s = backend_.spectrumReading();
        static constexpr const char *Windows[] = {"RECT", "HANN", "HAMMING", "BLACKMAN"};
        if (!s.amplitudes || !s.bins || s.bins > scope::SpectrumStorage::Capacity / 2 + 1 ||
            s.window >= sizeof Windows / sizeof *Windows) { error(-221, true); return true; }
        char bin[32], peak[32] = "NAN", scale[32], metadata[140];
        if (!Decimal::number(s.binHz, bin, sizeof bin) ||
            (s.hasPeak && !Decimal::number(s.peakHz, peak, sizeof peak)) ||
            !Decimal::number(s.voltsPerCode, scale, sizeof scale)) { error(-230, true); return true; }
        const int size = std::snprintf(metadata, sizeof metadata, "%lu,CHAN%u,%u,%s,%s,%s,%s,%u\n",
                                      static_cast<unsigned long>(s.revision), s.channel, s.bins,
                                      bin, peak, scale, Windows[s.window], s.averaged);
        if (size < 0 || size_t(size) >= sizeof metadata) { error(-200, true); return true; }
        for (unsigned i = 0; i < s.bins; ++i) littleFloat(measureStorage + 4 * i, s.amplitudes[i]);
        openAnalysisBlock(metadata, 4 * s.bins);
    } else {
        const auto b = backend_.bodeReading();
        if (status) reply("%s,%u,%u,%lu", b.state, b.points, b.measured, static_cast<unsigned long>(b.sweep));
        else {
            if (b.measured > scope::BodeSettings::MaximumPoints || (b.measured && !b.results)) {
                error(-230, true); return true;
            }
            char metadata[48];
            std::snprintf(metadata, sizeof metadata, "%s,%u,%u,%lu\n", b.state, b.points,
                          b.measured, static_cast<unsigned long>(b.sweep));
            for (unsigned i = 0; i < b.measured; ++i) {
                const auto &point = b.results[i];
                auto *row = measureStorage + i * BodeRowBytes;
                littleFloat(row, point.frequencyHz);
                littleFloat(row + 4, point.gainDb);
                littleFloat(row + 8, point.phaseDeg);
                littleWord(row + 12, point.flags);
            }
            openAnalysisBlock(metadata, BodeRowBytes * b.measured);
        }
    }
    return true;
}
#endif
// The 15 values (8 digits, NAN: unknown; FC: a settled count), the clip flag and the f source.
bool Engine::measured(const scope::Measurements &values, bool clipped, unsigned c, char *out, size_t size) {
    using scope::Measurement;
    scope::CounterReading counter;
    const bool counted = backend_.counter(c, counter) && counter.settled() && counter.hertz > 0;
    size_t used = 0;
    for (unsigned i = 0; i < scope::Measurements::Count; ++i) {
        double v;
        const bool known = Measurement(i) == Measurement::CounterFrequency ? (v = counter.hertz, counted) : values.value(Measurement(i), v);
        char text[32];
        if (!known || !Decimal::number(v, text, sizeof text, 8)) std::strcpy(text, "NAN");
        const int k = std::snprintf(out + used, size - used, "%s,", text);
        if (k < 0 || size_t(k) >= size - used) return false;
        used += size_t(k);
    }
    // CNT, CNT?: GitHub #171's count for a window too short (CounterFallback; CNT? approximate).
    static constexpr const char *Sources[] = {"NONE", "EDGE", "SPEC", "CNT", "CNT?"};
    static_assert(sizeof Sources / sizeof *Sources == unsigned(scope::FrequencySource::CounterApproximate) + 1);
    const int k = std::snprintf(out + used, size - used, "%u,%s", clipped ? 1U : 0U, Sources[unsigned(values.frequencySource())]);
    return k > 0 && size_t(k) < size - used;
}
// The pinned record went while its block was sent: zeros complete the announced length, the LF ends
// it, -230 is queued once and the lease goes back (the session stays).
void Engine::lostBlock() {
    if (binarySent_ < binaryBytes_) { padding_ += binaryBytes_ - binarySent_; binarySent_ = binaryBytes_; errors_.push(-230); }
    waveAt_ = waveEnd_ = 0;
    backend_.releaseFrame();
}
void Engine::endWave() {
    if (previewOwner == this) previewOwner = nullptr;
    else if (waveStage_) releaseStage(this);
    waveStage_ = nullptr; waveAt_ = waveEnd_ = 0;
}
// Foreground only (poll, refill). Dispatch once per fill so PEAK keeps its rail shortcut.
void Engine::fillWave() {
    if (!waveMore()) return;
    const size_t ready = waveEnd_ - waveAt_;
    const bool preview = previewOwner == this;
    const size_t capacity = preview ? MeasureBytes : StageBytes;
    if (!preview && ready > capacity / 2) return;
    const auto *f = backend_.frame(false);
    if (!pinned(f)) { lostBlock(); return; }
    if (ready && waveAt_) std::memmove(waveStage_, waveStage_ + waveAt_, ready);
    waveAt_ = 0;
    waveEnd_ = uint16_t(ready);
    if (streamMode_ == PointMode::Mean) fillBuckets<true>(*f, capacity);
    else fillBuckets<false>(*f, capacity);
    if (preview && !waveMore()) backend_.releaseFrame(); // The transport now has all its own data.
}
template<bool Mean> void Engine::fillBuckets(const scope::FrameView &frame, size_t capacity) {
    constexpr unsigned Bytes = Mean ? 4 : 2;
    static_assert(WaveSliceSamples <= INT32_MAX / (128 * 256), "scaled column sum fits int32_t");
    for (uint32_t scanned = 0; size_t(waveEnd_) + Bytes <= capacity && segmentAt_ < segmentCount_ && scanned < WaveSliceSamples;) {
        const auto &segment = segments_[segmentAt_];
        if (pointAt_ == segment.count) { ++segmentAt_; pointAt_ = 0; continue; }
        const uint32_t at = segment.first + pointAt_ * segment.stride, end = std::min(at + segment.stride, segment.end);
        if (end <= at) { lostBlock(); return; }
        if (end - at > WaveSliceSamples - scanned) break;
        auto cursor = frame.cursor(scope::Channel(segment.channel), at);
        scope::ColumnStats stats;
        if constexpr (Mean) {
            const uint32_t count = end - at;
            if (cursor.column(count, stats) != count) { lostBlock(); return; }
            scanned += count;
            // Same signed Q8 mean as HD on screen, including the short final bucket.
            const uint16_t mean = uint16_t((stats.sum * 256) / int32_t(count));
            waveStage_[waveEnd_++] = uint8_t(stats.low + 128);
            waveStage_[waveEnd_++] = uint8_t(stats.high + 128);
            waveStage_[waveEnd_++] = uint8_t(mean);
            waveStage_[waveEnd_++] = uint8_t(mean >> 8);
        } else {
            int16_t low = INT8_MAX, high = INT8_MIN;
            for (uint32_t left = end - at; left && (low > INT8_MIN || high < INT8_MAX);) {
                // Once both ADC rails are present, later samples cannot change either extreme.
                const uint32_t count = std::min<uint32_t>(left, 256);
                if (cursor.column(count, stats) != count) { lostBlock(); return; }
                low = std::min(low, stats.low);
                high = std::max(high, stats.high);
                left -= count;
                scanned += count;
            }
            waveStage_[waveEnd_++] = uint8_t(low + 128); waveStage_[waveEnd_++] = uint8_t(high + 128);
        }
        ++pointAt_;
    }
}
// A preview stages the whole envelope so a slow client does not keep the capture leased.
bool Engine::prepareBlock(const scope::FrameMetadata &m, WaveQuery query) {
    static_assert(4 * MaxPreviewBuckets <= MeasureBytes, "two channels of min/max pairs fit the preview");
    pin(m);
    segmentAt_ = 0; pointAt_ = 0; binarySent_ = 0;
    endWave();
    streamMode_ = pointMode(query);
    binaryBytes_ = (segmentCount_ * segments_[0].count) << unsigned(streamMode_);
    if (query == WaveQuery::Preview) {
        if (previewOwner || measureOwner) { backend_.releaseFrame(); error(-200, true); return false; }
        previewOwner = this;
        measureUntil = now_ + MeasureMs;
        waveStage_ = measureStorage;
    } else if (streamMode_ != PointMode::Stride && !(waveStage_ = claimStage(this))) { // Both stages in use (output streams, an upload block).
        error(-200, true); return false;
    }
    return true;
}
// Stage the first buckets after the header's reply.
void Engine::openBlock() {
    binary_ = true;
    fillWave();
}
// The whole record (WAV:POIN 0, RAW) unless `exact` or WAV:POIN n: then exactly the block sent.
bool Engine::preamble(const scope::FrameMetadata &m, unsigned channel, bool exact, char *out, size_t size,
                      WaveQuery query) const {
    const auto &ch = m.channels[channel];
    const auto s = query == WaveQuery::Envelope ? span(1, 0, waveBuckets_, m.samples)
        : span(waveStart_, waveStop_, query == WaveQuery::Preview ? waveBuckets_ : wavePoints_, m.samples);
    const double interval = double(m.samplesPerSecond.denominator) / m.samplesPerSecond.numerator;
    const double origin0 = m.triggered ? -interval * m.triggerIndex : 0.;
    const bool thinned = exact || wavePoints_ != 0 || query != WaveQuery::Data;
    char increment[40], origin[40], gain[40], zero[40];
    if (!Decimal::number(interval * s.stride,increment,sizeof increment) ||
        !Decimal::number(thinned ? origin0 + interval * s.first : origin0,origin,sizeof origin) ||
        !Decimal::number(ch.voltsPerCode * ch.probeNumerator / ch.probeDenominator,gain,sizeof gain) ||
        !Decimal::number(ch.zeroCode,zero,sizeof zero)) return false;
    const int n = std::snprintf(out, size, "0,%u,%lu,1,%s,%s,0,%s,%s,128", unsigned(pointMode(query)),
                                (unsigned long)(thinned ? s.sent : m.samples), increment, origin, gain, zero);
    return n > 0 && size_t(n) < size;
}
#if !defined(OPENOSC_LITE)
// The same fit and per-poll budget as a Bode sweep, with the client supplying the frequency.
// A clipped record still reports both excursions so the client can choose its next ranges.
void Engine::stepTone(const scope::FrameView &frame) {
    if (!toneJob->step(frame, scope::BodeSweep::StepBudget)) return;
    const auto point = toneJob->result();
    char gain[32], phase[32], vpp[32], peak1[32], peak2[32];
    const auto field = [](char (&out)[32], bool known, double value) {
        if (!known || !Decimal::number(value, out, sizeof out, 9)) std::strcpy(out, "NAN");
    };
    field(gain, point.valid(), point.gainDb);
    field(phase, point.phased(), point.phaseDeg);
    field(vpp, point.fitted(), point.ch1Vpp);
    field(peak1, point.fitted(), toneJob->peakCodes(0));
    field(peak2, point.fitted(), toneJob->peakCodes(1));
    endMeasure();
    reply("%lu,%s,%s,%s,%u,%s,%s", static_cast<unsigned long>(pinnedSequence_), gain, phase, vpp,
          unsigned(point.flags), peak1, peak2);
}
#endif
// One slice of the analysis on the pinned record. A lost lease, another record, a job taken
// over or its bound passed is -230.
void Engine::stepMeasure() {
    if (measureOwner != this) { measuring_ = false; error(-230, true); return; } // Taken over: this session was not polled.
    const auto *f = frame(); // Keeps frameAt_: the measured record stays leased for the reads after it.
    if (!pinned(f) || int32_t(now_ - deadline_) >= 0) { endMeasure(); error(-230, true); return; }
#if !defined(OPENOSC_LITE)
    if (toneJob) { stepTone(*f); return; }
#endif
    const unsigned c = waveChannel_;
    char text[ReplyBytes - 2];
    if (recordJob) {
        const bool done = recordJob->step(*f, MeasureSlice, now_);
        if (recordJob->running()) return;
        const auto &r = recordJob->result();
        auto values = r.computed[c] ? r.values[c] : scope::Measurements{}; // Before endMeasure drops the job.
        endMeasure();
        counterFallback(values, f->metadata(), f->metadata().samples);
        // Clip here: the signal's band at a rail (Measurements::clipMark), not a lone point as on the Screen basis.
        if (!done || !r.computed[c] || !measured(values, values.clipMark(scope::Measurement::PeakToPeak) != nullptr, c, text, sizeof text)) error(-230, true);
        else reply("%s", text);
        return;
    }
    bool failed = false;
    if (!screenJob->step(*f, MeasureSlice, failed) && !failed) return;
    auto &job = *screenJob;
    endMeasure();
    if (failed) { error(-230, true); return; }
    job.series.valid[c] = job.series.count[c] > 0;
    job.series.band[c] = job.band.band();
    auto result = plot::ScreenReadouts::calculate(job.series, f->metadata(), selection(c, scope::ReadoutBasis::Screen), now_);
    if (result.computed[c]) counterFallback(result.values[c], f->metadata(), job.end - job.first);
    if (!result.computed[c] || !measured(result.values[c], job.clipped, c, text, sizeof text)) error(-230, true);
    else reply("%s", text);
}
// GitHub #171: the leased record's f/T its window (`points` of it) cannot resolve, from the count of
// its moment (CounterFallback), when the setting asks for it: Off, the reply is as before.
void Engine::counterFallback(scope::Measurements &values, const scope::FrameMetadata &m, uint32_t points) const {
    scope::CounterReading counter;
    if (!backend_.shortWindowCounter() || !m.samplesPerSecond.valid() || !backend_.counter(waveChannel_, counter)) return;
    scope::CounterFallback::apply(values, counter, m.timestampUs, points / m.samplesPerSecond.value());
}
void Engine::endMeasure() {
    if (measureOwner == this) dropJob();
    measuring_ = false;
}
// A legacy query gives the preserved record's DMA copy 1 s. A fresh-record query in RUN
// also allows one acquisition under the current plan, including the first query after a change.
void Engine::waitFrame(const char *query, bool fresh) {
    if (preambleChannels_ & SnapshotLost) {
        preambleChannels_ = 0;
        waitingWaveform_ = false;
        error(-230, true);
        return;
    }
    if (!waitingWaveform_) {
        uint64_t recordMs = 0;
        fresh = fresh && !backend_.held();
        if (fresh) {
            const auto *plan = backend_.configuration();
            if (plan && plan->samplesPerSecond.valid()) {
                const auto rate = plan->samplesPerSecond;
                recordMs = (1000ULL * plan->samples * rate.denominator + rate.numerator - 1) / rate.numerator;
            } else recordMs = (backend_.scopeRequest().timebaseNs + 99999) / 100000; // Ten divisions in ms.
        }
        constexpr uint32_t MaximumRecordWaitMs = 200000; // Ten divisions at the slowest timebase.
        waitingWaveform_ = true; pendingWave_ = query;
        // Re-arming and the pretrigger let a fresh record end up to about 1.1 s plus 5 % after its own length,
        // so the wait adds the larger of one second and a quarter of the record.
        const uint64_t record = std::min<uint64_t>(recordMs, MaximumRecordWaitMs);
        deadline_ = now_ + 1000 + uint32_t(fresh ? record + std::max<uint64_t>(1000, record / 4) : 0);
        return;
    }
    if (int32_t(now_ - deadline_) < 0) return;
    waitingWaveform_ = false; error(-230, true);
}
bool Engine::waveformCommand(const Command &c) {
    const auto match = [&](const char *pattern) { return Header::matches(c.header, pattern); };
    if (match("WAVeform:SOURce")) {
        if (c.query) reply("CHAN%u", waveChannel_ + 1);
        else { unsigned ch = 0; if (!Header::matches(c.argument, "CHANnel#", &ch) || ch < 1 || ch > 2) error(-224); else waveChannel_ = ch - 1; }
    } else if (match("WAVeform:FORMat") || match("WAVeform:MODE")) {
        const auto *value = match("WAVeform:FORMat") ? "BYTE" : "RAW";
        if (c.query) reply("%s", value); else if (!Header::word(c.argument, value)) error(-224);
    } else if (match("WAVeform:STARt") || match("WAVeform:STOP")) {
        auto &value = match("WAVeform:STARt") ? waveStart_ : waveStop_;
        if (c.query) { // Unset, the record's length: it waits for the frame as the other frame queries do.
            if (value) reply("%lu", (unsigned long)value);
            else if (const auto *f = frame()) { waitingWaveform_ = false; reply("%lu", (unsigned long)f->metadata().samples); }
            else waitFrame(match("WAVeform:STARt") ? "STAR" : "STOP");
        }
        else { double number; if (argument(c, number)) { if (number < 1 || number > scope::RecordDepth::Maximum || number != uint32_t(number)) error(-222); else value = uint32_t(number); } }
    } else if (match("WAVeform:POINts")) { // 0: every point; else at most this many, every Nth of START..STOP.
        if (c.query) reply("%lu", (unsigned long)wavePoints_);
        else { double number; if (argument(c, number)) { if (number < 0 || (number && number < 100) || number > scope::RecordDepth::Maximum || number != uint32_t(number)) error(-222); else wavePoints_ = uint32_t(number); } }
    } else if (match("WAVeform:POINts:MODE")) {
        static constexpr const char *Modes[] = {"STR", "PEAK", "MEAN"};
        if (c.query) reply("%s", Modes[unsigned(waveMode_)]);
        else if (Header::word(c.argument, "PEAK")) waveMode_ = PointMode::Peak;
        else if (Header::word(c.argument, "MEAN")) waveMode_ = PointMode::Mean;
        else if (Header::word(c.argument, "STRide")) waveMode_ = PointMode::Stride;
        else error(-224);
    } else if (match("WAVeform:SNAPshot")) {
        if (c.query || *c.argument) error(-108,c.query);
        else { backend_.releaseFrame(); preambleChannels_ = 0; }
#if !defined(OPENOSC_LITE)
    } else if (match("WAVeform:KEY")) { // The leased record's full key: matched with DECode:RESult?.
        char key[96];
        if (!c.query) error(-109);
        else if (!frame()) waitFrame("KEY");
        else {
            waitingWaveform_ = false;
            if (!backend_.frameKey(key, sizeof key)) error(-230, true); else reply("%s", key);
        }
#endif
#if defined(OPENOSC_LITE)
    } else if (match("WAVeform:MEASure")) {
#else
    } else if (match("WAVeform:MEASure") || match("WAVeform:TONE")) {
#endif
        if (!c.query) { error(-109); return true; }
        if (!waitingWaveform_) { // A replay carries no argument.
            ownerUntil_ = 0;
#if defined(OPENOSC_LITE)
            if (!*c.argument || Header::word(c.argument, "SCReen")) {
#else
            if (match("WAVeform:TONE")) {
                if (!argument(c, toneHz_, Header::Unit::Frequency)) return true;
                if (!(toneHz_ > 0) || toneHz_ > std::numeric_limits<float>::max()) { error(-222, true); return true; }
                analysis_ = Analysis::Tone;
            } else if (!*c.argument || Header::word(c.argument, "SCReen")) {
#endif
                analysis_ = Analysis::Screen;
                measureColumns_ = plotColumns(backend_.screenColumns());
            } else if (Header::word(c.argument, "RECord")) analysis_ = Analysis::Record;
            else { error(-224, true); return true; }
        }
#if defined(OPENOSC_LITE)
        constexpr const char *query = "MEAS";
#else
        const char *query = analysis_ == Analysis::Tone ? "TONE" : "MEAS";
#endif
        if (otherOwner(this, now_)) {
            if (!ownerUntil_) ownerUntil_ = (measureUntil + 1000) | 1;
            if (int32_t(now_ - ownerUntil_) >= 0) { waitingWaveform_ = false; error(-230, true); return true; }
            waitingWaveform_ = true; pendingWave_ = query; deadline_ = now_ + 1000; return true;
        }
        const auto *f = frame();
        if (!f) { waitFrame(query); return true; }
        waitingWaveform_ = false;
        const auto &m = f->metadata();
        const auto s = span(waveStart_, waveStop_, 0, m.samples);
#if defined(OPENOSC_LITE)
        if (!m.channels[waveChannel_].enabled || !m.channels[waveChannel_].calibrated || !m.samplesPerSecond.valid()) { error(-230, true); return true; }
#else
        if (analysis_ != Analysis::Tone && (!m.channels[waveChannel_].enabled || !m.channels[waveChannel_].calibrated ||
                                            !m.samplesPerSecond.valid())) { error(-230, true); return true; }
#endif
        if (analysis_ == Analysis::Screen && (!s.range || s.first >= s.end)) { error(-222, true); return true; }
        dropJob();
#if defined(OPENOSC_LITE)
        if (analysis_ == Analysis::Record) {
#else
        if (analysis_ == Analysis::Tone) {
            toneJob = new (measureStorage) scope::BodeTone();
            toneJob->begin(m, toneHz_, 0); // Full record, independent of source, START/STOP and decimation.
        } else if (analysis_ == Analysis::Record) {
#endif
            recordJob = new (measureStorage) scope::RecordReadouts();
            recordJob->start(*f, selection(waveChannel_, scope::ReadoutBasis::Record));
        } else {
            screenJob = new (measureStorage) ScreenJob();
            auto &job = *screenJob;
            job.first = s.first; job.end = s.end; job.channel = waveChannel_; job.width = plotColumns(measureColumns_);
            job.series.aggregated = s.end - s.first > job.width;
            job.series.first = s.first; job.series.last = s.end; job.series.sequence = m.sequence;
            job.series.minimum[waveChannel_] = 127; job.series.maximum[waveChannel_] = -128;
            job.series.samplesPerSecond = m.samplesPerSecond.value() * (job.series.aggregated ? double(job.width) / (s.end - s.first) : 1.);
        }
        measureOwner = this; measuring_ = true; pin(m); deadline_ = measureUntil = now_ + MeasureMs;
        stepMeasure();
    } else if (match("WAVeform:SEQuence") || match("WAVeform:TIMing")) {
        const auto *f = frame();
        if (!c.query) error(-109); else if (!f) waitFrame(match("WAVeform:TIMing") ? "TIM" : "SEQ");
        else { waitingWaveform_ = false; reply("%lu", (unsigned long)(match("WAVeform:TIMing") ? f->metadata().timingVerified : f->metadata().sequence)); }
    } else if (match("WAVeform:EVENt")) { // Diagnostic: the comparator event, in points from the trigger point.
        const auto *f = frame();
        if (!c.query) error(-109); else if (!f) waitFrame("EVEN");
        else if (!f->metadata().eventKnown) { waitingWaveform_ = false; error(-230, true); }
        else { waitingWaveform_ = false; reply("%ld", long(f->metadata().eventOffset)); }
    } else if (match("WAVeform:PREamble") || match("WAVeform:DATA")) {
        if (!c.query) { error(-109); return true; }
        const bool preamble = match("WAVeform:PREamble");
        const bool repeated = preamble && (preambleChannels_ & (1U << waveChannel_));
        const auto *f = frame(repeated);
        if (repeated) preambleChannels_ = 0;
        if (!f) {
            // The sole preserved frame is briefly unavailable during its DMA copy.
            // Wait in the foreground dispatcher; USB, capture and local UI continue.
            waitFrame(preamble ? "PRE" : "DATA");
            return true;
        }
        waitingWaveform_ = false;
        if (!f->metadata().channels[waveChannel_].enabled) { error(-230, true); return true; }
        const auto &m = f->metadata();
        if (!m.channels[waveChannel_].calibrated || !m.samplesPerSecond.valid()) { error(-230, true); return true; }
        // WAV:POIN n: PRE describes exactly DATA's block and an out-of-record range fails both (-222).
        const auto s = span(waveStart_, waveStop_, wavePoints_, m.samples);
        if ((!preamble || wavePoints_) && !s.range) { error(-222, true); return true; }
        if (preamble) {
            preambleChannels_ |= 1U << waveChannel_;
            char text[200];
            if (!this->preamble(m, waveChannel_, false, text, sizeof text)) error(-230, true); else reply("%s", text);
        } else {
            segments_[0] = {s.first, s.stride, s.sent, s.end, waveChannel_}; segmentCount_ = 1;
            if (!prepareBlock(m)) return true;
            char count[16]; std::snprintf(count, sizeof count, "%lu", (unsigned long)binaryBytes_);
            reply("#%u%s", unsigned(std::strlen(count)), count);
            openBlock();
        }
    } else if (match("WAVeform:FRAMe") || match("WAVeform:ENVelope") || match("WAVeform:VIEW")) {
        // One block: "seq,channels\n", "CHANn,<exact preamble>\n" per displayed channel, then their points.
        // ENV? [buckets]: the whole record as min/max pairs (type 1), START/STOP/POIN aside; default EnvelopeBuckets.
        if (!c.query) { error(-109); return true; }
        const bool envelope = match("WAVeform:ENVelope");
        const bool preview = match("WAVeform:VIEW");
        if ((envelope || preview) && !waitingWaveform_) { // A replay carries no argument.
            double number = preview ? PreviewBuckets : EnvelopeBuckets;
            if (*c.argument && !argument(c, number)) return true;
            const uint32_t maximum = preview ? MaxPreviewBuckets : scope::RecordDepth::Maximum;
            if (number < 100 || number > maximum || number != uint32_t(number)) { error(-222, true); return true; }
            waveBuckets_ = uint32_t(number);
        }
        // RUN waits for a new record. HOLD and completed Single repeat their own.
        if (!waitingWaveform_) preambleChannels_ = 0; // The lease moves: PRE?'s no longer applies.
        const auto *f = frame(!waitingWaveform_);
        if (!f) { waitFrame(preview ? "VIEW" : envelope ? "ENV" : "FRAM", true); return true; }
        waitingWaveform_ = false;
        const auto &m = f->metadata();
        const auto s = envelope ? span(1, 0, waveBuckets_, m.samples)
            : span(waveStart_, waveStop_, preview ? waveBuckets_ : wavePoints_, m.samples);
        if (!s.range) { error(-222, true); return true; }
        char text[232]; int used = 0; unsigned shown = 0;
        for (unsigned ch = 0; ch < 2; ++ch) shown += m.channels[ch].enabled && m.channels[ch].calibrated;
        if (!shown || !m.samplesPerSecond.valid()) { error(-230, true); return true; }
        used = std::snprintf(text, sizeof text, "%lu,%u\n", (unsigned long)m.sequence, shown);
        const auto query = preview ? WaveQuery::Preview : envelope ? WaveQuery::Envelope : WaveQuery::Data;
        segmentCount_ = 0;
        for (unsigned ch = 0; ch < 2; ++ch) {
            if (!m.channels[ch].enabled || !m.channels[ch].calibrated) continue;
            char line[200];
            if (!this->preamble(m, ch, true, line, sizeof line, query)) { error(-230, true); return true; }
            const int n = std::snprintf(text + used, sizeof text - size_t(used), "CHAN%u,%s\n", ch + 1, line);
            if (n < 0 || size_t(n) >= sizeof text - size_t(used)) { error(-230, true); return true; }
            used += n;
            segments_[segmentCount_++] = {s.first, s.stride, s.sent, s.end, ch};
            if (!preview) preambleChannels_ |= 1U << ch;
        }
        if (!prepareBlock(m, query)) return true;
        reply("#9%09lu%s", (unsigned long)(binaryBytes_ + uint32_t(used)), text);
        openBlock();
    } else return false;
    return true;
}
} // namespace openosc::scpi
