#if OPENOSC_PLUGINS
#include "openosc/plugin/package.hpp"
#include "openosc/plugin/text.hpp"
#include "openosc/storage/open_readers.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace openosc::plugin {
namespace {
bool identifier(const char *id) { // A checked text: ends with a NUL.
    for (; *id; ++id)
        if (!((*id >= 'a' && *id <= 'z') || (*id >= '0' && *id <= '9') || *id == '.' || *id == '_' || *id == '-')) return false;
    return true;
}
// A package text: at least one character, zeros to the end of the field.
template <size_t N> bool packed(const char (&field)[N]) {
    if (!field[0] || !text(field)) return false;
    return std::all_of(field + std::strlen(field), field + N, [](char c) { return !c; });
}
bool known(const OscPackageHeader &header) {
    if (header.abi_minor == 4)
        return header.kind == OSC_KIND_BLOCK && !(header.reserved[0] & OSC_FEATURE_TICKS) &&
               (header.source == OSC_SOURCE_SCOPE_CH1 || header.source == OSC_SOURCE_SCOPE_CH2);
    if (header.abi_minor == 3 || header.abi_minor == 5)
        return header.kind == OSC_KIND_EXTENSION &&
               (header.source == OSC_SOURCE_SCOPE_CH1 || header.source == OSC_SOURCE_SCOPE_CH2);
    const bool extended = header.abi_minor >= 2;
    return (header.kind == OSC_KIND_SCALAR && header.source >= OSC_SOURCE_DC_VOLTAGE &&
            header.source <= (extended ? OSC_SOURCE_CONTINUITY : OSC_SOURCE_TEMPERATURE)) ||
           (header.kind == OSC_KIND_BLOCK && header.source >= OSC_SOURCE_SCOPE_CH1 &&
            header.source <= (extended ? OSC_SOURCE_FACE : OSC_SOURCE_AWG));
}
// ABI 0.1 has four settings and no features. 0.2 gives twelve to a block plugin, and features to the Scope's.
unsigned settings(const OscPackageHeader &header) {
    return header.abi_minor >= 2 && header.kind != OSC_KIND_SCALAR ? OSC_BLOCK_PARAMS : OSC_MAX_PARAMS;
}
unsigned features(const OscPackageHeader &header) {
    if (header.kind == OSC_KIND_EXTENSION) return 8;
    if (header.abi_minor < 2) return false;
    if (header.kind == OSC_KIND_SCALAR) return header.source == OSC_SOURCE_CONTINUITY && header.reserved[0] == OSC_METER_INDICATOR;
    return header.source == OSC_SOURCE_SCOPE_CH1 || header.source == OSC_SOURCE_SCOPE_CH2;
}
uint32_t mask(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
const char *ports(Manifest &m, const uint8_t *p) {
    const uint32_t required = mask(p), optional = mask(p + 4);
    if (!required || (required & optional)) return "Invalid plugin ports";
    uint32_t available = m.abiMinor == 3 ? OSC_LEGACY_PORTS : OSC_KNOWN_PORTS;
#if OPENOSC_BOARD != 703
    available &= ~uint32_t(OSC_PORT_SOUND);
#endif
    if (required & ~available) return "Required port is unavailable";
    m.ports = required | (optional & available);
    if ((m.has(OSC_PORT_TRACE | OSC_PORT_MARKER | OSC_PORT_DECODER | OSC_PORT_EDGES | OSC_PORT_CURSORS |
               OSC_PORT_STATS | OSC_PORT_HOLD | OSC_PORT_SAVE | OSC_PORT_REFERENCE | OSC_PORT_DUAL) && !m.scope()) ||
        (m.has(OSC_PORT_LIVE | OSC_PORT_CUES) && !m.meter()) ||
        (m.has(OSC_PORT_SOUND) && !m.has(OSC_PORT_CUES)) ||
        (m.has(OSC_PORT_THRESHOLD) && !m.has(OSC_PORT_EDGES))) return "Missing plugin input";
    if (m.has(OSC_PORT_RECORDER) && (!m.has(OSC_PORT_LIVE) || m.scope() || m.controls() || m.has(OSC_PORT_LOG)))
        return "Recorder needs a live DMM input without actions";
    // Translate only the facilities the legacy block job and settings screen understand.
    m.features = (m.ports & (OSC_PORT_HOLD | OSC_PORT_LOG | OSC_PORT_SAVE | OSC_PORT_DUAL | OSC_PORT_KEY | OSC_PORT_REFERENCE)) |
                 (m.has(OSC_PORT_TIMER) ? unsigned(OSC_FEATURE_TICKS) : 0);
    return nullptr;
}
} // namespace

const char *Package::parse(const uint8_t *data, size_t bytes, uint32_t fileBytes) {
    static constexpr const char *Damaged = "The file is damaged";
    if (bytes < OSC_PACKAGE_HEADER_BYTES) return "Not a plugin file";
    OscPackageHeader header;
    std::memcpy(&header, data, sizeof header);
    if (std::memcmp(header.magic, OSC_PACKAGE_MAGIC, sizeof header.magic)) return "Not a plugin file";
    if (header.abi_major != OSC_ABI_MAJOR || !header.abi_minor || header.abi_minor > OSC_ABI_MINOR) return "Made for another plugin API version";
    if (!known(header)) return "This plugin type is not supported";
    if (header.param_count > settings(header) || header.decimals > OSC_MAX_DECIMALS || !header.revision ||
        std::any_of(std::begin(header.reserved) + features(header), std::end(header.reserved), [](uint8_t b) { return b != 0; })) return Damaged;
    if (!header.wasm_bytes || header.wasm_bytes > OSC_MAX_WASM_BYTES) return "The module is larger than 16 KiB or empty";
    const uint32_t size = OSC_PACKAGE_HEADER_BYTES + header.param_count * OSC_PACKAGE_PARAM_BYTES;
    if (bytes < size || fileBytes != size + header.wasm_bytes) return "The file is incomplete";
    if (!packed(header.id) || !identifier(header.id) || !packed(header.name) || !packed(header.unit)) return Damaged;
    manifest = {};
    std::memcpy(manifest.id, header.id, sizeof manifest.id);
    std::memcpy(manifest.name, header.name, sizeof manifest.name);
    std::memcpy(manifest.unit, header.unit, sizeof manifest.unit);
    manifest.kind = header.kind; manifest.source = header.source;
    manifest.paramCount = header.param_count; manifest.decimals = header.decimals;
    manifest.abiMinor = header.abi_minor; manifest.features = header.reserved[0];
    manifest.revision = header.revision;
    if (manifest.extension()) {
        if (manifest.decimals || std::strcmp(manifest.unit, "-")) return Damaged;
        if (const char *error = ports(manifest, header.reserved)) return error;
    }
    for (unsigned i = 0; i < header.param_count; ++i) {
        OscPackageParam record;
        std::memcpy(&record, data + OSC_PACKAGE_HEADER_BYTES + i * OSC_PACKAGE_PARAM_BYTES, sizeof record);
        if (!packed(record.label) || !std::isfinite(record.initial) || !std::isfinite(record.low) || !std::isfinite(record.high) ||
            !(record.low <= record.initial && record.initial <= record.high)) return Damaged;
        auto &param = manifest.params[i];
        std::memcpy(param.label, record.label, sizeof param.label);
        param.initial = record.initial; param.low = record.low; param.high = record.high;
    }
    wasmBytes = header.wasm_bytes;
    crc = header.crc32;
    return nullptr;
}

bool PackageFile::open(const char *path) {
    close();
    parsed_ = false; at_ = 0; crc_ = {}; error_ = "";
    if (f_open(&file_, path, FA_READ) != FR_OK) { error_ = "Cannot open the file"; return false; }
    open_ = true;
    ++storage::openReaders;
    if (f_size(&file_) <= OSC_MAX_PACKAGE_BYTES) return true;
    fail("The module is larger than 16 KiB or empty");
    return false;
}
void PackageFile::close() {
    if (!open_) return;
    f_close(&file_);
    --storage::openReaders;
    open_ = false;
}
PackageFile::Step PackageFile::read(uint8_t *module) {
    if (!open_) { error_ = "No file is open"; return Step::Failed; }
    static constexpr const char *Unreadable = "Cannot read the file";
    UINT got = 0;
    if (!parsed_) {
        if (f_read(&file_, header_, sizeof header_, &got) != FR_OK) return fail(Unreadable);
        if (const char *reason = package_.parse(header_, got, uint32_t(f_size(&file_)))) return fail(reason);
        const uint32_t size = package_.headerBytes();
        crc_.update(header_, OSC_PACKAGE_CRC_OFFSET);
        // The records and what came of the module with them: the file holds at least one byte of it.
        crc_.update(header_ + OSC_PACKAGE_HEADER_BYTES, got - OSC_PACKAGE_HEADER_BYTES);
        at_ = got - size;
        std::memcpy(module, header_ + size, at_);
        parsed_ = true;
    } else {
        const UINT want = std::min(SliceBytes, package_.wasmBytes - at_);
        if (f_read(&file_, module + at_, want, &got) != FR_OK || got != want) return fail(Unreadable);
        crc_.update(module + at_, got);
        at_ += got;
    }
    if (at_ < package_.wasmBytes) return Step::More;
    if (crc_.value() != package_.crc) return fail("The file is damaged: wrong checksum");
    close();
    return Step::Done;
}
} // namespace openosc::plugin
#endif
