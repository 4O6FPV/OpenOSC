#pragma once
#include "abi.h"
#include <cstddef>
#include <cstdint>

namespace openosc::plugin {
// The one WebAssembly module in memory and its interpreter (WAMR Classic). The module computes on copies:
// it has no imports, no start function and no way to reach the instrument, every access to its memory is
// checked and every call may take only a fixed number of instructions.
//
// Two profiles (abi.h), both checked whole before anything is instantiated:
// - scalar: exports only osc_eval_v1 (f64, f64, f64, f64, f64) -> f64; no memory, table, data or mutable
//   global, so a call leaves nothing behind;
// - block: exports only osc_step_v1 (i32) -> i32 and its memory, one page that cannot grow. The module may
//   have functions, globals, data and one table of its own (linked with --global-base=8192).
//
// Main loop only, called straight from its pass: never from an LVGL draw, RenderIdle, the cooperative
// service or an interrupt (the stack left there is too small, and the interpreter is not reentrant).
class Runtime {
public:
    static constexpr size_t PayloadBytes = OSC_MAX_WASM_BYTES;
    // The block profile's page: OscInput at OSC_INPUT_OFFSET (address 0 is the module's null pointer), OscOutput at
    // OSC_OUTPUT_OFFSET, the module's own bytes from OSC_GUEST_OFFSET.
    static constexpr size_t PageBytes = OSC_MEMORY_BYTES;
    static constexpr unsigned Parameters = OSC_MAX_PARAMS;
    // Wasm instructions one call may take. A call that needs more fails, and the module is unloaded.
    static constexpr uint32_t EvaluateInstructions = OSC_EVAL_INSTRUCTIONS, StepInstructions = OSC_STEP_INSTRUCTIONS;

    static Runtime &instance();
    Runtime(const Runtime &) = delete;
    Runtime &operator=(const Runtime &) = delete;

    // Where a loader puts the module's bytes (PayloadBytes) for load(). load() rewrites them in place and the
    // interpreter runs them from here: call reset() before writing, and write the module again before every
    // load(), of the same module too.
    uint8_t *payload();
    // Checks the first `bytes` of payload() against the profile, then instantiates them. False: nothing is
    // loaded, error() says why.
    bool load(uint32_t bytes, bool block);
    // The scalar profile's result for `x` and Parameters values. A NaN or infinite result is returned as it is.
    bool evaluate(double x, const double *params, double &out);
    // The block profile's next step over the OscInput the caller wrote into memory(). `result` is the module's.
    bool step(uint32_t inputBytes, uint32_t &result);
    // The block profile's page (PageBytes); nullptr without a loaded block module.
    uint8_t *memory();
    // Unloads the module. The page is cleared by the next load().
    void reset();
    bool loaded() const { return profile_ != Profile::None; }
    // Why the last load(), evaluate() or step() returned false; empty after one that returned true and
    // after reset(). In English, for logs: the text stays valid until the next call.
    const char *error() const { return error_; }

private:
    enum class Profile : uint8_t { None, Scalar, Block };
    constexpr Runtime() = default;
    bool instantiate(uint32_t bytes, bool block);
    bool call(Profile profile, uint32_t instructions, uint32_t cells, uint32_t *values);
    bool fail(const char *reason);
    void unload();
    void *module_ = nullptr, *instance_ = nullptr, *environment_ = nullptr, *function_ = nullptr;
    const char *error_ = "";
    Profile profile_ = Profile::None;
    bool started_ = false;
};
} // namespace openosc::plugin
