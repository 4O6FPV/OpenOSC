#include "openosc/storage/nor_flash.hpp"
#include "openosc/platform/board.hpp"
#include "openosc/platform/usb_trace.hpp"
#include "openosc/platform/cooperative_service.hpp"
#include <cstring>
#ifdef OPENOSC_APPLICATION
#include "openosc/storage/read_deadline.hpp"
#endif

namespace openosc {
bool NorFlash::fail(const char* message) { error_ = message; return false; }

bool NorFlash::readStatus(uint8_t& status) {
    const uint8_t command = 0x05;
    return bus_.transaction(&command, 1, nullptr, &status, 1) || fail("NOR STATUS READ FAILED");
}

bool NorFlash::ready(uint32_t timeoutMs) {
    const uint32_t start = Board::milliseconds();
#ifdef OPENOSC_APPLICATION
    timeoutMs = storage::ReadDeadline::cap(start, timeoutMs); // An optional read's budget (none: unchanged).
#endif
    uint8_t status = 0;
    do {
        if (!readStatus(status)) return false;
        if (!(status & 1)) return true;
        Board::service();
        CooperativeService::poll(Board::milliseconds());
    } while (Board::milliseconds() - start < timeoutMs);
    return fail("NOR BUSY TIMEOUT");
}

bool NorFlash::writeEnable() {
    if (!ready()) return false;
    const uint8_t command = 0x06;
    uint8_t status = 0;
    if (!bus_.transaction(&command, 1, nullptr, nullptr, 0)
        || !readStatus(status) || !(status & 2))
        return fail("NOR WRITE ENABLE FAILED");
    return true;
}

bool NorFlash::addressed(uint8_t opcode, uint32_t address, const uint8_t* write,
                         uint8_t* read, size_t size) {
    uint8_t command[5] = {opcode};
    if (opcode != 0x03) usbtrace::mark(usbtrace::Tag::Nor, opcode | (address << 8));
    const unsigned count = geometry_.fourByte ? 4 : 3;
    for (unsigned i = 0; i < count; ++i) command[1 + i] = address >> (8 * (count - i - 1));
    if (!bus_.transaction(command, count + 1, write, read, size)) return fail("NOR SPI TRANSFER FAILED");
    return true;
}

bool NorFlash::read(uint32_t address, void* data, size_t size) {
    if (address > geometry_.capacity || size > geometry_.capacity - address || (!data && size))
        return fail("NOR READ OUT OF RANGE");
    if (!size) return true;
#ifdef OPENOSC_APPLICATION
    if (storage::ReadDeadline::expired(Board::milliseconds())) return fail("NOR READ DEADLINE");
#endif
    return ready() && addressed(0x03, address, nullptr, static_cast<uint8_t*>(data), size);
}

bool NorFlash::matches(uint32_t address, const uint8_t* data, uint32_t size, bool& identical) {
    alignas(4) uint8_t verify[256];
    identical = false;
    while (size) {
        const auto chunk = size < sizeof verify ? size : sizeof verify;
        if (!read(address, verify, chunk)) return false;
        if (std::memcmp(verify, data, chunk)) return true;
        address += chunk;
        data += chunk;
        size -= chunk;
    }
    identical = true;
    return true;
}

bool NorFlash::eraseSector(uint32_t address) {
    if ((address & 4095) || address >= geometry_.capacity || geometry_.capacity - address < 4096)
        return fail("NOR ERASE OUT OF RANGE");
    return writeEnable() && addressed(0x20, address, nullptr, nullptr, 0) && ready();
}

bool NorFlash::programPage(uint32_t address, const uint8_t* data, uint16_t size) {
    if ((address & 255) + size > 256 || address >= geometry_.capacity || geometry_.capacity - address < size || !data || !size)
        return fail("NOR PROGRAM OUT OF RANGE");
    bool identical;
    if (!writeEnable() || !addressed(0x02, address, data, nullptr, size) || !ready()
        || !matches(address, data, size, identical)) return false;
    return identical || fail("NOR WRITE VERIFY FAILED");
}

bool NorFlash::writeSector(uint32_t address, const uint8_t* data, bool forceErase) {
    if ((address & 4095) || address >= geometry_.capacity
        || geometry_.capacity - address < 4096 || !data) return fail("NOR WRITE OUT OF RANGE");
    if (!forceErase) {
        bool identical;
        if (!matches(address, data, 4096, identical)) return false;
        if (identical) return true;
    }
    if (!eraseSector(address)) return false;
    for (unsigned offset = 0; offset < 4096; offset += 256) {
        bool erased = true;
        for (unsigned i = 0; i < 256; ++i) if (data[offset + i] != 0xff) { erased = false; break; }
        if (!erased) {
            if (!programPage(address + offset, data + offset, 256)) return false;
        } else {
            bool identical;
            if (!matches(address + offset, data + offset, 256, identical)) return false;
            if (!identical) return fail("NOR ERASE VERIFY FAILED");
        }
        Board::service();
    }
    return true;
}

bool NorFlash::restoreLegacyAddressing() {
    if (!enteredFourByte_) return true;
    const uint8_t exit = 0xe9;
    if (!ready() || !bus_.transaction(&exit, 1, nullptr, nullptr, 0)) return fail("NOR ADDRESS RESTORE FAILED");
    enteredFourByte_ = false;
    geometry_.fourByte = false;
    return true;
}
}
