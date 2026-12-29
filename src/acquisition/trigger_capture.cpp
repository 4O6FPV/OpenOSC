#include "openosc/gd32h737/hot_code.h"
#include "openosc/acquisition/capture.hpp"
#include "openosc/acquisition/capture_faults.hpp"
#include "openosc/acquisition/trigger_record.hpp"
#include "openosc/acquisition/sample_plan.hpp"
#include "openosc/acquisition/dma_lane_progress.hpp"
#include "openosc/acquisition/history_schedule.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/critical_section.hpp"
#include "openosc/platform/dma_stream.hpp"
#include "openosc/platform/usb_trace.hpp"
#include "capture_lanes.hpp"
#include <algorithm>
#include <cmath>

namespace openosc::scope {
OPENOSC_GD32_HOT_CODE("service") uint64_t CaptureDma::triggerCursor() const {
    uint64_t lanes[4]; laneCounts(lanes);
    return CircularProgress::prefix(lanes);
}
OPENOSC_GD32_HOT_CODE("service") TriggerHoldoff::Stamp CaptureDma::now() {
    return {DWT->CYCCNT,Board::milliseconds(),SystemCoreClock};
}
void CaptureDma::triggerArmed() {
    // With a holdoff every search needs it: an edge before the arming can lie inside the holdoff.
    if (!trigger_.holdoffUs && (trigger_.mode == TriggerMode::Auto || trigger_.qualified())) return;
    CriticalSection guard;
    armCursor_=triggerCursor();
}
OPENOSC_GD32_HOT_CODE("service") void CaptureDma::triggerEvent(bool external) {
    CriticalSection guard;
    eventCursor_=triggerCursor();
    eventStamp_=now();
    comparatorEvent_=external;
}
void CaptureDma::freezeRecord() {
    CriticalSection guard;
    // No new CC event; requests already raised are still served (capture_lanes.hpp, RM0455 15.3.19).
    capture_dma::stopEvents();
    uint64_t lanes[4]; uint32_t remaining[4];
    laneCounts(lanes,remaining); // Snapshot genuine pending wrap flags before EN=0 produces its own TCIF.
    for (unsigned lane=0;lane<4;++lane) {
        auto *stream=capture_dma::streams[lane];
        if (!DmaStream::disable(stream)) {
            captureFault(1U << 17 | lane << 8 | (stream->FCR & 0x3fU));
            abandon(DataStatus::HardwareError); return; // Keeps the memory unless every stream stopped.
        }
        capture_dma::releaseRequest(lane); // Its stream reads EN 0 with its FIFO flushed.
        lanes[lane]+=DmaLaneProgress::drained(remaining[lane],stream->NDTR,buffer_.segmentTransfers);
#ifndef OPENOSC_GD32H737
        // Packed bytes reach RAM in pairs: a trailing odd byte may still be in the FIFO.
        if (buffer_.format==SampleFormat::Bytes) lanes[lane]&=~uint64_t(1);
#endif
    }
#ifdef OPENOSC_GD32H737
    stopped_=CircularProgress::packedWindow(lanes,buffer_.laneTransfers,buffer_.words() ? 2 : 4);
#else
    stopped_=CircularProgress::window(lanes,buffer_.laneTransfers);
#endif
    if (buffer_.split()) {
        uint32_t served[4]{};
        if (!history_.finish(served)) { // The copies' phase, read from stopped MDMA channels.
            captureFault(1U << 19 | 0x1ffU | 0x1ffU << 23);
            abandon(DataStatus::Overflow); return;
        }
        if (!splitWindow(lanes,served)) { abandon(DataStatus::Overflow); return; }
    }
    if (!quiesce(false)) return; // Still Capturing: the memory stays with the capture until a stop succeeds.
    frozen_=true;
}
bool CaptureDma::splitWindow(const uint64_t (&lanes)[4],const uint32_t (&served)[4]) {
    if (HistorySchedule::window(buffer_,lanes,served,stopped_,split_)) {
        const uint32_t cycle=HistorySchedule::cycle(buffer_);
        uint32_t behind=uint32_t(lanes[0]%buffer_.copyTransfers)&0xffU;
        for (unsigned lane=1;lane<4;++lane) behind|=((served[0]+cycle-served[lane])%cycle&0xffU)<<(8*lane);
        usbtrace::mark(usbtrace::Tag::CaptureCopies,behind);
        return true;
    }
    const uint32_t made=uint32_t(lanes[0]/buffer_.copyTransfers%HistorySchedule::cycle(buffer_));
    captureFault(1U << 19 | (served[0] & 0x1ffU) | (made & 0x1ffU) << 23);
    return false;
}
uint32_t CaptureDma::autoWaitMs(uint32_t samples, Rational rate, bool edge) {
    if (!rate.valid()) return 1000;
    const uint64_t ms=uint64_t(samples)*1000*rate.denominator/rate.numerator;
    // At a slow sweep the first comparator event cannot be checked until more than
    // one record has elapsed. Leave one more record time to retry a false edge.
    // A real edge or a gate timeout still publishes on the very first capture.
    return uint32_t(std::clamp<uint64_t>(edge ? 2*ms : ms,20,1000));
}
bool CaptureDma::force() {
    if (!gated_ || stopFailed_ || mailbox_.state()!=FrameMailbox::State::Capturing) return false;
    const bool timedVideo=trigger_.videoSearchMs()!=0;
    if (frozen_) {
        if (timedVideo) forced_=true; // The timer's event is a candidate, which could still be rejected.
        return true;
    }
    const bool before=forced_;
    forced_=true; // First: in Armed the event runs inside force().
    const auto result=gate_.force();
    if (result==TriggerGate::Force::Refused || (result==TriggerGate::Force::Triggered && !timedVideo))
        forced_=before; // An edge or an earlier force came first.
    return result!=TriggerGate::Force::Refused;
}
void CaptureDma::publishTriggered() {
    frozen_=false; edgeless_=false;
    if (stopped_.size()<4 || stopped_.size()>buffer_.transferRing()) {
        captureFault(1U << 22 | uint32_t(std::min<uint64_t>(stopped_.size(), 0x3fffff)));
        mailbox_.cancel(); status_=DataStatus::Overflow; return;
    }
#ifdef OPENOSC_GD32H737
    if (!staging_.finish(buffer_, stopped_.end)) {
        captureFault(1U << 19);
        mailbox_.cancel(); status_=DataStatus::Overflow; return;
    }
#endif
    // The DMA cursors count transfers (the first missing one ends a window); the record counts
    // points, pointsPerTransfer() of them per transfer: transfer t holds points k*t .. k*t+k-1.
    const uint64_t k=buffer_.pointsPerTransfer();
    uint64_t first=stopped_.first*k;
    const uint64_t end=stopped_.end*k, event=eventCursor_*k;
    const uint32_t pre=uint32_t(uint64_t(requestedSamples_-1)*trigger_.position/1000);
    if (const uint32_t ms=trigger_.videoSearchMs()) {
        // Use only the requested history after the analog settle interval.
        const uint32_t history=pre+SamplePlan::durationPoints(metadata_.samplesPerSecond,ms);
        if (event>history) first=std::max(first,event-history);
    }
    auto metadata=metadata_;
    metadata.samples=uint32_t(end-first); metadata.origin=uint32_t(first%metadata.ring);
    metadata.clearTrigger(); metadata.forced=forced_;
    const double offset=double(first)*1000000/metadata.samplesPerSecond.value();
    if (!std::isfinite(offset) || offset>=double(UINT64_MAX-metadata.timestampUs)) {
        mailbox_.cancel(); status_=DataStatus::InvalidArgument; return;
    }
    metadata.timestampUs+=uint64_t(offset);
    const uint16_t *banks[4]={buffer_.lanes[0],buffer_.lanes[1],buffer_.lanes[2],buffer_.lanes[3]};
    const FrameView ring(metadata,banks,buffer_.wordsPerLane(),buffer_.split() ? &split_ : nullptr);
    const uint32_t target=event<=first ? 0 : uint32_t(std::min<uint64_t>(metadata.samples-1,event-first));
    const uint64_t armed=armCursor_*k;
    const uint32_t arm=armed<=first ? 0 : uint32_t(std::min<uint64_t>(metadata.samples,armed-first));
#if defined(OPENOSC_LITE)
    const uint32_t wait=autoWaitMs(requestedSamples_,metadata.samplesPerSecond,!trigger_.qualified());
#else
    // A video field or line recurs only every 20-40 ms, so Auto waits at least three frames for one.
    const uint32_t wait=std::max<uint32_t>(autoWaitMs(requestedSamples_,metadata.samplesPerSecond,!trigger_.qualified()),
                                           trigger_.type==TriggerType::Video ? 120 : 0);
#endif
    const bool waited=!autoWaiting_ || Board::milliseconds()-autoSince_>=wait;
    auto frame=TriggerRecord::select(ring,trigger_,requestedSamples_,target,forced_,comparatorEvent_,waited,arm,slack_);
    if (!frame.valid()) {
        if (trigger_.qualified()) ++misses_;
        mailbox_.cancel(); status_=DataStatus::NoData; return; // A comparator event must agree with the raw edge.
    }
    // Trace: how late the freeze landed after the record the trigger asked for (bits 0-15, bit 31 when
    // early) and the ring points left before the record (bits 16-30): the stop headroom in use.
    const uint64_t due=event+(requestedSamples_-1-pre)+slack_;
    const uint64_t late=end>=due ? end-due : due-end;
    const uint32_t spare=(frame.metadata().origin+metadata.ring-metadata.origin)%metadata.ring;
    usbtrace::mark(usbtrace::Tag::CaptureStop, uint32_t(std::min<uint64_t>(late,0xffff)) | std::min<uint32_t>(spare,0x7fffU) << 16 |
                   (end<due ? 1U << 31 : 0U));
    const bool accepted=frame.metadata().triggered && !frame.metadata().forced;
    int32_t lag=0; // Points from the trigger point to the gate's event.
    if (accepted) {
        const uint32_t size=ring.metadata().ring ? ring.metadata().ring : 1;
        const uint32_t start=uint32_t((uint64_t(frame.metadata().origin)+size-ring.metadata().origin%size)%size);
        lag=int32_t(int64_t(target)-start-frame.metadata().triggerIndex);
        if (comparatorEvent_) frame=frame.withEvent(lag); // Where the comparator event fell.
    }
    metadata_=frame.metadata();
    // An Auto or forced record without an accepted edge: retain the capture's decision for readers.
    edgeless_=!frame.metadata().triggered;
    edgelessSequence_=frame.metadata().sequence; edgelessTimestamp_=frame.metadata().timestampUs;
    __DMB();
    if (mailbox_.publish(frame)) {
        ++completed_; status_=DataStatus::Ok; autoWaiting_=false;
        if (accepted && trigger_.holdoffUs) holdoff_.accept(eventStamp_,int64_t(lag*(1e9/metadata_.samplesPerSecond.value())));
    }
    else { mailbox_.cancel(); status_=DataStatus::InvalidArgument; }
}
} // namespace openosc::scope
