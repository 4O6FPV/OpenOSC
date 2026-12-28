#include "openosc/plugin/runtime.hpp"
#include "module_check.hpp"
#include "port.h"
#include "wasm_export.h"
#include <cstring>

namespace openosc::plugin {
namespace {
// The interpreter's whole heap: the loaded module, its instance and the stack of its calls. The module's
// memory (openosc_plugin_page) and its bytes lie beside it.
constexpr uint32_t PoolBytes = 24 * 1024;
// The frames of the module's own functions: locals, operands and open blocks. No C stack is used for them.
constexpr uint32_t StackBytes = 8 * 1024;
// Code bytes one call may read to find the ends of blocks (interpreter.c): twice the largest module.
constexpr uint32_t SearchBytes = 2 * Runtime::PayloadBytes;

// The startup code does not clear this section: load() clears the pool, WAMR's platform the page.
struct Arena {
    alignas(32) uint8_t payload[Runtime::PayloadBytes];
    uint8_t pool[PoolBytes];
    char error[96];
};
__attribute__((section(".plugin_arena"))) Arena arena;
static_assert(sizeof openosc_plugin_page == Runtime::PageBytes);
} // namespace

Runtime &Runtime::instance() {
    static Runtime runtime;
    return runtime;
}

uint8_t *Runtime::payload() { return arena.payload; }
uint8_t *Runtime::memory() { return profile_ == Profile::Block ? openosc_plugin_page : nullptr; }

void Runtime::reset() {
    unload();
    error_ = "";
}

bool Runtime::load(uint32_t bytes, bool block) {
    reset();
    if (!bytes || bytes > PayloadBytes) return fail("The module is empty or too large");
    if (const char *reason = checkModule(arena.payload, bytes, block)) return fail(reason);
    if (!instantiate(bytes, block)) return false;
    profile_ = block ? Profile::Block : Profile::Scalar;
    return true;
}

// A new engine for every module: nothing of the one before is left in the pool, nor its fragments.
bool Runtime::instantiate(uint32_t bytes, bool block) {
    memset(arena.pool, 0, sizeof arena.pool);
    RuntimeInitArgs options{};
    options.mem_alloc_type = Alloc_With_Pool;
    options.mem_alloc_option.pool.heap_buf = arena.pool;
    options.mem_alloc_option.pool.heap_size = sizeof arena.pool;
    started_ = wasm_runtime_full_init(&options);
    if (!started_) return fail("The interpreter did not start");

    char reason[sizeof arena.error] = "";
    const auto module = wasm_runtime_load(arena.payload, bytes, reason, sizeof reason);
    module_ = module;
    if (!module) return fail(reason);
    const auto instance = wasm_runtime_instantiate(module, StackBytes, 0, reason, sizeof reason);
    instance_ = instance;
    if (!instance) return fail(reason);
    function_ = wasm_runtime_lookup_function(instance, block ? OSC_STEP_EXPORT : OSC_EVAL_EXPORT);
    environment_ = wasm_runtime_create_exec_env(instance, StackBytes);
    return (function_ && environment_) || fail("Not enough memory to run the module");
}

void Runtime::unload() {
    if (environment_) wasm_runtime_destroy_exec_env(static_cast<wasm_exec_env_t>(environment_));
    if (instance_) wasm_runtime_deinstantiate(static_cast<wasm_module_inst_t>(instance_));
    if (module_) wasm_runtime_unload(static_cast<wasm_module_t>(module_));
    if (started_) wasm_runtime_destroy();
    module_ = instance_ = environment_ = function_ = nullptr;
    profile_ = Profile::None;
    started_ = false;
}

// `reason` may lie in the pool: it is copied before the module goes.
bool Runtime::fail(const char *reason) {
    static constexpr char Prefix[] = "Exception: "; // Of a trap in a call.
    if (!strncmp(reason, Prefix, sizeof Prefix - 1)) reason += sizeof Prefix - 1;
    strncpy(arena.error, reason, sizeof arena.error - 1);
    arena.error[sizeof arena.error - 1] = 0;
    unload();
    error_ = arena.error;
    return false;
}

// `values` holds the arguments, then the result.
bool Runtime::call(Profile profile, uint32_t instructions, uint32_t cells, uint32_t *values) {
    if (profile_ != profile) return fail("No module of this profile is loaded");
    const auto environment = static_cast<wasm_exec_env_t>(environment_);
    wasm_runtime_set_instruction_count_limit(environment, int(instructions));
    openosc_plugin_set_search_limit(SearchBytes);
    if (wasm_runtime_call_wasm(environment, function_, cells, values)) return true;
    if (openosc_plugin_search_limit_exceeded()) return fail("block search limit exceeded");
    const char *reason = wasm_runtime_get_exception(static_cast<wasm_module_inst_t>(instance_));
    return fail(reason ? reason : "The call failed");
}

bool Runtime::evaluate(double x, const double *params, double &out) {
    uint32_t cells[2 * (1 + Parameters)]; // Two for each f64.
    memcpy(cells, &x, sizeof x);
    memcpy(cells + 2, params, Parameters * sizeof *params);
    if (!call(Profile::Scalar, EvaluateInstructions, sizeof cells / sizeof *cells, cells)) return false;
    memcpy(&out, cells, sizeof out);
    return true;
}

bool Runtime::step(uint32_t inputBytes, uint32_t &result) {
    uint32_t cell = inputBytes;
    if (!call(Profile::Block, StepInstructions, 1, &cell)) return false;
    result = cell;
    return true;
}
} // namespace openosc::plugin
