#include "openosc/companion/link.hpp"
#include "openosc/i18n/utf8.hpp"
#include "openosc/i18n/text.hpp"
#include "openosc/companion/wifi_power.hpp"
#include "openosc/companion/wireless_glyph.hpp"
#include "openosc/ui/editors/text_keyboard.hpp"
#if defined(__arm__)
#include "openosc/application/controller.hpp"
#include "openosc/companion/file_storage.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/usb/instrument_usb.hpp"
#include <algorithm>
#include <cstdio>
#include <iterator>
#include <new>

namespace openosc {
namespace {
using companion::Command;
using companion::Flag;
using companion::Link;
using companion::Mode;
using ui::PropertyKind;

constexpr Mode WifiModes[] = {Mode::Off, Mode::AccessPoint, Mode::Station};

void signalValue(int8_t dbm, char *out, size_t size) {
    const auto quality = companion::signalQuality(dbm);
    if (quality == companion::SignalQuality::Unavailable) {
        i18n::copy(out, size, TextId::NotAvailable);
        return;
    }
    using T = TextId;
    static constexpr T names[] = {T::Count, T::CompanionSignalGood, T::CompanionSignalFair, T::CompanionSignalWeak};
    i18n::format<T::CompanionSignalValue>(out, size, i18n::Integer(dbm), tr(names[unsigned(quality)]));
}

// Settings > Wireless Module (GitHub #201 menu map): power, Wi-Fi and the address first, the rest in
// groups. Scan and Password are the network search's own pages.
class CompanionRows final : public ui::PropertyList {
public:
    enum class Page { Main, WifiOptions, Bluetooth, Time, Beeper, Development, Scan, Password };
    enum Row { Power, WirelessSwd, Wifi, TxPower, WifiSignal, Networks, Tcp, Ble, BleSignal, Idle, Sync, Zone, Utc, Local,
               Network, Address, ApPassword, Pin, Development, GroupWifi, GroupBle, GroupTime, GroupDevelopment,
               GroupBeeper, BeeperPitch, BeeperDuty, BeeperTest, RowCount };

