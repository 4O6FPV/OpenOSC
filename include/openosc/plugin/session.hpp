#pragma once
#include "openosc/plugin/manifest.hpp"
#include "openosc/plugin/stream.hpp"

namespace openosc {
class DataAccess;
class Filesystem;
namespace plugin {
class Extension;
// The one plugin of the application (docs/PLUGINS.md): the list of /openosc/PLUGINS, the selected file read
// and checked, and the module run on what the instrument measures.
//
// Everything slow is a slice a service() call: the directory, the file, the module's next block. Reading a
// file never runs it. enable() instantiates the bytes that were checked, and only the application calls it,
// for a local confirmation or the matching startup choice. A failed start is never retried in this boot.
// A module gets copies and its result is checked before it shows here: it never changes a measurement,
// the capture or an output.
class Session {
public:
    static constexpr unsigned Files = 32, NameBytes = 64, Parameters = 12, Readouts = 2;
    static constexpr unsigned Width = 160, Height = 120; // pixels(): rows of RGB332.
    static Session &instance();
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    void init(); // Before the first service(): clears the memory the startup code leaves alone.
    // Once after init(). True schedules a lookup and verified load in service(), with permissions off.
    bool boot(Filesystem &fs, bool skip);
    bool starting() const;
    const char *startupName() const; // Empty if no choice is saved.
    bool startsSelected() const;
    bool setStartup(bool enabled); // Only after a physical confirmation. Enabling needs a running plugin.
#ifdef OPENOSC_GD32H737
    // The display lends a frame between refreshes. Return it only after closing the browser and the module.
    void attach(uint16_t *frame);
    bool release();
#endif

    // The plugins on the screen, the list and the selected file's card: browse() starts reading the list (again
    // too), closeBrowser() closes every file and gives up a reading under way. An enabled module goes on.
    void browse(Filesystem &fs);
    void closeBrowser();
    bool browsing() const;  // Between browse() and closeBrowser().
    unsigned count() const; // Sorted by name, once the directory is read.
    bool truncated() const; // More files, or longer names, than the list holds.
    const char *filename(unsigned index) const; // "" outside the list.
    // Reads the file. The module that ran is stopped and its result goes: ask the user before.
    void select(unsigned index);
    unsigned selected() const; // Files: none.
    bool reading() const;      // The directory or a file is being read: service() does it.

    // The checked file, from its last byte read until another select(). nullptr: none. A run uses up the bytes
    // read, so the file is read again after it (reading(), only between browse() and closeBrowser()): the
    // same one keeps its settings; one that is gone, damaged or changed is let go with an error() and read
    // again by select() alone, so enable() starts only the module that manifest() has shown.
    const Manifest *manifest() const;
    double param(unsigned index) const;
    void setParam(unsigned index, double value); // Within the manifest's limits. The result is made again.
    bool saveProfile(); // The user's explicit request on the card. Never persists permissions.

    bool enable();  // False: error(). Refused while reading().
    void disable(); // The module and its result go. The file stays selected.
    bool active() const;
    // One bounded piece of work, from the main loop's own pass (Runtime): one call of the module at most. Also
    // with the list open.
    void service(DataAccess &data, uint32_t now);
    // A job is under way and its next call can follow at once: a caller with time left in its pass may repeat
    // service() while this is true. False between jobs, so the application acts on each result first.
    bool working() const;

    // Why the last action, file or call failed; "" when none did. An error in a module stops it.
    const char *error() const;
    // The module's own line about its last result, or what the session waits for. English, printable ASCII.
    const char *status() const;
    // Changes with anything above or below: a view compares it before it draws again.
    uint32_t revision() const;
    // Called after each accepted DMM packet, including multiple packets in one poll. No guest calls here.
    static void meterPacket(DataAccess &data, uint32_t now);

    // The scalar profile: a finite value in the manifest's unit, for the reading now on the DMM's digits.
    bool hasValue() const;
    double value() const;
    // The Scope profile: the last complete picture (Width x Height) and up to Readouts numbers of its record.
    const uint8_t *pixels() const; // nullptr: none yet.
    // Attach the exclusive trace history only while the foreground picture is open. nullptr releases it.
    void stream(DataAccess &data, uint8_t *history);
    StreamFrame frame() const;
    uint32_t record() const;       // The sequence of the record this result is of. 0: that is still being made.
    unsigned readouts() const;
    const char *readoutLabel(unsigned index) const;
    const char *readoutUnit(unsigned index) const;
    double readout(unsigned index) const;          // NaN: the module has none for this record.
    unsigned readoutDecimals(unsigned index) const; // Decimal places to show.
    // The AWG profile: the checked table (codes 0..4095). The application loads it when the user asks.
    unsigned awgCount() const; // 0: none.
    const uint16_t *awgCodes() const;
    uint32_t awgRate() const;  // Samples a second the module suggests, unchecked. 0: the rate in force.

    // What a Scope module of ABI 0.2 may have beside the record, each if its manifest()->features ask for it.
    // Everything but the channel is off until the application sets it on the running module, and goes with it.
    //
    // The user lets the module's requests through. The session applies none: takeActions() gives the OSC_ACTION_*
    // of the last job done, once, and no further job starts before they are taken.
    void arm(bool enabled);
    bool armed() const;
    uint32_t takeActions();
    bool tick() const; // The last job done was an idle call: its result is of no record.
    Extension *extension() const;
    void cursors(uint32_t first, uint32_t second);
    void key(uint32_t code = 3);        // The user's key for the module: the next job's first call has it.
    // The reference trace's envelope, Width codes each, copied; nullptr: none. Of the channel in force.
    void reference(const uint8_t *low, const uint8_t *high);
    // The channel a Scope module works on: the package's, or for ABI 0.2 the user's own choice. Another one
    // drops the result and the reference. disable() keeps it, as the settings.
    uint8_t channel() const; // OSC_SOURCE_*. 0: no manifest().
    void channel(uint8_t source);

private:
    Session() = default;
};
} // namespace plugin
} // namespace openosc
