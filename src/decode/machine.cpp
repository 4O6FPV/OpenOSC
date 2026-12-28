#include "openosc/decode/machine.hpp"
#include "openosc/acquisition/analysis.hpp"
#include <cmath>

namespace openosc::decoding {
using namespace protocols;
uint32_t ProtocolMachine::window(const scope::FrameMetadata &m) {
    const bool fourLanes = m.layout == scope::Layout::FourBanks || m.layout == scope::Layout::FourByteBanks ||
                           m.layout == scope::Layout::InterleavedCh1;
    if (!fourLanes || !m.samplesPerSecond.valid()) return 1;
    return 1 + uint32_t(std::ceil(scope::EdgeScanner::LaneSkewNs * 1e-9 * m.samplesPerSecond.value()));
}
bool ProtocolMachine::configure(const Settings &s, const scope::FrameMetadata &m) {
    protocol_ = s.protocol;
    const auto &fs = m.samplesPerSecond;
    switch (s.protocol) {
    case Protocol::Uart: case Protocol::Rs232: case Protocol::Rs485: { // RS-485: the same framing on CH1 - CH2 or RO.
        UartOptions o;
        o.baud = s.uart.baud; o.inverted = s.uartInverted();
        o.format.dataBits = s.uart.dataBits; o.format.parity = Parity(s.uart.parity);
        o.format.stopHalfBits = s.uart.stopHalfBits; o.format.msbFirst = s.uart.msbFirst;
        o.timingUncertaintyPoints = window(m) - 1; // Four-lane read skew (EdgeScanner::LaneSkewNs); else 0.
        return emplace<UartDecoder>().configure(o, fs);
    }
    case Protocol::I2c: case Protocol::Smbus: { // SMBus: I2C framing read as SMBus messages (PEC, tTIMEOUT).
        I2cOptions o;
        o.sdaChannel = s.i2c.sdaChannel; o.sclChannel = uint8_t(s.i2c.sdaChannel ^ 1); o.windowPoints = window(m);
        if (s.protocol == Protocol::Smbus) {
            o.smbus = true; o.pec = SmbusPec(s.smbusPec);
            o.timeoutPoints = pointsOfNs(fs, 25000000u); // SMBus 3.2 tTIMEOUT,MIN 25 ms.
        }
        return emplace<I2cDecoder>().configure(o);
    }
    case Protocol::I3c: { // SDA on the I2C row's channel, SCL on the other.
        I3cOptions o;
        o.sdaChannel = s.i2c.sdaChannel; o.sclChannel = uint8_t(s.i2c.sdaChannel ^ 1); o.windowPoints = window(m);
        return emplace<I3cDecoder>().configure(o);
    }
    case Protocol::Spi: {
        SpiOptions o;
        o.clockChannel = s.spi.clockChannel; o.dataChannel = uint8_t(s.spi.clockChannel ^ 1);
        o.cpol = s.spi.mode >> 1; o.cpha = s.spi.mode & 1; o.bits = s.spi.bits; o.msbFirst = s.spi.msbFirst;
        o.align = s.spi.manual ? SpiOptions::Align::Manual : SpiOptions::Align::Gap;
        o.gapNs = s.spi.gapNs; o.manualStart = s.spi.manualStart; o.windowPoints = window(m);
        return emplace<SpiDecoder>().configure(o, fs);
    }
    case Protocol::Lin: {
        LinOptions o;
        o.baud = s.lin.baud;
        o.checksum = s.lin.enhanced ? LinOptions::Checksum::Enhanced : LinOptions::Checksum::Classic;
        for (unsigned id = 0; id < LinSettings::Ids; ++id) o.lengths[id] = uint8_t(s.lin.length(id));
        return emplace<LinDecoder>().configure(o, fs);
    }
    case Protocol::Can: {
        static_assert(Protocols::MaximumDataBitrate == CanFdOptions::MaximumDataBitrate, "one data-rate limit");
        CanFdOptions o;
        o.bitrate = s.can.bitrate; o.samplePointPermille = s.can.samplePointPermille;
        o.dataBitrate = s.can.dataBitrate; o.dataSamplePointPermille = s.can.dataSamplePointPermille;
        o.dominantHigh = s.can.source == CanSource::Difference; // CANH - CANL is high when dominant; RXD low.
        return emplace<CanFdDecoder>().configure(o, fs);
    }
    case Protocol::Dmx512: return emplace<DmxDecoder>().configure(s.uartInverted(), fs);
    case Protocol::OneWire: return emplace<OneWireDecoder>().configure(fs);
    case Protocol::Modbus: { // The RS-485 line; baud rate, parity and stop bits as UART.
        ModbusOptions o;
        o.baud = s.uart.baud; o.parity = Parity(s.uart.parity); o.stopHalfBits = s.uart.stopHalfBits; o.inverted = s.uartInverted();
        return emplace<ModbusDecoder>().configure(o, fs);
    }
    case Protocol::Ws2812: return emplace<Ws2812Decoder>().configure(fs);
    case Protocol::Ir: return emplace<IrDecoder>().configure(fs);
    case Protocol::Swd: {
        SwdOptions o;
        o.clockChannel = s.channel; o.dataChannel = uint8_t(s.channel ^ 1); o.windowPoints = window(m);
        o.turnaroundCycles = s.swdTurnaround; o.dataPhase = s.swdDataPhase;
        return emplace<SwdDecoder>().configure(o);
    }
    case Protocol::Cjtag: { // TCKC on the Line row's channel, TMSC on the other.
        CjtagOptions o;
        o.clockChannel = s.channel; o.dataChannel = uint8_t(s.channel ^ 1); o.windowPoints = window(m);
        return emplace<CjtagDecoder>().configure(o);
    }
    case Protocol::Mdio: { // MDC on the Line row's channel, MDIO on the other.
        MdioOptions o;
        o.clockChannel = s.channel; o.dataChannel = uint8_t(s.channel ^ 1); o.windowPoints = window(m);
        return emplace<MdioDecoder>().configure(o);
    }
    case Protocol::Mavlink: { // A TTL UART line, 8N1 LSB first; only the baud rate from UART.
        MavlinkOptions o;
        o.baud = s.uart.baud; o.inverted = s.uartInverted();
        return emplace<MavlinkDecoder>().configure(o, fs);
    }
    case Protocol::Sbus: { // 100 kBd 8E2; standard SBUS idles low.
        SbusOptions o;
        o.inverted = !s.sbusNormal;
        return emplace<SbusDecoder>().configure(o, fs);
    }
    case Protocol::Crsf: { // 8N1 at its own rate (420 kBd by default); the IdleLevel row allows an inverted line.
        CrsfOptions o;
        o.baud = s.crsfBaud(); o.inverted = s.uart.inverted;
        return emplace<CrsfDecoder>().configure(o, fs);
    }
    case Protocol::Dshot: { // The bit rate is auto-detected.
        DshotOptions o;
        o.bidirectional = s.dshotBidirectional;
        return emplace<DshotDecoder>().configure(o, fs);
    }
    case Protocol::Dcf77: { // 77.5 kHz German time signal (100 ms / 200 ms pulses, 1 pulse/s).
        Dcf77Options o;
        o.inverted = s.dcf77Inverted;
        return emplace<Dcf77Decoder>().configure(o, fs);
    }
    case Protocol::Midi: { // 31250 Bd 8N1, idle high; the shared UART polarity (IdleLevel row) inverts it.
        MidiOptions o;
        o.inverted = s.uart.inverted;
        return emplace<MidiDecoder>().configure(o, fs);
    }
    case Protocol::Sdi12: { // 1200 Bd 7E1; the data line idles low (inverted), the IdleLevel row flips it.
        Sdi12Options o;
        o.inverted = !s.sdi12Normal;
        return emplace<Sdi12Decoder>().configure(o, fs);
    }
    default: decoder_ = nullptr; return false;
    }
}
void ProtocolMachine::initialLevel(uint8_t channel, int level) {
    if (protocol_ == Protocol::I2c || protocol_ == Protocol::Smbus) as<I2cDecoder>().initialLevel(channel, level);
    else if (protocol_ == Protocol::Spi) as<SpiDecoder>().initialLevel(channel, level);
    else if (protocol_ == Protocol::Swd) as<SwdDecoder>().initialLevel(channel, level);
    else if (protocol_ == Protocol::Cjtag) as<CjtagDecoder>().initialLevel(channel, level);
    else if (protocol_ == Protocol::I3c) as<I3cDecoder>().initialLevel(channel, level);
    else if (protocol_ == Protocol::Mdio) as<MdioDecoder>().initialLevel(channel, level);
}
uint32_t ProtocolMachine::dropped() const {
    switch (protocol_) {
    case Protocol::Uart: case Protocol::Rs232: case Protocol::Rs485: return as<UartDecoder>().dropped();
    case Protocol::Dmx512: return as<DmxDecoder>().dropped();
    case Protocol::OneWire: return as<OneWireDecoder>().dropped();
    case Protocol::Modbus: return as<ModbusDecoder>().dropped();
    case Protocol::Ws2812: return as<Ws2812Decoder>().dropped();
    case Protocol::Ir: return as<IrDecoder>().dropped();
    case Protocol::Swd: return as<SwdDecoder>().dropped();
    case Protocol::Cjtag: return as<CjtagDecoder>().dropped();
    case Protocol::I3c: return as<I3cDecoder>().dropped();
    case Protocol::Mdio: return as<MdioDecoder>().dropped();
    case Protocol::Mavlink: return as<MavlinkDecoder>().dropped();
    case Protocol::Sbus: return as<SbusDecoder>().dropped();
    case Protocol::Crsf: return as<CrsfDecoder>().dropped();
    case Protocol::Dshot: return as<DshotDecoder>().dropped();
    case Protocol::Dcf77: return as<Dcf77Decoder>().dropped();
    case Protocol::Sdi12: return as<Sdi12Decoder>().dropped();
    case Protocol::Midi: return as<MidiDecoder>().dropped();
    case Protocol::I2c: case Protocol::Smbus: return as<I2cDecoder>().dropped();
    case Protocol::Spi: return as<SpiDecoder>().dropped();
    case Protocol::Lin: return as<LinDecoder>().dropped();
    case Protocol::Can: return as<CanFdDecoder>().dropped();
    default: return 0;
    }
}
uint32_t ProtocolMachine::overflows() const {
    return protocol_ == Protocol::I2c || protocol_ == Protocol::Smbus ? as<I2cDecoder>().windowOverflows()
           : protocol_ == Protocol::Spi ? as<SpiDecoder>().windowOverflows()
           : protocol_ == Protocol::Swd ? as<SwdDecoder>().windowOverflows()
           : protocol_ == Protocol::Cjtag ? as<CjtagDecoder>().windowOverflows()
           : protocol_ == Protocol::I3c ? as<I3cDecoder>().windowOverflows()
           : protocol_ == Protocol::Mdio ? as<MdioDecoder>().windowOverflows() : 0;
}
} // namespace openosc::decoding
