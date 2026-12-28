#include "openosc/companion/link.hpp"
#include "openosc/i18n/text.hpp"
#if defined(__arm__)
#include "openosc/usb/instrument_usb.hpp"
#include "openosc/companion/wifi_power.hpp"
#include "openosc/companion/file_storage.hpp"
#include "openosc/scpi/engine.hpp"
#include "lvgl.h"
#include <algorithm>
#include <iterator>
#include <new>

namespace openosc::companion {
namespace {
constexpr TextId SleepUnconfirmed = TextId::MsgCompanionSleepUnconfirmed;
// A reply in time (Retry adds the module's return to Baud after a fallback).
constexpr unsigned TimeoutMs = 2000, HelloTimeoutMs = 3000, LinkTimeoutMs = 500;
constexpr uint32_t SpeedBackMs = 30000; // Without a missed reply this long, a fallback asks for the next speed again.
constexpr uint32_t CaptureWaitMs = 250, WakePulseMs = 8, WakeSettleMs = 85;
// A power off's wait for the module: enough for one left at another speed to return to Baud and be asked there.
// Before its first answer it may be absent, and one just woken sleeps again by itself without Hello.
constexpr uint32_t PowerOffMs = SpeedRevertMs + Retry::RevertMarginMs + 250, PowerOffUnansweredMs = 300;
unsigned speedIndex(unsigned baud) {
    for (unsigned i = 0; i < SpeedCount; ++i) if (Speeds[i] == baud) return i;
    return 0;
}
}

unsigned Link::streamCapacity(unsigned wireCapacity) {
    if (wireCapacity < Wire::Overhead + CobsWriter::bound(LongWire::Overhead + StreamHead)) return 0;
    const unsigned encoded = wireCapacity - Wire::Overhead; // The FetchReply grant after the request.
    unsigned payload = encoded - LongWire::Overhead;
    while (payload && CobsWriter::bound(payload + LongWire::Overhead) > encoded) --payload;
    return std::min(payload, LongPayload);
}
bool Link::streaming() const { return speed_ == Speed::Fast && session_ && !reject_; }
void Link::releaseStream() {
    if (stream_ && pending_ != Command::Stream && !parked_) { lv_free(stream_); stream_ = nullptr; streamSize_ = 0; }
}

Link &link() {
#if OPENOSC_BOARD == 706
    // The external generator leaves room in SRAM4 for the wireless state.
    alignas(Link) static uint8_t storage[sizeof(Link)] __attribute__((section(".settings_workspace")));
    static auto *instance = new (storage) Link;
    return *instance;
#else
    static Link instance;
    return instance;
#endif
}

bool Link::exchangeDue(uint32_t now) const {
    const bool listening = (status_.ip && (status_.flags & Flag::Tcp)) || (status_.flags & Flag::Ble) || status_.scpiSession;
    return (listening || session_) && int32_t(now - exchangeAt_) >= 0;
}
bool Link::fileDue(uint32_t now) const {
    return ((status_.flags & Flag::FileRequest) || fileReply_.size) && int32_t(now - fileAt_) >= 0;
}
bool Link::autoClockDue(uint32_t now) const {
    return !utc_ && (status_.flags & Flag::TimeValid) && (!autoClockAt_ || uint32_t(now - autoClockAt_) >= 5000);
}
bool Link::workDue(uint32_t now) const {
    if (state_ == State::Off || state_ == State::Unavailable || state_ == State::Debug) return false;
    if (wakePending_ || pulsing_) return true;
    if (pending_ != Command{}) return transferActive_ || retry_.due(now) || retry_.expired(now);
    if (state_ == State::Starting) return int32_t(now - deadline_) >= 0;
    return state_ == State::Stopping || queuedCommand_ || int32_t(now - statusAt_) >= 0 ||
           (loadingNetworks_ && !(status_.flags & Flag::Scanning) && networkCount_ < status_.networks && networkCount_ < Networks) ||
           exchangeDue(now) || fileDue(now) || autoClockDue(now);
}
bool Link::deferCapture(uint32_t now) {
    if (state_ == State::Stopping) return true;
    return captureWindow_.defer(now, workDue(now), (session_ && !reject_) || (status_.flags & Flag::FileRequest));
}
bool Link::captureWaitStarved(uint32_t now) const {
    return busBlocked_ && uint32_t(now - blockedAt_) >= CaptureWaitMs && workDue(now);
}

bool Link::start() {
    if (!begin()) return false;
    recovery_ = {};
    return true;
}
bool Link::begin() {
    if (state_ != State::Off && state_ != State::Unavailable && state_ != State::Debug) return false;
    if (state_ == State::Debug && deadline_) return false;
    state_ = State::Starting;
    notice_ = TextId::MsgWakingTheCompanion;
    status_ = {};
    autoClockAt_ = 0;
    networkCount_ = 0;
    loadingNetworks_ = false;
    wakePending_ = true;
    ++revision_;
    return true;
}
bool Link::stop(bool releaseForRestart) {
    if (state_ != State::On && state_ != State::Starting) return false;
    if (status_.developmentEnabled && !releaseForRestart) return false;
    stopCommand_ = status_.developmentEnabled ? Command::ReleaseLink : Command::Sleep;
    state_ = State::Stopping;
    queuedCommand_ = false;
    ++revision_;
    return true;
}
void Link::powerOff(uint32_t now) {
    const bool unanswered = state_ == State::Starting && !recovery_.restarting();
    stop(true);
    if (state_ != State::Stopping || powerOff_) return;
    powerOff_ = true;
    powerOffBy_ = now + (unanswered ? PowerOffUnansweredMs : PowerOffMs);
}
// Link ends soon by itself, at a speed both sides know. EnterSwd hands the lines over.
bool Link::overtaken() const {
    return powerOff_ && pending_ != stopCommand_ && pending_ != Command::Link && pending_ != Command::EnterSwd;
}
bool Link::request(Command command, const uint8_t *data, size_t size) {
    const bool replacesBuzzer = (queued_.command == Command::Buzzer && command == Command::Buzzer) ||
                               (queued_.command == Command::BuzzerHold && (command == Command::Buzzer || command == Command::BuzzerHold));
    if (state_ != State::On || (queuedCommand_ && !replacesBuzzer) || size > Payload ||
        ((command == Command::PrepareSwd || command == Command::DevelopmentMode) && !Uart::debugAllowed()) ||
        (command == Command::DevelopmentMode && !status_.developmentAvailable)) return false;
    queued_.command = command;
    queued_.size = size;
    if (size) std::memcpy(queued_.data, data, size);
    queuedCommand_ = true;
    if (command == Command::Scan) {
        networkCount_ = 0; loadingNetworks_ = true; ++revision_;
    }
    return true;
}
bool Link::join(unsigned index, const char *password) {
    const auto *target = network(index);
    const unsigned secret = std::strlen(password);
    if (!target || secret > PasswordBytes || (target->secure && secret < 8)) return false;
    const unsigned size = std::strlen(target->ssid);
    uint8_t data[SsidBytes + PasswordBytes + 1];
    data[0] = size;
    std::memcpy(data + 1, target->ssid, size);
    std::memcpy(data + 1 + size, password, secret);
    return request(Command::Join, data, size + secret + 1);
}
bool Link::takeConfirmedWifiMode(Mode &mode) {
    if (confirmedWifiMode_ == NoWifiMode) return false;
    mode = Mode(confirmedWifiMode_);
    confirmedWifiMode_ = NoWifiMode;
    return true;
}
bool Link::playBuzzer(const BuzzerNote *notes, size_t count, bool replace) {
    if (!buzzerStatus().available || count > MaxBuzzerNotes || (count && !notes)) return false;
    if (!replace && (status_.buzzer.playing || buzzerAwaitingStatus_ || queuedCommand_)) return false;
    static_assert(MaxBuzzerNotes * BuzzerNoteBytes <= Payload);
    uint8_t data[MaxBuzzerNotes * BuzzerNoteBytes];
    for (size_t index = 0; index < count; ++index) {
        if (!validBuzzerNote(notes[index])) return false;
        writeBuzzerNote(data + index * BuzzerNoteBytes, notes[index]);
    }
    return request(Command::Buzzer, data, count * BuzzerNoteBytes);
}
bool Link::holdBuzzer(const BuzzerNote *note) {
    if (!buzzerStatus().holdAvailable) return false;
    if (!note) return request(Command::BuzzerHold);
    if (!note->frequencyHz || !validBuzzerNote(*note)) return false;
    uint8_t data[BuzzerNoteBytes];
    writeBuzzerNote(data, *note);
    return request(Command::BuzzerHold, data, sizeof data);
}
void Link::beeper(uint16_t hz, uint8_t duty) {
    hz = Beeper::pitchValid(hz) ? hz : Beeper::DefaultHz;
    duty = Beeper::duty(duty);
    if (hz != beeperHz_ || duty != beeperDuty_) ++revision_;
    beeperHz_ = hz;
    beeperDuty_ = duty;
}
// The duty to the module when it differs from the one it has (a new link: always once, as the module
// starts at its default), never while another command waits or after the module said it does not know it.
void Link::queueBeeperDuty() {
    // Keep the value being acknowledged intact, even if the user reverts to the last
    // confirmed duty while the module is still applying a different one.
    if (state_ != State::On || queuedCommand_ || pending_ == Command::BuzzerSetup || !status_.buzzer.available) return;
    const bool dutyDue = dutySupport_ != DutySupport::No && dutySent_ != beeperDuty_;
    if (dutyDue) {
        if (set(Command::BuzzerSetup, beeperDuty_)) dutyAsked_ = beeperDuty_;
        return; // The test waits for it.
    }
    if (!beeperTest_) return;
    static constexpr BuzzerNote Test[] = {{Beeper::DefaultHz, 300}, {0, 150}, {Beeper::DefaultHz, 90}, {0, 90}, {Beeper::DefaultHz, 90}};
    BuzzerNote notes[std::size(Test)];
    for (size_t i = 0; i < std::size(Test); ++i) notes[i] = scaled(Test[i]);
    if (playBuzzer(notes, std::size(notes))) beeperTest_ = false;
}
bool Link::testBeeper() {
    if (!buzzerStatus().available) return false;
    beeperTest_ = true;
    return true;
}
uint32_t Link::time(uint32_t now) const { return utc_ ? utc_ + uint32_t(now - utcAt_) / 1000 : 0; }

void Link::launch(Command command, const uint8_t *data, unsigned size, uint32_t now, bool autoClock) {
    Frame request{++sequence_, command, uint8_t(size)};
    if (size) std::memcpy(request.data, data, size);
    outputSize_ = Wire::encode(request, output_);
    pending_ = command;
    autoClockPending_ = autoClock;
    pendingWifiMode_ = command == Command::Mode && size == 1 && data[0] <= uint8_t(Mode::AccessPoint) ? data[0]
                     : command == Command::Join ? uint8_t(Mode::Station) : NoWifiMode;
    if (command == Command::Buzzer || command == Command::BuzzerHold) buzzerAwaitingStatus_ = true;
    const auto kind = command == Command::Link ? Retry::Kind::Link : command == Command::Stream ? Retry::Kind::Long : Retry::Kind::Ordinary;
    retry_.start(kind, speedIndex(uart_.baud()), now,
                 command == Command::Hello ? HelloTimeoutMs : command == Command::Link ? LinkTimeoutMs : TimeoutMs, ceiling_);
    // The caller already has a bus window. Start DMA before the next capture or display flush.
    transferActive_ = transmit(true, now);
}
// Allow the last transaction and the module's silence timeout to elapse before negotiating again.
bool Link::revertAfterSilence(uint32_t now) {
    // A long request already waiting to verify its reply has its own fallback and deadline.
    if ((pending_ != Command{} && retry_.verifying()) || !peerMayBeFast_ ||
        uint32_t(now - sentAt_) < SpeedRevertMs + Retry::RevertMarginMs || !uart_.speed(Baud))
        return false;
    peerMayBeFast_ = false;
    speed_ = Speed::Untried;
    return true;
}
const char *Link::notice() const { return notice_ == TextId::Count ? nullptr : tr(notice_); }
void Link::finish(InstrumentUsb &usb, State next, TextId notice) {
    captureWindow_ = {};
    speed_ = Speed::Untried;
    ceiling_ = PreferredSpeed;
    best_ = 0;
    peerMayBeFast_ = false;
    releaseFileStorage();
    fileReply_ = {};
    if (session_ && !reject_) usb.releaseCompanionSerial();
    uart_.close();
    pending_ = {};
    autoClockPending_ = false;
    buzzerAwaitingStatus_ = false;
    beeperTest_ = false;
    parked_ = false;
    releaseStream();
    state_ = next;
    if (next != State::Debug) status_ = {};
    queuedCommand_ = pulsing_ = wakePending_ = waitingForCapture_ = loadingNetworks_ = false;
    busBlocked_ = transferActive_ = powerOff_ = false;
    session_ = credit_ = inputAt_ = inputSize_ = networkCount_ = 0;
    reject_ = false;
    notice_ = notice;
    ++revision_;
}
// Exchange's reply: {result, session, credit, input}; Stream's: the credit in two bytes.
void Link::exchange(const Frame &frame, unsigned creditBytes, InstrumentUsb &usb) {
    const unsigned head = 2 + creditBytes;
    if (frame.size < head || frame.size - head > sizeof input_) return;
    const uint8_t session = frame.data[1];
    if (session_ != session) {
        if (session_ && !reject_) usb.releaseCompanionSerial();
        inputAt_ = inputSize_ = 0;
        session_ = session;
        reject_ = session && !usb.takeCompanionSerial();
        parked_ = false; // Output of the session gone.
        releaseStream();
    }
    credit_ = creditBytes == 2 ? uint16_t(frame.data[2] | frame.data[3] << 8) : frame.data[2];
    if (!reject_ && session_ && frame.size > head && inputAt_ == inputSize_) {
        inputAt_ = 0;
        inputSize_ = uint8_t(frame.size - head);
        std::memcpy(input_, frame.data + head, inputSize_);
        statistics_.inputBytes += inputSize_;
    }
}
void Link::accept(const Frame &frame, uint32_t now, InstrumentUsb &usb) {
    const bool fileExchange = frame.command == Command::FileExchange;
    const bool fileRequest = fileExchange && frame.size >= 3 && frame.data[1] && frame.data[0] == uint8_t(Result::Ok);
    // Interleaved status and SCPI replies should not end a window while a file reply is queued.
    if (!streaming() && !(fileExchange ? fileRequest : fileReply_.size != 0)) captureWindow_.release();
    pending_ = {};
    const bool autoClock = autoClockPending_;
    autoClockPending_ = false;
    ++statistics_.replies;
    if (state_ == State::On) recovery_.replied(now);
    if (frame.command == Command::Sleep && frame.data[0] == uint8_t(Result::DevelopmentActive)) {
        state_ = State::On;
        status_.developmentEnabled = true;
        statusAt_ = now;
        notice_ = TextId::MsgDevelopmentModeKeepsPowerOn;
        ++revision_;
        return;
    }
    if (frame.command == Command::ReleaseLink) {
        const bool released = frame.data[0] == uint8_t(Result::Ok);
        if (!released && powerOff_) { stopCommand_ = Command::Sleep; return; } // Development Mode is off by now.
        finish(usb, released ? State::Off : State::Unavailable, released ? TextId::Count : TextId::MsgCompanionLinkReleaseUnconfirmed);
        return;
    }
    if (frame.command == Command::Sleep) {
        const bool sleeping = frame.data[0] == uint8_t(Result::Ok) || frame.data[0] == uint8_t(Result::Sleeping);
        finish(usb, sleeping ? State::Off : State::Unavailable, sleeping ? TextId::MsgCompanionAsleep : SleepUnconfirmed);
        return;
    }
    if (frame.data[0] == uint8_t(Result::Sleeping)) { finish(usb, State::Off, TextId::MsgCompanionAsleepAfterInactivity); return; }
    if (frame.command == Command::Link) { // Not known to an older module (Failed): the link stays at Baud.
        // Its reply can come at either speed (the retries alternate them): the agreed one from here.
        // Refused, the module stays at the speed it answered at: a lower index next, if any.
        const bool agreed = frame.data[0] == uint8_t(Result::Ok) && frame.size == 3 && frame.data[1] == LinkVersion &&
                            frame.data[2] < SpeedCount && uart_.speed(Speeds[frame.data[2]]);
        if (agreed) { ceiling_ = frame.data[2]; best_ = std::max(best_, ceiling_); }
        else if (frame.data[0] == uint8_t(Result::Failed) && ceiling_) { --ceiling_; speed_ = Speed::Untried; return; }
        speed_ = uart_.baud() != Baud ? Speed::Fast : Speed::Refused;
        return;
    }
    if (frame.command == Command::BuzzerSetup) { // Failed from a module before it: no notice, the setting says so.
        const bool ok = frame.data[0] == uint8_t(Result::Ok);
        if (ok) dutySent_ = dutyAsked_;
        if (dutySupport_ != (ok ? DutySupport::Yes : DutySupport::No)) ++revision_;
        dutySupport_ = ok ? DutySupport::Yes : DutySupport::No;
        dutyAsked_ = 0;
        return;
    }
    if (frame.data[0] != uint8_t(Result::Ok)) {
        if (autoClock) return;
        if (frame.command == Command::Network || frame.command == Command::Scan) loadingNetworks_ = false;
        notice_ = frame.data[0] == uint8_t(Result::NoSavedNetwork)
            ? TextId::MsgCompanionChooseFind
            : TextId::MsgCompanionRefused;
        ++revision_;
        return;
    }
    switch (frame.command) {
    case Command::Hello:
    case Command::Status: {
        if (frame.size < NetworkNameOffset) return;
        const uint8_t mode = frame.data[1] & ~(BuzzerAvailable | BuzzerPlaying | BuzzerHoldAvailable);
        if (mode > uint8_t(Mode::AccessPoint)) return;
        Status next{};
        next.mode = Mode(mode); next.flags = frame.data[2]; next.idle = frame.data[3];
        next.reported = frame.command == Command::Status;
        next.buzzer.available = frame.data[1] & BuzzerAvailable;
        next.buzzer.playing = next.buzzer.available && (frame.data[1] & BuzzerPlaying);
        next.buzzer.holdAvailable = next.buzzer.available && (frame.data[1] & BuzzerHoldAvailable);
        next.networks = frame.data[4] & NetworkCountMask;
        next.scpiSession = frame.data[4] & ScpiSession;
        next.developmentAvailable = frame.data[4] & DevelopmentAvailable;
        next.developmentEnabled = next.developmentAvailable && (frame.data[4] & DevelopmentEnabled);
        next.ip = get32(frame.data + 5); next.pin = get32(frame.data + 9);
        unsigned offset = NetworkNameOffset;
        if (frame.command == Command::Status && (status_.flags & next.flags & Flag::WifiSettings)) {
            if (offset == frame.size) return;
            next.wifiPower = frame.data[offset++];
            if (!wifiPowerValid(next.wifiPower)) return;
            if (next.mode == Mode::AccessPoint) {
                if (offset == frame.size) return;
                const unsigned length = frame.data[offset++];
                if (length < 8 || length > PasswordBytes || length > frame.size - offset) return;
                std::memcpy(next.apPassword, frame.data + offset, length);
                offset += length;
            }
        } else if (next.mode == Mode::AccessPoint && !(next.flags & Flag::WifiSettings)) {
            std::memcpy(next.apPassword, frame.data + LegacyApPasswordOffset, LegacyApPasswordBytes);
        }
        if (!readStatusSignals(frame, offset, next.signals)) return;
        if (next.mode != Mode::AccessPoint) next.signals.apClients = 0;
        if (next.mode == Mode::Off || (next.mode == Mode::AccessPoint && !next.signals.apClients))
            next.signals.wifi = SignalUnavailable;
        if (!(next.flags & Flag::Ble)) next.signals.ble = SignalUnavailable;
        if (frame.size - offset > SsidBytes) return;
        std::memcpy(next.ssid, frame.data + offset, frame.size - offset);
        if (next.reported != status_.reported || next.buzzer.available != status_.buzzer.available ||
            ((next.flags ^ status_.flags) & ~Flag::FileRequest) || next.mode != status_.mode || next.ip != status_.ip ||
            next.idle != status_.idle || next.networks != status_.networks || next.wifiPower != status_.wifiPower ||
            next.developmentAvailable != status_.developmentAvailable || next.developmentEnabled != status_.developmentEnabled ||
            std::strcmp(next.ssid, status_.ssid) || std::strcmp(next.apPassword, status_.apPassword)) ++revision_;
        status_ = next;
        if (frame.command == Command::Status) buzzerAwaitingStatus_ = false;
        if (frame.command == Command::Hello && state_ == State::Starting) {
            state_ = State::On; notice_ = TextId::Count; ++revision_;
            dutySent_ = dutyAsked_ = 0; dutySupport_ = DutySupport::Unknown; // Maybe another module, or updated.
        }
        if (loadingNetworks_ && !(status_.flags & Flag::Scanning) && networkCount_ >= status_.networks) {
            loadingNetworks_ = false; ++revision_;
        }
        break;
    }
    case Command::Network:
        if (frame.size >= 4 && unsigned(frame.size - 4) <= SsidBytes && frame.data[1] == networkCount_ && networkCount_ < Networks) {
            auto &network = networks_[networkCount_++];
            network = {};
            network.secure = frame.data[2]; network.signal = int8_t(frame.data[3]);
            std::memcpy(network.ssid, frame.data + 4, frame.size - 4);
            if (networkCount_ >= status_.networks || networkCount_ == Networks) loadingNetworks_ = false;
            ++revision_;
        }
        break;
    case Command::Scan:
        loadingNetworks_ = true; networkCount_ = 0; status_.flags |= Flag::Scanning;
        statusAt_ = now; ++revision_;
        break;
    case Command::DevelopmentMode:
        statusAt_ = now; // Refresh the acknowledged value in both interfaces.
        break;
    case Command::Mode:
    case Command::Join:
        confirmedWifiMode_ = pendingWifiMode_;
        statusAt_ = now;
        notice_ = TextId::Count;
        ++revision_;
        break;
    case Command::Clock:
        if (frame.size == 5 && get32(frame.data + 1)) {
            utc_ = get32(frame.data + 1);
            utcAt_ = now;
            if (!autoClock) notice_ = TextId::MsgUtcSynchronized;
        } else if (!autoClock) notice_ = TextId::MsgWaitingForNetworkOrBrowserTime;
        if (!autoClock) ++revision_;
        break;
    case Command::Exchange: exchange(frame, 1, usb); break;
    case Command::Stream: exchange(frame, 2, usb); break;
    case Command::FileExchange:
        if (!fileRequest) fileReply_.size = 0;
        else {
            if (!fileReply_.size || fileReply_.data[0] != frame.data[1]) answerFileStorage(frame, fileReply_, now);
            fileAt_ = now; // Acknowledge within the same bounded capture window when time remains.
        }
        break;
    case Command::PrepareSwd:
        if (state_ == State::On && frame.size == 1) {
            launch(Command::EnterSwd, nullptr, 0, now);
        }
        break;
    default:
        notice_ = TextId::Count; statusAt_ = now; ++revision_; break;
    }
}

void Link::serviceStream(uint32_t now, InstrumentUsb &usb, scpi::Engine &engine) {
    if (session_ && !reject_ && usb.cdcOpen()) {
        usb.releaseCompanionSerial(); reject_ = true;
        inputAt_ = inputSize_ = 0;
    }
    if (!session_ || reject_) return;
    while (inputAt_ != inputSize_ && engine.feed(input_[inputAt_], now)) ++inputAt_;
    engine.poll(now);
    engine.refill();
    if (streaming() && credit_ && engine.available()) exchangeAt_ = now;
    // A command can reboot or power off through the shared backend. The ordinary controller
    // shutdown and recovery paths still own those operations.
}

// One transaction: the request (unless only its reply is still owed) and the FetchReply grant after
// it, the reply sampled right after them. EnterSwd alone: the module hands the lines over at once.
bool Link::transmit(bool withRequest, uint32_t now) {
    if (!uart_.begin()) return false;
    const bool grant = pending_ != Command::EnterSwd;
    uint8_t *area = uart_.area(Uart::capacity());
    unsigned bytes = 0;
    if (withRequest && pending_ == Command::Stream) bytes = unsigned(LongWire::encode(sequence_, Command::Stream, stream_, streamSize_, area));
    else if (withRequest) { std::memcpy(area, output_, outputSize_); bytes = outputSize_; }
    if (grant) {
        uint8_t fetch[Wire::Bytes];
        const auto size = Wire::encode({sequence_, Command::FetchReply}, fetch);
        std::memcpy(area + bytes, fetch, size);
        bytes += unsigned(size);
    }
    // The encoded bytes go to the end of the scratch, where send() expects them.
    std::memmove(uart_.area(bytes), area, bytes);
    ++statistics_.transactions;
    if (!uart_.send(bytes, grant)) return false;
    sentAt_ = now;
    peerMayBeFast_ |= uart_.baud() != Baud || (pending_ == Command::Link && ceiling_);
    return true;
}

void Link::serviceTransfer(uint32_t now, InstrumentUsb &usb) {
    Frame reply;
    auto result = Uart::Result::Idle;
    if (transferActive_) {
        result = uart_.poll(reply);
        if (result == Uart::Result::Busy) return;
        transferActive_ = false;
        if (result == Uart::Result::Fault || result == Uart::Result::PinConflict) {
            ++statistics_.faults;
            if (result == Uart::Result::PinConflict || pending_ == Command::EnterSwd) {
                finish(usb, State::Unavailable, TextId::MsgCompanionDmaError);
                return;
            }
        }
        if (result == Uart::Result::Interrupted) ++statistics_.interrupted; // The same transaction again.
        if (result == Uart::Result::Done) {
            if (pending_ == Command::EnterSwd) {
                finish(usb, State::Debug, TextId::MsgHandingLinesOverToSwd);
                deadline_ = now + 5000;
                return;
            }
            if (reply.size && reply.sequence == sequence_ && reply.command == pending_) {
                if (pending_ != Command::Link && !revertAfterSilence(now) && retry_.alternate()) settleSpeed();
                accept(reply, now, usb);
                return;
            }
        }
    }
    if (overtaken()) {
        // With the agreed speed in doubt Sleep starts at it, and its own retries alternate it with Baud.
        if (retry_.alternate()) uart_.speed(Speeds[retry_.alternate()]);
        pending_ = {};
        return;
    }
    if (revertAfterSilence(now)) {
        if (pending_ == Command::Link) {
            // A cached Link acknowledgement will not switch the module again. Use a new sequence.
            pending_ = {};
            return;
        }
        retry_.revert(now);
    } else if (result == Uart::Result::Done) {
        if (reply.size == 1 && reply.sequence == sequence_ && reply.command == Command::FetchReply &&
            reply.data[0] == uint8_t(Result::Invalid)) {
            notHeld(now);
            return;
        }
        ++statistics_.missed;
        missed(now);
    } else if (result == Uart::Result::Fault) {
        missed(now); // Keep the sequence and payload until the receiver acknowledges them.
    }
    if (retry_.expired(now)) { expire(now, usb); return; }
    if (!retry_.due(now)) return;
    transferActive_ = transmit(retry_.full(), now);
}
// The reply came at Baud: Link one step lower, or at the same speed again when it ends a verification
// (the module lagged; its "not held" answers were stale).
void Link::settleSpeed() {
    if (uart_.baud() == Baud) {
        ceiling_ = uint8_t(retry_.alternate() - (retry_.verifying() ? 0 : 1));
        speed_ = ceiling_ ? Speed::Untried : Speed::Refused;
    }
}

// The module holds no reply (Retry::notHeld): the request goes again where it answered; a Stream
// refused at Baud never arrived and waits for a lower speed; one refused again and again at an agreed
// speed is asked for at Baud once the module has returned there, its output kept meanwhile.
void Link::notHeld(uint32_t now) {
    ++statistics_.notHeld;
    speedStableSince_ = now;
    switch (retry_.notHeld(now)) {
    case Retry::Refusal::Park: park(); return;
    case Retry::Refusal::Verify: ++statistics_.verified; break;
    case Retry::Refusal::Again: ++statistics_.resent; break;
    }
    uart_.speed(Speeds[retry_.speed()]);
}
// Link from the speed the module answered at, one step below it (or below the one in doubt).
void Link::park() {
    const unsigned at = speedIndex(uart_.baud());
    const unsigned failedAt = at ? at : retry_.alternate();
    if (failedAt) ceiling_ = uint8_t(failedAt - 1);
    speed_ = ceiling_ || at ? Speed::Untried : Speed::Refused;
    parked_ = true;
    parkedAt_ = 0;
    pending_ = {};
    captureWindow_.release();
    ++statistics_.parked;
}

void Link::missed(uint32_t now) {
    const bool doubted = retry_.alternate();
    speedStableSince_ = now;
    retry_.missed(now);
    if (!doubted && retry_.alternate()) ++statistics_.fallbacks;
    if (retry_.full()) ++statistics_.resent;
    uart_.speed(Speeds[retry_.speed()]);
}

// No reply in time. Link: Baud stays. Stream: its output may or may not have reached the module and
// the input of its reply is gone, so the session closes. Periodic requests and BuzzerSetup can restart
// the link within the LinkRecovery budget. Other commands leave the module unavailable.
void Link::expire(uint32_t now, InstrumentUsb &usb) {
    if (pending_ != Command::Link && pending_ != Command::Stream) {
        const bool again = state_ == State::On ? recovery_.expired(autoClockPending_ ? Command::Status : pending_, now)
                         : state_ == State::Starting && pending_ == Command::Hello && recovery_.helloExpired(now);
        if (again) { restart(usb); return; }
        finish(usb, State::Unavailable, pending_ == Command::Sleep ? SleepUnconfirmed : TextId::MsgCompanionLinkTimedOut);
        return;
    }
    if (pending_ == Command::Stream) abortSession(usb);
    uart_.speed(Baud);
    ceiling_ = pending_ == Command::Link || !retry_.alternate() ? 0 : uint8_t(retry_.alternate() - 1);
    speed_ = ceiling_ ? Speed::Untried : Speed::Refused;
    pending_ = {};
    releaseStream();
    captureWindow_.release();
    statusAt_ = now;
}
// The module stopped answering (LinkRecovery): the menu's restart. finish() releases the SCPI session
// and drops the request unsent; the wake pulse and Hello go at Baud, and Link agrees the speed again.
void Link::restart(InstrumentUsb &usb) {
    finish(usb, State::Off);
    begin();
}
// The next request carries the reject flag, which ends the module's session (its client sees the
// connection close and can connect again); the engine drops what it had for that session.
void Link::abortSession(InstrumentUsb &usb) {
    if (!session_ || reject_) return;
    usb.releaseCompanionSerial();
    reject_ = true;
    inputAt_ = inputSize_ = 0;
    ++statistics_.aborted;
}

#ifdef OPENOSC_GD32H737
void Link::retime(uint32_t timerHz) {
    uart_.timerClock(timerHz);
    if (state_ != State::On) return;
    // Re-evaluate the fastest exact rate. For an incompatible current
    // rate, wait for the module's silence timeout before the next Link.
    ceiling_ = PreferredSpeed;
    best_ = 0;
    speed_ = Speed::Untried;
    if (!uart_.supports(uart_.baud())) peerMayBeFast_ = true;
}
#endif

void Link::poll(uint32_t now, bool busWindow, InstrumentUsb &usb, scpi::Engine &engine) {
    queueBeeperDuty();
    pollWire(now, busWindow, usb, engine);
    // The parser can start a capture and revoke a transfer just armed. Keep it after the UART.
    if (state_ == State::On) serviceStream(now, usb, engine);
}

void Link::pollWire(uint32_t now, bool busWindow, InstrumentUsb &usb, scpi::Engine &engine) {
    // Rebase regularly so the captured clock remains valid across the 32-bit uptime wrap.
    if (clockDue(now)) {
        const uint32_t elapsed = uint32_t(now - utcAt_) / 1000;
        utc_ += elapsed; utcAt_ += elapsed * 1000;
    }
    if (state_ == State::Debug) {
        if (deadline_ && uart_.probeOwnsClock()) {
            deadline_ = 0;
            notice_ = TextId::MsgSwdActiveOnWiFiBluetooth;
            ++revision_;
        } else if (deadline_ && int32_t(now - deadline_) >= 0) {
            deadline_ = 0;
            finish(usb, State::Unavailable, TextId::MsgSwdHandoffTimedOut);
        }
        return;
    }
    if (!engaged()) return;
    if (powerOff_ && int32_t(now - powerOffBy_) >= 0) { finish(usb, State::Unavailable, SleepUnconfirmed); return; }
    if (busBlocked_ == busWindow) {
        busBlocked_ = !busWindow;
        if (busBlocked_) blockedAt_ = now;
        else if (pending_ != Command{}) retry_.pause(now - blockedAt_);
    }
    const bool waiting = captureWaitStarved(now);
    if (waitingForCapture_ != waiting) {
        waitingForCapture_ = waiting;
        ++revision_;
    }
    if (!busWindow) return;
    captureWindow_.service(now);
    if (pulsing_) {
        if (uart_.waking()) {
            if (int32_t(now - deadline_) < 0) return;
            uart_.wake(false);
        }
        // Capture may already have lowered PA14. Retry only a pulse that ended too soon.
        wakePending_ = int32_t(uart_.wakeChangedAt() - deadline_) < 0;
        if (!wakePending_) {
            deadline_ = uart_.wakeChangedAt() + WakeSettleMs;
            captureWindow_.release();
        }
        pulsing_ = false;
        // A power off still sends Sleep: the module may have been awake before the pulse.
        if (state_ == State::Stopping && !powerOff_) { finish(usb, State::Off, TextId::MsgCompanionOff); return; }
    }
    if (wakePending_) {
        wakePending_ = false;
        if (state_ == State::Stopping && !powerOff_) { finish(usb, State::Off); return; }
        if (!uart_.open()) { finish(usb, State::Unavailable, TextId::MsgCompanionPinsOrClockUnavailable); return; }
        uart_.wake(true);
        pulsing_ = true;
        deadline_ = uart_.wakeChangedAt() + WakePulseMs;
        return;
    }
    if (pending_ != Command{}) {
        serviceTransfer(now, usb);
        // A restart's wake pulse comes first, on the next pass.
        if (pending_ != Command{} || state_ == State::Debug || !engaged() || wakePending_ || inputAt_ != inputSize_) return;
    }
    revertAfterSilence(now);
#ifdef OPENOSC_GD32H737
    if (speed_ == Speed::Untried && peerMayBeFast_ && !uart_.supports(uart_.baud())) return;
#endif
    if (state_ == State::Starting) {
        if (int32_t(now - deadline_) >= 0) launch(Command::Hello, reinterpret_cast<const uint8_t *>("OSC1"), 4, now);
    } else if (state_ == State::Stopping) launch(stopCommand_, nullptr, 0, now);
    else if (speed_ == Speed::Untried) {
        speed_ = Speed::Refused; // Until the module agrees.
        while (ceiling_ && !uart_.supports(Speeds[ceiling_])) --ceiling_;
        if (ceiling_ || uart_.baud() != Baud) { // Down to Baud too, from an agreed speed.
            const uint8_t request[] = {LinkVersion, ceiling_};
            launch(Command::Link, request, sizeof request, now);
        }
    } else if (ceiling_ < best_ && uint32_t(now - speedStableSince_) >= SpeedBackMs) {
        ++ceiling_;
        speedStableSince_ = now; // A refused promotion also waits before another attempt.
        speed_ = Speed::Untried;
    } else if (queuedCommand_) {
        launch(queued_.command, queued_.data, queued_.size, now); queuedCommand_ = false;
        std::memset(queued_.data, 0, sizeof queued_.data);
    } else if (int32_t(now - statusAt_) >= 0) {
        const uint8_t flags = (touched_ ? UserActivity : 0) | IncludeDevelopment | IncludeScpiSession | IncludeSignalLevels |
                              IncludeBuzzer | IncludeBuzzerHold |
                              (Uart::debugAllowed() ? ReadoutUnprotected : 0) |
                              ((status_.flags & Flag::WifiSettings) ? IncludeWifiSettings : 0);
        launch(Command::Status, &flags, 1, now); statusAt_ = now + 550; touched_ = false;
    } else if (loadingNetworks_ && !(status_.flags & Flag::Scanning) && networkCount_ < status_.networks && networkCount_ < Networks) {
        const uint8_t index = networkCount_;
        launch(Command::Network, &index, 1, now);
    } else if (fileDue(now) && (preferFiles_ || !exchangeDue(now))) {
        launch(Command::FileExchange, fileReply_.data, fileReply_.size, now);
        fileAt_ = now + 8;
        preferFiles_ = false;
    } else if (autoClockDue(now)) {
        autoClockAt_ = now;
        launch(Command::Clock, nullptr, 0, now, true);
    } else if (exchangeDue(now)) {
        preferFiles_ = true;
        const uint8_t allowance = uint8_t(inputAt_ == inputSize_ ? Stream : 0);
        const unsigned payload = streaming() ? streamCapacity(Uart::capacityAt(uart_.baud())) : 0;
        const unsigned parkedBytes = parked_ ? unsigned(streamSize_) - StreamHead - parkedAt_ : 0;
        if (parked_ && payload && parkedBytes <= payload - StreamHead && parkedBytes <= credit_) {
            // Replay under a new sequence once the remaining output fits the wire and the receiver.
            parked_ = false;
            std::memmove(stream_ + StreamHead, stream_ + StreamHead + parkedAt_, parkedBytes);
            streamSize_ = uint16_t(StreamHead + parkedBytes);
            stream_[0] = session_; stream_[1] = std::min<uint8_t>(allowance, StreamInput);
            launch(Command::Stream, nullptr, 0, now);
            ++statistics_.streams;
            exchangeAt_ = now;
            return;
        }
        if (payload && !stream_) stream_ = static_cast<uint8_t *>(lv_malloc(streamCapacity(Uart::capacity())));
        if (payload && !parked_ && stream_) {
            stream_[0] = session_; stream_[1] = std::min<uint8_t>(allowance, StreamInput); stream_[2] = 0;
            unsigned bytes = 0;
            if (credit_ && engine.available()) bytes = engine.readBurst(stream_ + StreamHead, std::min<unsigned>(payload - StreamHead, credit_));
            streamSize_ = uint16_t(StreamHead + bytes);
            launch(Command::Stream, nullptr, 0, now);
            ++statistics_.streams;
            statistics_.streamBytes += bytes;
            // More waiting and room for it: the next one at once; otherwise the usual pace.
            exchangeAt_ = now + (bytes && engine.available() && credit_ > bytes ? 0u : 8u);
            return;
        }
        uint8_t request[Payload]{session_, allowance, uint8_t(reject_)};
        unsigned bytes = 0;
        if (parked_ && (reject_ || !session_)) { parked_ = false; releaseStream(); }
        if (parked_) { // The parked output first, in Exchange-sized parts while it won't fit a Stream.
            bytes = std::min<unsigned>({parkedBytes, Stream, credit_});
            std::memcpy(request + 3, stream_ + StreamHead + parkedAt_, bytes);
            parkedAt_ = uint16_t(parkedAt_ + bytes);
            if (StreamHead + parkedAt_ == streamSize_) { parked_ = false; releaseStream(); }
        } else if (session_ && !reject_ && credit_ && engine.available()) bytes = engine.read(request + 3, std::min<unsigned>(Stream, credit_));
        statistics_.exchangeBytes += bytes;
        launch(Command::Exchange, request, bytes + 3, now);
        exchangeAt_ = now + (session_ ? 8u : 100u);
    }
}
}
#endif
