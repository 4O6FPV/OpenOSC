#pragma once
#include "openosc/acquisition/frame.hpp"
#include "openosc/measurement/dmm/session.hpp"
#include "openosc/plugin/abi.h"

namespace openosc::plugin {
// What the instrument measures, as abi.h gives it to a module. Each returns nullptr, or why there is
// nothing to give now: a line for the screen, in English.

// The reading on the DMM's digits (HOLD included) in the base unit of a scalar source. Nothing with REL, a
// reading of another function, an overload or readings that stopped: the digits then mean something else.
const char *meterInput(const dmm::Session &meter, uint64_t nowUs, uint8_t source, double &x);
// A record's part of a job's cleared input: everything that stays the same from block to block but the settings.
const char *scopeInput(const scope::FrameMetadata &record, uint8_t source, OscInput &input);
// The channel beside `source` (OSC_SOURCE_SCOPE_*), and its part of a job's cleared context: nothing while it is off.
constexpr uint8_t otherChannel(uint8_t source) { return uint8_t(OSC_SOURCE_SCOPE_CH1 + OSC_SOURCE_SCOPE_CH2 - source); }
void otherInput(const scope::FrameMetadata &record, uint8_t source, OscContext &context);
// `count` samples from `first` as codes 0..255, corrected as every reader sees them. False: fewer.
bool scopeSamples(const scope::FrameView &frame, uint8_t source, uint32_t first, uint32_t count, uint8_t *codes);
} // namespace openosc::plugin
