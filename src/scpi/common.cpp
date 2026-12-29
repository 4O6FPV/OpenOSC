#include "openosc/scpi/engine.hpp"
#include "openosc/data/decimal.hpp"
#include "openosc/platform/input.hpp"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>

namespace openosc::scpi {
namespace {
bool buzzerValue(const char *&next, const char *end, uint16_t &value) {
    while (next != end && (*next == ' ' || *next == '\t')) ++next;
    const auto parsed = std::from_chars(next, end, value);
    if (parsed.ec != std::errc{}) return false;
    next = parsed.ptr;
    while (next != end && (*next == ' ' || *next == '\t')) ++next;
    return true;
}

int parseBuzzer(const char *next, companion::BuzzerNote (&notes)[companion::MaxBuzzerNotes], size_t &count) {
    if (!*next) return -109;
    const char *end = next + std::strlen(next);
    for (;;) {
        if (count == companion::MaxBuzzerNotes) return -222;
        auto &note = notes[count];
        if (!buzzerValue(next, end, note.frequencyHz) || next == end || *next++ != ',' ||
            !buzzerValue(next, end, note.durationMs)) return -104;
        if (!companion::validBuzzerNote(note)) return -222;
        ++count;
        if (next == end) return 0;
        if (*next++ != ',' || next == end) return -104;
    }
}
}

const char *Engine::profileModel() const { return meterProfile() ? "XDM1041" : "DS1052"; }
void Engine::identify() {
    const auto board = backend_.instrumentFeatures().model;
    const char *model = board && *board && !backend_.legacyIdentity() ? board : profileModel();
    reply("OpenOSC,%s,%s,%s", model, backend_.serial(), backend_.version());
}
bool Engine::common(const Command &c) {
    const auto match = [&](const char *pattern) { return Header::matches(c.header, pattern); };
    if (match("*IDN")) {
        if (!c.query || *c.argument) error(-108, c.query);
        else identify();
    } else if (match("SYSTem:PROFile")) { // The profile the unprefixed commands follow (GitHub #551).
        if (!c.query || *c.argument) error(-108, c.query);
        else reply("%s", profileModel());
    } else if (match("*CLS")) { if (c.query || *c.argument) error(-108, c.query); else errors_.clear(); }
    else if (match("*OPC") || match("*WAI")) {
        if (*c.argument || (match("*WAI") && c.query)) error(-108,c.query);
        else {
            completion_ = match("*WAI") ? Completion::Wait : c.query ? Completion::Query : Completion::Event;
            const uint32_t sweep = scopeRuns() ? backend_.scopeRequest().timebaseNs/100000 : 0;
            deadline_ = now_ + std::max<uint32_t>({10000,sweep+2000,backend_.operationTimeoutMs()});
        }
    }
    else if (match("*ESR")) { if (c.query) reply("%u", errors_.readEvent()); else error(-109); }
    else if (match("*STB")) { if (c.query) reply("%u", statusByte()); else error(-109); }
    else if (match("*ESE") || match("*SRE")) {
        auto &target = match("*ESE") ? ese_ : sre_;
        if (c.query) reply("%u", target);
        else { double value; if (argument(c, value)) { if (value < 0 || value > 255 || value != unsigned(value)) error(-222); else target = unsigned(value); } }
    } else if (match("SYSTem:ERRor") || match("SYSTem:ERRor:NEXT")) {
        if (!c.query) error(-109); else { const auto code = errors_.pop(); reply("%d,\"%s\"", code, ErrorQueue::message(code)); }
    } else if (match("SYSTem:VERSion")) { if (c.query) reply("1999.0"); else error(-109); }
    else if (match("SYSTem:REMote")) {
        if (c.query) reply("%u", backend_.remote());
        else { bool value; if (boolean(c, value) && !backend_.remote(value)) error(-221); }
    } else if (match("SYSTem:PERFormance")) {
        PerformanceSnapshot p;
        if (!c.query || *c.argument) error(-108,c.query);
        else if (!backend_.performance(p)) error(-230,true);
        else {
            char elapsed[24], ui[24];
            Decimal::integer(p.elapsedCycles,elapsed,sizeof elapsed); Decimal::integer(p.uiCycles,ui,sizeof ui);
            reply("%lu,%lu,%lu,%lu,%lu,%s,%s",static_cast<unsigned long>(p.uptimeMs),static_cast<unsigned long>(p.coreHz),
                static_cast<unsigned long>(p.captures),static_cast<unsigned long>(p.projections),
                static_cast<unsigned long>(p.flushes),elapsed,ui);
        }
    } else if (match("SYSTem:WIRE:STATus")) {
        char text[16 * 11]; // Each uint32_t field needs at most ten digits and a comma or terminator.
        if (!c.query || *c.argument) error(-108, c.query);
        else if (!backend_.wirelessStatus(text, sizeof text)) error(-241, true);
        else reply("%s", text);
    } else if (match("SYSTem:WIRE:RSSI")) {
        if (!c.query || *c.argument) error(-108, c.query);
        else {
            const auto signal = backend_.wirelessSignals();
            const auto format = [](int dbm, char (&out)[8]) -> const char * {
                if (!companion::signalValid(dbm)) return "NAN";
                std::snprintf(out, sizeof out, "%d", dbm);
                return out;
            };
            char wifi[8], ble[8];
            reply("%s,%s,%u", format(signal.wifi, wifi), format(signal.ble, ble), unsigned(signal.apClients));
        }
    } else if (match("SYSTem:WIRE:BUZZer")) {
        if (c.query) {
            const auto status = backend_.wirelessBuzzerStatus();
            reply("%u,%u", unsigned(status.available), unsigned(status.playing));
        } else {
            companion::BuzzerNote notes[companion::MaxBuzzerNotes];
            size_t count = 0;
            if (const int code = parseBuzzer(c.argument, notes, count)) error(code);
            else if (!backend_.wirelessBuzzer(notes, count)) error(-221);
        }
    } else if (match("SYSTem:WIRE:BUZZer:STOP")) {
        if (c.query || *c.argument) error(-108, c.query);
        else if (!backend_.wirelessBuzzer(nullptr, 0)) error(-221);
    } else if (match("SYSTem:MEMory")) {
        // valid,total,used,peak,free,largest_free,fragmentation_pct (bytes): the GUI heap, walked once
        // per query. Without one (headless, display not initialized): 0 and NAN, nothing invented.
        MemorySnapshot m;
        if (!c.query || *c.argument) error(-108,c.query);
        else if (!backend_.memory(m)) reply("0,NAN,NAN,NAN,NAN,NAN,NAN");
        else reply("1,%lu,%lu,%lu,%lu,%lu,%u",static_cast<unsigned long>(m.total),static_cast<unsigned long>(m.used),
                   static_cast<unsigned long>(m.peak),static_cast<unsigned long>(m.free),
                   static_cast<unsigned long>(m.largestFree),unsigned(m.fragmentationPct));
    } else if (match("DISPlay:DATA") || match("HCOPy:DATA")) {
        if (!c.query || *c.argument) error(-108,c.query);
        else if (endScreen(), !(screenTicket_ = backend_.screenCapture())) error(-200,true);
        else {
            char count[16]; std::snprintf(count,sizeof count,"%lu",(unsigned long)ScreenBytes);
            reply("#%u%s",unsigned(std::strlen(count)),count);
            screenBinary_ = true; screenAt_ = 0;
        }
    } else if (match("SYSTem:KEY")) {
        // SYSTem:KEY <name>[,<ms>]: a panel key held for ms (default 100) through the real input path; MODE,
        // like the key, may reconnect USB (the reply is lost) and REL held past the power-off hold setting
        // powers the device off.
        static constexpr struct { const char *name; uint32_t key; } keys[] = {
            {"F1",Keypad::F1},{"F2",Keypad::F2},{"F3",Keypad::F3},{"F4",Keypad::F4},{"MENU",Keypad::Menu},
            {"UP",Keypad::Up},{"DOWN",Keypad::Down},{"LEFT",Keypad::Left},{"RIGHT",Keypad::Right},
#if !defined(OPENOSC_LITE)
            {"HOLD+MODE",Keypad::HoldSave | Keypad::Mode},
#endif
            {"MODE",Keypad::Mode},{"HOLD",Keypad::HoldSave},{"AUTO",Keypad::AutoRange},{"REL",Keypad::Relative}};
        if (c.query) error(-108,true);
        else if (!*c.argument) error(-109);
        else {
            const char *comma = std::strchr(c.argument, ',');
            size_t size = comma ? size_t(comma - c.argument) : std::strlen(c.argument);
            while (size && (c.argument[size - 1] == ' ' || c.argument[size - 1] == '\t')) --size;
            char name[16]; size = std::min(size, sizeof name - 1); // A longer one matches no key anyway.
            std::memcpy(name, c.argument, size); name[size] = 0;
            size_t index = 0;
            while (index < sizeof keys / sizeof *keys && !Header::word(name, keys[index].name)) ++index;
            double ms = 100;
            if (index == sizeof keys / sizeof *keys) error(-224);
            else if (comma && !Header::number(comma + 1, ms)) error(-104);
            else if (ms < Backend::KeyMinMs || ms > Backend::KeyMaxMs || ms != unsigned(ms)) error(-222);
            else if (!backend_.pressKey(keys[index].key, unsigned(ms))) error(-221);
        }
    } else if (match("SYSTem:STALl")) {
        char text[ReplyBytes - 1]; // Whole entries that fit the reply (StallLog::text).
        if (!c.query || *c.argument) error(-108,c.query);
        else { backend_.stalls(text,sizeof text); reply("%s",text); }
    } else if (match("SYSTem:BOOT")) { // ms at start,mounted,settings,guard,clocks,data,display,view,frame,crc,nor,disk,fat.
        char text[Backend::BootTextBytes];
        if (!c.query || *c.argument) error(-108,c.query);
        else { backend_.bootTimes(text,sizeof text); reply("%s",text); }
    } else if (match("SYSTem:CALibration:FACTory")) {
        // valid,identity_crc,gainword1,gainword2,factory_scale1,factory_scale2: the record alone (docs/SCPI.md).
        Backend::FactoryCalibration f;
        if (!c.query || *c.argument) error(-108,c.query);
        else if (!backend_.factoryCalibration(f)) error(-230,true);
        else reply("%u,%u,%u,%u,%u,%u",unsigned(f.valid),unsigned(f.identity),unsigned(f.gainWord[0]),unsigned(f.gainWord[1]),
                   unsigned(f.scale[0]),unsigned(f.scale[1]));
    } else if (match("SYSTem:CALibration:ZERO")) { // HARDware | SOFTware: the menu's zero, no confirmation.
        if (c.query) {
            if (const char *zero=backend_.calibrationZero()) reply("%s",zero);
            else error(-230,true);
        } else if (!*c.argument) error(-109);
        else if (Header::word(c.argument,"HARDware")) { if (const int e=backend_.calibrate(Backend::Calibration::HardwareZero)) error(e); }
        else if (Header::word(c.argument,"SOFTware")) { if (const int e=backend_.calibrate(Backend::Calibration::SoftwareZero)) error(e); }
        else error(-224);
    } else if (match("SYSTem:CALibration:GAIN")) { // <ch>,<V/div at the input>,<reference V at the tip>
        // Both forms address the same input range. Only a calibration start takes a reference.
        const unsigned expected=c.query ? 2 : 3;
        double value[3]={};
        unsigned fields=1;
        for (const char *p=c.argument;*p;++p) fields+=*p==',';
        int problem=fields<expected ? -109 : fields>expected ? -108 : 0;
        const char *at=c.argument;
        for (unsigned i=0;i<expected && !problem;++i) {
            const char *comma=std::strchr(at,',');
            size_t n=comma ? size_t(comma-at) : std::strlen(at);
            const char *next=comma ? comma+1 : at+n;
            while (n && (at[n-1]==' ' || at[n-1]=='\t')) --n; // Spaces around a comma are allowed.
            char field[sizeof c.argument]; std::memcpy(field,at,n); field[n]=0;
            if (!field[std::strspn(field," \t")]) problem=-109;
            else if (!Header::number(field,value[i],i ? Header::Unit::Voltage : Header::Unit::Scalar)) problem=-104;
            at=next;
        }
        unsigned range=0;
        if (problem) error(int16_t(problem),c.query);
        else if ((value[0]!=1 && value[0]!=2) || !voltageRange(value[1]*1000,range)) error(-222,c.query);
        else {
            const unsigned channel=unsigned(value[0])-1;
            if (c.query) {
                Backend::CalibrationGain gain;
                char text[16]; // Eight decimal places preserve the stored float over 0.8 to 1.25.
                if (!backend_.calibrationGain(channel,range,gain) || !Decimal::fixed(gain.factor,8,text,sizeof text)) error(-230,true);
                else reply("%s,%u",text,unsigned(gain.enabled));
            } else if (const int e=backend_.calibrate(Backend::Calibration::Gain,channel,range,value[2])) error(e);
        }
    } else if (match("SYSTem:CALibration:GAIN:PROCeed")) { // The reference is on the tip (WAIT).
        if (c.query || *c.argument) error(-108,c.query);
        else if (!backend_.calibrationProceed()) error(-221);
    } else if (match("SYSTem:CALibration:GAIN:SAVE")) { // Keep the reviewed gain (REVIEW).
        if (c.query || *c.argument) error(-108,c.query);
        else if (!backend_.calibrationSave()) error(-221);
    } else if (match("SYSTem:CALibration:INTerleave")) { // Interleave offset: CH1 alone, interleaving, Auto.
        if (c.query || *c.argument) error(-108,c.query);
        else if (const int e=backend_.calibrate(Backend::Calibration::Interleave)) error(e);
    } else if (match("SYSTem:CALibration:ABORt")) {
        if (c.query || *c.argument) error(-108,c.query);
        else backend_.calibrationAbort();
    } else if (match("SYSTem:CALibration:STATe")) { // kind,state,result,percent,run[,value,value,value]
        Backend::CalibrationStatus st;
        if (!c.query || *c.argument) error(-108,c.query);
        else if (!backend_.calibrationStatus(st)) error(-230,true);
        else {
            char values[3][20] = {};
            for (unsigned i=0;i<st.values && i<3;++i) {
                values[i][0]=',';
                if (!Decimal::number(st.value[i],values[i]+1,sizeof values[i]-1,6)) std::strcpy(values[i]+1,"NAN"); // As WAV:DATA? and MEAS?.
            }
            reply("%s,%s,%s,%u,%lu%s%s%s",st.kind,st.state,st.result,st.percent,(unsigned long)st.run,values[0],values[1],values[2]);
        }
    } else if (match("SYSTem:CALibration:FACTory:FORMat")) {
        // active_boot_policy,resolved_format (docs/SCPI.md).
        Backend::FactoryRecordReading f;
        if (!c.query || *c.argument) error(-108,c.query);
        else if (!backend_.factoryRecordFormat(f)) error(-230,true);
        else reply("%s,%s",f.policy,f.format);
    } else if (match("SYSTem:CLOCk:MODE")) {
        if (c.query) { if (*c.argument) error(-108,true); else reply("%lu", static_cast<unsigned long>(backend_.coreMhz())); }
        else {
            double value;
            if (argument(c, value)) {
                if (value <= 0 || value > 1000 || value != unsigned(value)) error(-224);
                else {
                    // As apply(): this session's kept record does not hold back the change.
                    if (unsigned(value) != backend_.coreMhz()) { backend_.releaseFrame(); preambleChannels_ = 0; }
                    if (const int code = backend_.coreMhz(unsigned(value))) error(code);
                }
            }
        }
    } else if (match("SYSTem:MODE")) {
        // The MODE screen; a different measurement reconnects USB and keeps wireless SCPI open.
        static constexpr const char *names[] = {"SCOP","DMM","GEN"}, *words[] = {"SCOPe","DMM","GENerator"};
        static_assert(sizeof names / sizeof *names == InstrumentModeCount);
        if (c.query) reply("%s", names[unsigned(backend_.screen())]);
        else {
            unsigned mode = 0;
            while (mode < InstrumentModeCount && !Header::word(c.argument, words[mode])) ++mode;
            if (mode == InstrumentModeCount) error(*c.argument ? -224 : -109);
            else if (!backend_.screen(MeasurementMode(mode))) error(-221);
        }
    } else if (match("SYSTem:PARallel")) {
        // Scope, DMM and generator together (off by default). On: this profile stays (SYST:PROF?, the unprefixed
        // commands) until it is off; off: the profile follows the measurement again, a different one ends
        // the USB session as SYST:MODE does.
        if (c.query) reply("%u", unsigned(backend_.parallel()));
        else {
            bool value;
            if (boolean(c, value) && value != backend_.parallel()) {
                if (!backend_.parallel(value)) error(-221);
                else followParallel();
            }
        }
    } else if (match("SYSTem:RECovery")) {
        if (c.query || *c.argument) error(-108,c.query);
        else if (!backend_.recovery()) error(-221);
    } else if (match("SYSTem:RECovery:INSTall")) {
        if (c.query) { // Read-only: may this session install, and does the Recovery in flash install on request.
            reply("%u,%u", unsigned(usbSession()), unsigned(backend_.recoveryInstalls()));
            return true;
        }
        // "<name>": the image in /openosc/UPDATE that Recovery installs and starts with no key pressed.
        char name[Backend::UploadNameBytes];
        const char *text = c.argument;
        int code = !usbSession() ? -203 : Header::quoted(text, name, sizeof name);
        if (!code && *text) code = -108;
        if (!code) code = backend_.recoveryInstall(name);
        if (code) error(int16_t(code));
    } else return false;
    return true;
}
} // namespace openosc::scpi
