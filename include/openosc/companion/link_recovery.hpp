#pragma once
#include "openosc/companion/protocol.hpp"

namespace openosc::companion {
// The link's restarts after the module stopped answering ordinary traffic (GitHub #363). A Status,
// Exchange or BuzzerSetup that expires while the link is On restarts it as the Wireless Module menu would: the SCPI
// session is released without sending the request again, the wake pulse and Hello go at Baud (where
// the module returns by itself, SpeedRevertMs), Hello closes the module's bridge session, and Link
// agrees the speed again. Other commands, and an expiry with no restarts left, end the link as before.
// A Hello that expires during a restart uses the next one. The restarts come back once the link has
// answered for StableMs after the last of them, or when the user starts the link.
class LinkRecovery {
public:
    static constexpr unsigned Attempts = 3;
    static constexpr uint32_t StableMs = 30000;
    // An ordinary request expired in On: true when the link restarts.
    bool expired(Command command, uint32_t now) {
        return (command == Command::Status || command == Command::Exchange || command == Command::BuzzerSetup) && restart(now);
    }
    // Hello expired while starting: true when the link restarts again.
    bool helloExpired(uint32_t now) { return restarting_ && restart(now); }
    // A reply while On.
    void replied(uint32_t now) {
        restarting_ = false;
        if (used_ && uint32_t(now - restartedAt_) >= StableMs) used_ = 0;
    }
    bool restarting() const { return restarting_; }
    unsigned used() const { return used_; }
private:
    bool restart(uint32_t now) {
        if (used_ >= Attempts) { restarting_ = false; return false; }
        ++used_;
        restartedAt_ = now;
        restarting_ = true;
        return true;
    }
    uint32_t restartedAt_ = 0;
    unsigned used_ = 0;
    bool restarting_ = false;
};
}
