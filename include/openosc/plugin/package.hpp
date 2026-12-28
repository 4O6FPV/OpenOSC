#pragma once
#include "openosc/plugin/manifest.hpp"
#include "openosc/update/crc32.hpp"
#include "ff.h"

namespace openosc::plugin {
// The start of an .OPL file (abi.h, OscPackageHeader and its parameter records), without its module.
struct Package {
    static constexpr size_t MaximumHeader = OSC_PACKAGE_HEADER_BYTES + OSC_BLOCK_PARAMS * OSC_PACKAGE_PARAM_BYTES;
    Manifest manifest{};
    uint32_t wasmBytes = 0, crc = 0; // crc: as stored.
    uint32_t headerBytes() const { return OSC_PACKAGE_HEADER_BYTES + manifest.paramCount * OSC_PACKAGE_PARAM_BYTES; }
    // The first `bytes` (MaximumHeader, or a shorter file whole) of a file of `fileBytes`: every field but
    // the checksum, which covers the module too. nullptr when it can be used, else why not.
    const char *parse(const uint8_t *data, size_t bytes, uint32_t fileBytes);
};
// One .OPL file read a slice at a time: the header into its own buffer, the module straight into the
// interpreter's. Nothing of it runs. storage::openReaders counts it while it is open, so nobody
// deletes or replaces the file under it.
class PackageFile {
public:
    enum class Step : uint8_t { More, Done, Failed };
    static constexpr uint32_t SliceBytes = 2048; // Well under a millisecond of NOR reading, as the AWG files.
    PackageFile() = default;
    ~PackageFile() { close(); }
    PackageFile(const PackageFile &) = delete;
    PackageFile &operator=(const PackageFile &) = delete;
    bool open(const char *path);
    // `module`: OSC_MAX_WASM_BYTES. Done: package() and the module are complete and the checksum is right.
    // The file is closed after Done and Failed.
    Step read(uint8_t *module);
    void close();
    bool reading() const { return open_; }
    const Package &package() const { return package_; }
    const char *error() const { return error_; } // Of the last open() or read() that failed.

private:
    Step fail(const char *reason) { close(); error_ = reason; return Step::Failed; }
    FIL file_{};
    Package package_;
    Crc32 crc_;
    uint8_t header_[Package::MaximumHeader];
    uint32_t at_ = 0; // Of the module.
    const char *error_ = "";
    bool open_ = false, parsed_ = false;
};
} // namespace openosc::plugin
