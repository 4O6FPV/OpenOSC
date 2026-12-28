#pragma once
#include "openosc/companion/beeper.hpp"
#include "openosc/companion/buzzer.hpp"
#include "openosc/companion/capture_window.hpp"
#include "openosc/companion/link_recovery.hpp"
#include "openosc/companion/protocol.hpp"
#include "openosc/companion/retry.hpp"
#include "openosc/companion/time_zone.hpp"
#include "openosc/companion/uart.hpp"
#include "openosc/i18n/text_id.hpp"

namespace openosc {
class InstrumentUsb;
namespace scpi { class Engine; }
namespace companion {
class Link {
public:
    enum class State { Off, Starting, On, Stopping, Unavailable, Debug };
    struct Network { char ssid[SsidBytes + 1]; int8_t signal; bool secure; };
    struct Status {
        Mode mode = Mode::Off;
        uint8_t flags = 0, idle = 0, networks = 0, wifiPower = 0;
        bool developmentAvailable = false, developmentEnabled = false, scpiSession = false, reported = false;
        uint32_t ip = 0, pin = 0;
        SignalLevels signals;
        BuzzerStatus buzzer;
        char ssid[SsidBytes + 1]{}, apPassword[PasswordBytes + 1]{};
    };
#ifdef OPENOSC_GD32H737
    bool clockBusy() const { return state_ == State::Stopping || transferActive_ || pending_ != Command{}; }
    void retime(uint32_t timerHz);
#endif
    bool start();
    bool stop(bool releaseForRestart = false);
    // The instrument powers off, and the module may keep a supply of its own (GitHub #779). Sleep, or ReleaseLink
    // in Development Mode, goes ahead of a request still without its reply and is repeated until its own, for a
    // bounded time. Called on every pass until stopped().
    void powerOff(uint32_t now);
    // The module is owed no Sleep or ReleaseLink: it has answered, its time is up, or there is no link.
    bool stopped() const { return !active() && state_ != State::Stopping; }
    bool request(Command command, const uint8_t *data = nullptr, size_t size = 0);
    bool set(Command command, uint8_t value) { return request(command, &value, 1); }
    bool join(unsigned network, const char *password);
    bool takeConfirmedWifiMode(Mode &mode);
    // Automatic tones use replace = false to wait for any current melody.
    bool playBuzzer(const BuzzerNote *notes, size_t count, bool replace = true);
    bool holdBuzzer(const BuzzerNote *note);
    // Settings > Wireless Module > Beeper (GitHub #730, Preferences): the pitch of the instrument's own
    // tones (scaled() gives a DefaultHz note at it) and the module's duty, sent once the link is up
    // (BuzzerSetup) and again on a change.
    void beeper(uint16_t hz, uint8_t duty);
    uint16_t beeperHz() const { return beeperHz_; }
    uint8_t beeperDuty() const { return beeperDuty_; }
    BuzzerNote scaled(BuzzerNote note) const { return Beeper::scaled(note, beeperHz_); }
    // False once the module answered that it does not know BuzzerSetup (it needs an update).
    bool beeperDutySupported() const { return dutySupport_ != DutySupport::No; }
    // Beeper > Test beep: a pattern at the pitch, after any duty change has reached the module.
    bool testBeeper();
    void activity() { touched_ = true; }
    void poll(uint32_t now, bool busWindow, InstrumentUsb &usb, scpi::Engine &engine);
    bool deferCapture(uint32_t now);
    bool captureWaitStarved(uint32_t now) const;
    State state() const { return state_; }
    const Status &status() const { return status_; }
    SignalLevels signals() const { return state_ == State::On ? status_.signals : SignalLevels{}; }
    BuzzerStatus buzzerStatus() const { return state_ == State::On ? status_.buzzer : BuzzerStatus{}; }
    const Network *network(unsigned index) const { return index < networkCount_ ? networks_ + index : nullptr; }
    unsigned networkCount() const { return networkCount_; }
    bool scanning() const { return loadingNetworks_ || (status_.flags & Flag::Scanning); }
    uint32_t time(uint32_t now) const; // UTC seconds; 0: not synchronized.
    // The time zone's offset from UTC in quarter hours (Preferences::utcOffsetQuarters); applied by localTime().
    void zone(int8_t quarters) { if (quarters != zone_) { zone_ = quarters; ++revision_; } }
    int8_t zone() const { return zone_; }
    uint32_t localTime(uint32_t now) const { return TimeZone::local(time(now), zone_); }
    unsigned revision() const { return revision_; }
    // The notice in the language in force when it is read (a language change applies to it); null: none.
    const char *notice() const;
    bool waitingForCapture() const { return waitingForCapture_; }
    bool active() const { return state_ == State::On || state_ == State::Starting; }
    bool engaged() const { return state_ != State::Off && state_ != State::Unavailable; }
    bool needsService(uint32_t now) const { return engaged() || clockDue(now); }
    // Link counters since the instrument started.
    struct Statistics {
        uint32_t transactions = 0, replies = 0, missed = 0, interrupted = 0, faults = 0;
        uint32_t streams = 0, streamBytes = 0, exchangeBytes = 0, inputBytes = 0, fallbacks = 0;
        // Requests sent again, sessions closed over an unresolved Stream, "not held" answers, Streams
        // kept for a lower speed, Streams asked for again at Baud after repeated "not held".
        uint32_t resent = 0, aborted = 0, notHeld = 0, parked = 0, verified = 0;
    };
    const Statistics &statistics() const { return statistics_; }
    unsigned baud() const { return uart_.baud(); }
private:
    enum class Speed : uint8_t { Untried, Fast, Refused };
    enum class DutySupport : uint8_t { Unknown, Yes, No };
    void queueBeeperDuty();
    static constexpr uint8_t NoWifiMode = 0xff;
    // The Speeds[] index Link asks for first (4 Mbaud: CLKP 64 MHz makes 4 ticks a sample); a module
    // that refuses it is asked for the next lower one.
    static constexpr uint8_t PreferredSpeed = 4;
    // Stream payload a transaction carries: its long frame and the grant after it fill the scratch.
    static unsigned streamCapacity(unsigned wireCapacity);
    bool exchangeDue(uint32_t now) const;
    bool fileDue(uint32_t now) const;
    bool autoClockDue(uint32_t now) const;
    bool workDue(uint32_t now) const;
    bool begin();
    void restart(InstrumentUsb &usb);
    void pollWire(uint32_t now, bool busWindow, InstrumentUsb &usb, scpi::Engine &engine);
    bool clockDue(uint32_t now) const { return utc_ && uint32_t(now - utcAt_) >= 3600000u; }
    void launch(Command command, const uint8_t *data, unsigned size, uint32_t now, bool autoClock = false);
    void finish(InstrumentUsb &usb, State next, i18n::TextId notice = i18n::TextId::Count);
    void accept(const Frame &frame, uint32_t now, InstrumentUsb &usb);
    void exchange(const Frame &frame, unsigned creditBytes, InstrumentUsb &usb);
    bool transmit(bool withRequest, uint32_t now);
    bool streaming() const;
    void releaseStream();
    void serviceStream(uint32_t now, InstrumentUsb &usb, scpi::Engine &engine);
    void serviceTransfer(uint32_t now, InstrumentUsb &usb);
    bool overtaken() const; // By a power off's Sleep: the request in flight is given up.
    void missed(uint32_t now);
    bool revertAfterSilence(uint32_t now);
    void expire(uint32_t now, InstrumentUsb &usb);
    // The speed the module answered at after the agreed one was in doubt: kept, or Baud and the next
    // Link one step lower.
    void settleSpeed();
    void abortSession(InstrumentUsb &usb);
    void notHeld(uint32_t now);
    void park();
    Uart uart_;
    CaptureWindow captureWindow_;
    LinkRecovery recovery_;
    Status status_;
    Network networks_[Networks]{};
    Frame queued_{}, fileReply_{};
    uint32_t fileAt_ = 0;
    bool preferFiles_ = true;
    uint8_t output_[Wire::Bytes]{}, input_[Stream]{};
    State state_ = State::Off;
    Command pending_{}, stopCommand_ = Command::Sleep;
    i18n::TextId notice_ = i18n::TextId::Count; // Count: no notice.
    uint32_t deadline_ = 0, blockedAt_ = 0, statusAt_ = 0, exchangeAt_ = 0, utc_ = 0, utcAt_ = 0;
    uint32_t autoClockAt_ = 0;
    unsigned revision_ = 0, outputSize_ = 0, networkCount_ = 0;
    uint8_t sequence_ = 0, session_ = 0, inputSize_ = 0, inputAt_ = 0;
    uint8_t pendingWifiMode_ = NoWifiMode, confirmedWifiMode_ = NoWifiMode;
    int8_t zone_ = 0;
    uint8_t ceiling_ = PreferredSpeed; // The Speeds[] index the next Link asks for at most.
    uint8_t best_ = 0;                 // The fastest the module agreed to since the start.
    uint32_t speedStableSince_ = 0, sentAt_ = 0;
    uint32_t powerOffBy_ = 0; // While powerOff_: the link ends then, answered or not.
    Retry retry_;
    uint16_t credit_ = 0;
    // A Stream request until its reply: head and output, from the GUI heap while a session streams.
    uint8_t *stream_ = nullptr;
    uint16_t streamSize_ = 0;
    // A Stream the module never received (it said so), until a speed carries it: from stream_, its
    // output from parkedAt_ when Exchanges carry it at Baud.
    uint16_t parkedAt_ = 0;
    bool parked_ = false;
    Speed speed_ = Speed::Untried;
    Statistics statistics_;
    bool pulsing_ = false, wakePending_ = false, waitingForCapture_ = false;
    bool busBlocked_ = false, transferActive_ = false;
    bool peerMayBeFast_ = false;
    bool loadingNetworks_ = false, queuedCommand_ = false, reject_ = false, touched_ = false;
    bool autoClockPending_ = false, powerOff_ = false;
    bool buzzerAwaitingStatus_ = false;
    uint16_t beeperHz_ = Beeper::DefaultHz;
    // The duty wanted, the one the module confirmed (0: none since the link started), the one asked for.
    uint8_t beeperDuty_ = Beeper::DefaultDuty, dutySent_ = 0, dutyAsked_ = 0;
    DutySupport dutySupport_ = DutySupport::Unknown;
    bool beeperTest_ = false;
};
Link &link();
}
}