    const char *title() const override {
        static constexpr TextId titles[] = {TextId::MsgWirelessModule, TextId::CompanionWifiOptionsTitle, TextId::CompanionBluetoothTitle,
                                            TextId::CompanionTimeTitle, TextId::CompanionBeeperTitle, TextId::CompanionDevelopmentTitle,
                                            TextId::MsgWiFiNetworks, TextId::MsgWiFiPassword};
        return tr(titles[unsigned(page)]);
    }
    const char *notice() const override {
        if (page == Page::Scan) return link().scanning() ? tr(TextId::MsgScanning) : tr(TextId::MsgSelectANetwork);
        if (link().notice()) return link().notice();
        return link().state() == Link::State::On ? nullptr : tr(TextId::MsgDisconnectSwdDebuggerBeforeEnabling);
    }
    bool listed() const { return page != Page::Scan && page != Page::Password; } // A page of rows below.
    unsigned count() const override {
        if (listed()) { unsigned n; rows(page, n); return n; }
        return page == Page::Scan ? 1 + link().networkCount() : 0U; // The password: the keyboard (ApplicationView::keyboard).
    }
    // What a shown row of the page in front is (RowCount past its last).
    Row item(unsigned index) const {
        unsigned n;
        const Row *list = rows(page, n);
        return list && index < n ? list[index] : RowCount;
    }
    // Where `row` is shown on `on` (0 when it is not there).
    unsigned index(Row row, Page on = Page::Main) const {
        unsigned n;
        const Row *list = rows(on, n);
        for (unsigned i = 0; list && i < n; ++i) if (list[i] == row) return i;
        return 0;
    }
    // The page a group row opens (Main for any other row).
    static Page opens(Row row) {
        return row == GroupWifi ? Page::WifiOptions : row == GroupBle ? Page::Bluetooth : row == GroupTime ? Page::Time
             : row == GroupBeeper ? Page::Beeper : row == GroupDevelopment ? Page::Development : Page::Main;
    }
    static Row group(Page page) {
        return page == Page::WifiOptions ? GroupWifi : page == Page::Bluetooth ? GroupBle : page == Page::Time ? GroupTime
             : page == Page::Beeper ? GroupBeeper : GroupDevelopment;
    }
    // Beeper (GitHub #730): the duty is the module's; one that does not know BuzzerSetup needs an update.
    static bool dutyUnknown() {
        return link().state() == Link::State::On &&
               (!link().beeperDutySupported() || (link().status().reported && !link().buzzerStatus().available));
    }
    PropertyKind kind(unsigned row) const override {
        if (page == Page::Scan) return PropertyKind::Action;
        const auto item = this->item(row);
        if (opens(item) != Page::Main) return PropertyKind::Page; // A group: open also with the module off.
        if (item == Power) return PropertyKind::Action;
        if (item == BeeperPitch) return PropertyKind::Choice; // Settings of the instrument: also with the module off.
        if (item == BeeperDuty) return dutyUnknown() ? PropertyKind::Info : PropertyKind::Choice;
        if (link().state() != Link::State::On && item != Utc && item != Zone && item != Local) return PropertyKind::Info;
        switch (item) {
        case Wifi: case Idle: case Zone: return PropertyKind::Choice;
        case TxPower: return link().status().wifiPower ? PropertyKind::Choice : PropertyKind::Info;
        case Development: return link().status().developmentAvailable ? PropertyKind::Toggle : PropertyKind::Info;
        case Tcp: case Ble: return PropertyKind::Toggle;
        case BeeperTest: return link().buzzerStatus().available ? PropertyKind::Action : PropertyKind::Info;
        case WirelessSwd: case Networks: case Sync: return PropertyKind::Action;
        default: return PropertyKind::Info;
        }
    }
    TextId nameId(unsigned row) const override {
        using T = TextId;
        static constexpr T names[] = {T::CompanionPower, T::CompanionWirelessSwd, T::CompanionWifiMode, T::CompanionTxPower,
            T::CompanionWifiSignal, T::CompanionFindNetworks, T::CompanionWifiScpi, T::CompanionBluetooth,
            T::CompanionBleSignal, T::CompanionSleepIdle, T::CompanionSyncTime, T::CompanionTimeZone,
            T::CompanionUtc, T::CompanionLocalTime, T::CompanionNetwork, T::CompanionAddress, T::CompanionApPassword, T::CompanionBlePin,
            T::CompanionDevelopment, T::CompanionWifiOptions, T::CompanionBluetoothGroup, T::CompanionTime, T::CompanionDevelopmentGroup,
            T::CompanionBeeperGroup, T::CompanionBeeperPitch, T::Duty, T::CompanionBeeperTest};
        static_assert(sizeof names / sizeof *names == RowCount);
        if (listed()) {
            const auto item = this->item(row);
            if (item == RowCount) return T::Count;
            return item == WifiSignal && link().status().mode == Mode::AccessPoint ? T::CompanionApSignal : names[item];
        }
        return page == Page::Scan && !row ? T::MsgScanAgain : T::Count; // A network's own name: name().
    }
    void name(unsigned row, char *out, size_t size) const override {
        const auto *n = page == Page::Scan && row ? link().network(row - 1) : nullptr;
        if (n) utf8::copy(out, size, n->ssid);
        else PropertyList::name(row, out, size);
    }
    void value(unsigned row, char *out, size_t size) const override {
        if (size) out[0] = '\0';
        if (page == Page::Scan) {
            if (const auto *n = row ? link().network(row - 1) : nullptr)
                i18n::format<TextId::CompanionNetworkSignal>(out, size, tr(n->secure ? TextId::CompanionSecured : TextId::CompanionOpen),
                                                             i18n::Integer(n->signal));
            return;
        }
        const auto &status = link().status();
        const auto item = this->item(row);
        if (item == Power) {
            static constexpr TextId states[] = {TextId::Off, TextId::CompanionStarting, TextId::On, TextId::CompanionStopping,
                                                TextId::CompanionNoReply, TextId::CompanionSwd};
            i18n::copy(out, size, link().waitingForCapture() ? TextId::CompanionWaitingCapture : states[unsigned(link().state()) % 6]);
        } else if (item == Zone) {
            companion::TimeZone::format(link().zone(), out, size);
        } else if (item == BeeperPitch || item == BeeperDuty) {
            if (item == BeeperDuty && dutyUnknown()) i18n::copy(out, size, TextId::CompanionUpdateEsp);
            else PropertyList::value(row, out, size);
        } else if (item == Utc || item == Local) {
            const uint32_t seconds = item == Utc ? link().time(now) : link().localTime(now);
            if (seconds) std::snprintf(out, size, "%02lu:%02lu:%02lu", (unsigned long)(seconds / 3600 % 24),
                                      (unsigned long)(seconds / 60 % 60), (unsigned long)(seconds % 60));
            else i18n::copy(out, size, TextId::CompanionUnsynced);
        } else if (item == WifiSignal || item == BleSignal) {
            const auto signals = link().signals();
            signalValue(item == WifiSignal ? signals.wifi : signals.ble, out, size);
        } else if (link().state() == Link::State::On || link().state() == Link::State::Debug) {
            switch (item) {
            case Network: std::snprintf(out, size, "%s", status.ssid); break;
            case Address:
                if (status.ip) std::snprintf(out, size, "%u.%u.%u.%u", unsigned(status.ip >> 24),
                    unsigned(status.ip >> 16 & 255), unsigned(status.ip >> 8 & 255), unsigned(status.ip & 255));
                else i18n::copy(out, size, status.flags & Flag::Joining ? TextId::CompanionConnecting : TextId::CompanionOffline);
                break;
            case ApPassword: std::snprintf(out, size, "%s", status.apPassword); break;
            case TxPower:
                if (!(status.flags & Flag::WifiSettings)) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case Development:
                if (!status.developmentAvailable) i18n::copy(out, size, TextId::CompanionUpdateEsp);
                else PropertyList::value(row, out, size);
                break;
            case Pin:
                if (status.flags & Flag::Ble) std::snprintf(out, size, "%06lu", (unsigned long)status.pin);
                break;
            default: PropertyList::value(row, out, size); break;
            }
        }
    }
    unsigned options(unsigned row) const override {
        if (!listed()) return 0;
        const auto item = this->item(row);
        if (item == Zone) return companion::TimeZone::Count; // A setting of the instrument: also with the module off.
        if (item == BeeperPitch) return companion::Beeper::PitchCount;
        if (item == BeeperDuty) return dutyUnknown() ? 0 : companion::Beeper::DutyCount;
        if (link().state() != Link::State::On) return 0;
        if (item == TxPower) return link().status().wifiPower ? companion::WifiPowerCount : 0;
        if (item == Development) return link().status().developmentAvailable ? 2 : 0;
        return item == Wifi ? std::size(WifiModes) : item == Idle ? std::size(companion::IdleMinutes) : item == Tcp || item == Ble ? 2 : 0;
    }
    unsigned option(unsigned row) const override {
        const auto &status = link().status();
        const auto item = this->item(row);
        if (item == Zone) { const unsigned zone = companion::TimeZone::index(link().zone()); return zone < companion::TimeZone::Count ? zone : companion::TimeZone::Utc; }
        if (item == BeeperPitch) return companion::Beeper::pitchIndex(link().beeperHz());
        if (item == BeeperDuty) return companion::Beeper::dutyIndex(link().beeperDuty());
        if (item == Wifi) return unsigned(std::find(std::begin(WifiModes), std::end(WifiModes), status.mode) - std::begin(WifiModes));
        if (item == TxPower) return companion::wifiPowerIndex(status.wifiPower);
        if (item == Ble) return bool(status.flags & Flag::Ble);
        if (item == Tcp) return bool(status.flags & Flag::Tcp);
        if (item == Development) return status.developmentEnabled;
        if (item == Idle) for (unsigned i = 0; i < options(row); ++i) if (companion::IdleMinutes[i] == status.idle) return i;
        return 0;
    }
    void optionName(unsigned row, unsigned index, char *out, size_t size) const override {
        const auto item = this->item(row);
        if (item == Zone) {
            if (index < companion::TimeZone::Count) companion::TimeZone::format(companion::TimeZone::Offsets[index], out, size);
            else if (size) out[0] = '\0';
        } else if (item == BeeperPitch) {
            std::snprintf(out, size, "%u Hz", unsigned(companion::Beeper::pitchAt(index)));
        } else if (item == BeeperDuty && index < companion::Beeper::DutyCount) {
            std::snprintf(out, size, "%u %%", unsigned(companion::Beeper::Duties[index]));
        } else if (item == Wifi) {
            static constexpr TextId modes[] = {TextId::Off, TextId::CompanionStation, TextId::CompanionAccessPoint};
            i18n::copy(out, size, index < std::size(WifiModes) ? modes[unsigned(WifiModes[index]) % 3] : TextId::Count);
        } else if (item == TxPower && index < companion::WifiPowerCount) {
            std::snprintf(out, size, "%s dBm", companion::WifiPowerLevels[index].dbm);
        } else if (item == Idle && index < options(row)) {
            if (!index) i18n::copy(out, size, TextId::CompanionNever);
            else std::snprintf(out, size, "%u min", unsigned(companion::IdleMinutes[index]));
        } else i18n::copy(out, size, index ? TextId::On : TextId::Off);
    }
    bool choose(unsigned row, unsigned index) override {
        if (index >= options(row)) return false;
        switch (item(row)) {
        case Zone: link().zone(companion::TimeZone::Offsets[index]); return true; // Saved by companionKeys().
        case BeeperPitch: link().beeper(companion::Beeper::pitchAt(index), link().beeperDuty()); return true; // Also saved there.
        case BeeperDuty: link().beeper(link().beeperHz(), companion::Beeper::Duties[index]); return true;
        case Wifi: return link().set(Command::Mode, uint8_t(WifiModes[index]));
        case Idle: return link().set(Command::Idle, companion::IdleMinutes[index]);
        case TxPower: return link().set(Command::WifiPower, companion::WifiPowerLevels[index].quarters);
        case Tcp: return link().set(Command::Tcp, index);
        case Ble: return link().set(Command::Bluetooth, index);
        case Development: return showDevelopment_ && link().set(Command::DevelopmentMode, index);
        default: return false;
        }
    }
    void clearPassword() { keyboard.begin(companion::PasswordBytes); }
    static Link &link() { return companion::link(); }
    uint32_t now = 0;
    Page page = Page::Main;
    unsigned chosenNetwork = 0;
    unsigned rendered = 0;
    ui::TextKeyboard keyboard;

private:
    // Each page's rows in order; Development and its group only where the firmware allows them.
    const Row *rows(Page shown, unsigned &n) const {
        static constexpr Row main[] = {Power, Wifi, Address, Networks, Network, GroupWifi, GroupBle, GroupTime, GroupBeeper, Idle, GroupDevelopment};
        static constexpr Row wifi[] = {WifiSignal, TxPower, Tcp, ApPassword};
        static constexpr Row ble[] = {Ble, BleSignal, Pin};
        static constexpr Row time[] = {Sync, Zone, Local, Utc};
        static constexpr Row development[] = {Development, WirelessSwd};
        // The pitch is that of the meter's own tones (diode tones, DMM QC check): the ZT703S's.
#if OPENOSC_BOARD == 703
        static constexpr Row beeper[] = {BeeperPitch, BeeperDuty, BeeperTest};
#else
        static constexpr Row beeper[] = {BeeperDuty, BeeperTest};
#endif
        switch (shown) {
        case Page::Main: n = std::size(main) - (showDevelopment_ ? 0U : 1U); return main;
        case Page::WifiOptions: n = std::size(wifi); return wifi;
        case Page::Bluetooth: n = std::size(ble); return ble;
        case Page::Time: n = std::size(time); return time;
        case Page::Beeper: n = std::size(beeper); return beeper;
        case Page::Development: n = showDevelopment_ ? std::size(development) : 0U; return development;
        default: n = 0; return nullptr;
        }
    }
    const bool showDevelopment_ = companion::Uart::debugAllowed();
};
CompanionRows &rows() {
    alignas(CompanionRows) static uint8_t storage[sizeof(CompanionRows)];
    static auto *menu = new (storage) CompanionRows;
    return *menu;
}
void show(ApplicationView &view, CompanionRows &menu, const ui::PropertyNavigator &navigator) {
    if (menu.page != CompanionRows::Page::Password) { view.properties(menu, navigator); return; }
    const auto *network = companion::link().network(menu.chosenNetwork);
    view.keyboard(TextId::MsgWiFiPassword, network ? network->ssid : "", menu.keyboard);
}
}

void ApplicationController::openCompanion() {
    auto &menu = rows();
    menu.page = CompanionRows::Page::Main;
    menu.clearPassword();
    menu.now = Board::milliseconds();
    menu.rendered = companion::link().revision();
    state_.settingsOpen = false;
    openPanel(Panel::Companion, menu);
}
void ApplicationController::companionKeys(uint32_t keys, uint32_t now) {
    using Menu = CompanionRows;
    using Page = Menu::Page;
    using Outcome = ui::PropertyNavigator::Outcome;
    if (!keys) return;
    auto &link = companion::link();
    link.activity();
    auto &menu = rows();
    if (menu.page == Page::Password) {
        using Typed = ui::TextKeyboard::Outcome;
        const auto typed = menu.keyboard.keys(keys);
        if (typed == Typed::Back) {
            menu.clearPassword();
            menu.page = Page::Scan;
            navigator_.reset(menu.chosenNetwork + 1);
        } else if (typed == Typed::Done) {
            if (menu.keyboard.length() < 8) {
                view_.notify(Tooltip::Unavailable, tr(TextId::MsgUseAtLeast8Characters), now);
                return;
            }
            if (!link.join(menu.chosenNetwork, menu.keyboard.text())) {
                view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
                return;
            }
            companionRestoreMode_ = 0xFF;
            menu.clearPassword();
            menu.page = Page::Main;
            navigator_.reset(menu.index(Menu::Networks));
        } else if (typed == Typed::None) return;
        show(view_, menu, navigator_);
        return;
    }
    const auto result = navigator_.keys(keys, menu);
    if (result == Outcome::Changed && prefs_.utcOffsetQuarters != link.zone()) { // Time zone: kept with the settings.
        prefs_.utcOffsetQuarters = link.zone();
        changed(now);
    }
    if (result == Outcome::Changed) { // Beeper (GitHub #730): kept with the settings too.
        const uint8_t pitch = companion::Beeper::storedPitch(link.beeperHz()), duty = companion::Beeper::storedDuty(link.beeperDuty());
        if (pitch != prefs_.scope.beeperPitch || duty != prefs_.scope.beeperDuty) {
            prefs_.scope.beeperPitch = pitch;
            prefs_.scope.beeperDuty = duty;
            changed(now);
        }
    }
    if (result == Outcome::Changed && menu.item(navigator_.row()) == Menu::Wifi)
        companionRestoreMode_ = 0xFF;
    if (result == Outcome::Back) {
        menu.clearPassword();
        if (menu.page == Page::Main) { returnToSettings(); return; }
        // A group back to its row on the first page; the network list to Find Wi-Fi networks.
        const auto row = menu.page == Page::Scan ? Menu::Networks : Menu::group(menu.page);
        menu.page = Page::Main;
        navigator_.reset(menu.index(row));
    } else if (result == Outcome::Open) { // A group's own page, on its first row.
        menu.page = Menu::opens(menu.item(navigator_.row()));
        navigator_.reset();
    } else if (result == Outcome::Activate) {
        const unsigned row = navigator_.row();
        bool accepted = true;
        if (menu.listed()) {
            const auto item = menu.item(row);
            if (item == Menu::Power) {
                if (link.active() && link.status().developmentEnabled) {
                    view_.notify(Tooltip::Unavailable, tr(TextId::MsgDevelopmentModeKeepsPowerOn), now);
                    return;
                }
                const bool wantOn = !link.active();
                accepted = wantOn ? link.start() : link.stop();
                if (accepted) {
                    companionRestoreMode_ = wantOn ? prefs_.companionWifiMode() : 0xFF;
                    rememberCompanionPowerOn_ = wantOn;
                    if (!wantOn && prefs_.companionPower()) { prefs_.setCompanionPower(false); changed(now); }
                }
            }
            if (item == Menu::WirelessSwd) accepted = link.request(Command::PrepareSwd);
            if (item == Menu::BeeperTest) accepted = link.testBeeper(); // Once a changed duty has reached the module.
            if (item == Menu::Networks) {
                accepted = link.request(Command::Scan);
                if (accepted) { menu.page = Page::Scan; navigator_.reset(); }
            }
            if (item == Menu::Sync) accepted = link.request(Command::Clock);
        } else if (menu.page == Page::Scan) {
            if (!row) accepted = link.request(Command::Scan);
            else if (const auto *network = link.network(row - 1)) {
                menu.chosenNetwork = row - 1;
                if (network->secure) {
                    menu.clearPassword(); menu.page = Page::Password; navigator_.reset();
                } else {
                    accepted = link.join(menu.chosenNetwork, "");
                    if (accepted) {
                        companionRestoreMode_ = 0xFF;
                        menu.page = Page::Main;
                        navigator_.reset(menu.index(Menu::Networks));
                    }
                }
            }
        }
        if (!accepted) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    } else if (result == Outcome::Refused) view_.notify(Tooltip::Unavailable, tr(TextId::MsgCompanionCommandUnavailable), now);
    show(view_, menu, navigator_);
}
// The keyboard's keys: F1 shift, F2 symbols, F3 delete, F4 back.
bool ApplicationController::companionSoftKeys(ui::SoftKeys &keys) const {
    const auto &menu = rows();
    if (menu.page != CompanionRows::Page::Password) return false;
    using Layer = ui::TextKeyboard::Layer;
    keys.keys[0] = {menu.keyboard.layer() == Layer::Upper ? "abc" : "ABC", "", true};
    keys.keys[1] = {menu.keyboard.layer() == Layer::Symbols ? "abc" : "#+=", "", true};
    keys.keys[2] = {TextId::CompanionDeleteLast, "", menu.keyboard.length() != 0};
    keys.keys[3] = {TextId::Back, "", true};
    return true;
}
void ApplicationController::serviceCompanion(uint32_t now, scpi::Engine &engine) {
    auto &link = companion::link();
    if (companionRestore_) { // Boot restore: raise the Wireless Module back to the power it was left at.
        companionRestore_ = false;
        if (shutdown_ != Shutdown::None || recoveryPending_ || link.state() != Link::State::Off || !link.start())
            companionRestoreMode_ = 0xFF;
    }
    // The status bar's glyph: Wi-Fi's state, once a module is known to be fitted.
    view_.wireless(companion::wirelessGlyph(prefs_.companionInstalled(), link.state(), link.status()));
    if (panel_ != Panel::Companion && !link.needsService(now)) return;
    const bool storageReady = uiReady_ && fs_.mounted() && shutdown_ == Shutdown::None && !recoveryPending_;
    companion::serviceFileStorage(now, storageReady, storageReady && !shots_.busy() &&
#if defined(OPENOSC_LITE)
        !imageReader_.busy() && panel_ != Panel::Images &&
#else
        !data_.scopeRecording() && !data_.meterLogger().active() && !data_.meterSession().active() &&
        !imageReader_.busy() && panel_ != Panel::Images && !capturesBrowsing() && !recorder_ && !sessionsBrowsing() && !awgFiles_ && !pluginsBrowsing() &&
#endif
        !upload_.open()); // An SCPI firmware upload owns its .TMP and the name it replaces in /openosc/UPDATE.
    now = Board::milliseconds(); // Storage work can precede the first wire poll of a reserved window.
    if (shutdown_ == Shutdown::PowerOff) link.powerOff(now);
    else if (shutdown_ != Shutdown::None || recoveryPending_) link.stop(true);
    auto &menu = rows();
    const auto previous = link.time(menu.now);
    link.poll(now, link.engaged() && data_.companionWindow(link.state() == companion::Link::State::Stopping,
                                                         link.captureWaitStarved(now)), *usb_, engine);
    const auto state = link.state();
    const bool manualWakeFailed = rememberCompanionPowerOn_ && state == Link::State::Unavailable;
    if (rememberCompanionPowerOn_ && state != Link::State::Starting) {
        rememberCompanionPowerOn_ = false;
        if (state == Link::State::On && !prefs_.companionPower()) { prefs_.setCompanionPower(true); changed(now); }
    }
    Mode confirmed;
    if (link.takeConfirmedWifiMode(confirmed) && prefs_.companionWifiMode() != uint8_t(confirmed)) {
        prefs_.setCompanionWifiMode(uint8_t(confirmed));
        changed(now);
    }
    if (state == Link::State::Unavailable || state == Link::State::Off) companionRestoreMode_ = 0xFF;
    { // A background wake can miss a module while it is updating or running the SWD probe.
        if (state == companion::Link::State::On) companionAnswered_ = true;
        const bool fitted = companionAnswered_ || (!manualWakeFailed && prefs_.companionInstalled());
        if (fitted != prefs_.companionInstalled()) { prefs_.setCompanionInstalled(fitted); changed(now); }
    }
    if (companionRestoreMode_ != 0xFF && state == Link::State::On && link.status().reported) {
        // An already awake module (for example after a wireless SWD install) keeps its active network.
        if (link.status().developmentEnabled || link.status().mode != Mode::Off ||
            companionRestoreMode_ == uint8_t(Mode::Off) || link.set(Command::Mode, companionRestoreMode_))
            companionRestoreMode_ = 0xFF; // If the request slot is busy, try again on the next pass.
    }
    const auto utc = link.time(now);
    const bool nextSecond = utc ? utc != previous :
        link.state() == companion::Link::State::On && now / 1000 != menu.now / 1000;
    menu.now = now;
    if (panel_ != Panel::Companion && menu.keyboard.length()) menu.clearPassword();
    if (panel_ == Panel::Companion && (menu.rendered != link.revision() ||
        (nextSecond && menu.listed() && navigator_.mode() == ui::PropertyNavigator::Mode::Browse))) {
        if (navigator_.row() >= menu.count()) navigator_.reset();
        menu.rendered = link.revision();
        show(view_, menu, navigator_);
    }
}
}
#endif
