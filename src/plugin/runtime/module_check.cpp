#include "module_check.hpp"
#include "openosc/plugin/abi.h"
#include <cstring>

namespace openosc::plugin {
namespace {
enum Section : uint8_t {
    Types = 1, Imports, Functions, Tables, Memories, Globals, Exports, Start, Elements, Code, Data
};
constexpr uint8_t F64 = 0x7C, I32 = 0x7F, FuncRef = 0x70, FunctionType = 0x60, End = 0x0B;
constexpr uint8_t FunctionExport = 0, MemoryExport = 2;
// A call copies its parameters and clears its locals in one counted instruction.
constexpr uint32_t MaxParameters = OSC_FUNCTION_PARAMETERS, MaxLocals = OSC_FUNCTION_LOCALS;
constexpr uint32_t MaxTypes = OSC_MODULE_TYPES, MaxFunctions = OSC_MODULE_FUNCTIONS, MaxGlobals = OSC_MODULE_GLOBALS,
                   MaxTableElements = OSC_MODULE_TABLE_ELEMENTS;

// Reads forward; the first read past the end or malformed number leaves it failed, at the end.
class Reader {
public:
    Reader() = default;
    Reader(const uint8_t *begin, const uint8_t *end) : at_(begin), end_(end) {}
    bool failed() const { return failed_; }
    bool done() const { return at_ == end_; }
    uint8_t byte() {
        const uint8_t *at = take(1);
        return at ? *at : 0;
    }
    void skipAll() { at_ = end_; }
    const uint8_t *take(uint32_t bytes) {
        if (bytes > uint32_t(end_ - at_)) return fail();
        const uint8_t *at = at_;
        at_ += bytes;
        return at;
    }
    uint32_t number() { return uint32_t(leb(32, false)); }
    void skipSigned(unsigned bits) { leb(bits, true); }
    uint32_t signed32() { return uint32_t(leb(32, true)); }
    Reader part(uint32_t bytes) {
        const uint8_t *at = take(bytes);
        return at ? Reader(at, at + bytes) : Reader();
    }

private:
    const uint8_t *fail() {
        failed_ = true;
        at_ = end_;
        return nullptr;
    }
    // LEB128. The unused bits of the longest form are left to the interpreter's loader, which rejects them.
    uint64_t leb(unsigned bits, bool isSigned) {
        uint64_t value = 0;
        for (unsigned shift = 0; shift < bits; shift += 7) {
            const uint8_t next = byte();
            value |= uint64_t(next & 0x7F) << shift;
            if (next & 0x80) continue;
            if (isSigned && next & 0x40 && shift + 7 < 64) value |= ~uint64_t(0) << (shift + 7);
            return value;
        }
        fail();
        return 0;
    }
    const uint8_t *at_ = nullptr, *end_ = nullptr;
    bool failed_ = false;
};

class ModuleCheck {
public:
    explicit ModuleCheck(bool block) : block_(block) {}
    const char *run(const uint8_t *module, uint32_t bytes) {
        static constexpr uint8_t Header[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
        if (bytes < sizeof Header || memcmp(module, Header, sizeof Header)) return "Not a WebAssembly 1.0 module";
        Reader reader(module + sizeof Header, module + bytes);
        uint8_t previous = 0;
        while (!reader.done()) {
            const uint8_t id = reader.byte();
            Reader body = reader.part(reader.number());
            if (reader.failed()) return "Truncated section";
            if (!id) return "Custom sections are not supported: strip the module";
            if (id > Data) return "Unsupported section";
            if (id <= previous) return "Sections are out of order";
            previous = id;
            if (const char *reason = section(id, body)) return reason;
            if (body.failed() || !body.done()) return "Malformed section";
        }
        if (!functionExported_) return block_ ? "No osc_step_v1 export" : "No osc_eval_v1 export";
        if (block_ && !memoryExported_) return "No memory export";
        if (bodies_ != functionCount_) return "Functions and code do not match";
        return nullptr;
    }

private:
    const char *section(uint8_t id, Reader &body) {
        if (id == Imports) return "Imports are not allowed";
        if (id == Start) return "A start function is not allowed";
        if (!block_ && (id == Tables || id == Memories || id == Elements || id == Data))
            return "A scalar module has no memory, table or data";
        switch (id) {
            case Types: return types(body);
            case Functions: return functions(body);
            case Tables: return table(body);
            case Memories: return memory(body);
            case Globals: return globals(body);
            case Exports: return exports(body);
            case Code: return code(body);
            case Data: return data(body);
            default: // Elements: the interpreter's loader checks them against the table and the functions.
                body.skipAll();
                return nullptr;
        }
    }
    static bool isValueType(uint8_t type) { return type >= F64 && type <= I32; }

    const char *types(Reader &body) {
        const uint32_t count = body.number();
        if (count > MaxTypes) return "Too many function types";
        types_ = body;
        for (uint32_t i = 0; i < count && !body.failed(); ++i) {
            if (body.byte() != FunctionType) return "Unsupported type";
            const uint32_t parameters = body.number();
            if (parameters > MaxParameters) return "Too many parameters in a function type";
            for (uint32_t j = 0; j < parameters; ++j)
                if (!isValueType(body.byte())) return "Unsupported value type";
            const uint32_t results = body.number();
            if (results > 1) return "Multiple results are not supported";
            if (results && !isValueType(body.byte())) return "Unsupported value type";
        }
        typeCount_ = count;
        return nullptr;
    }
    const char *functions(Reader &body) {
        functionCount_ = body.number();
        if (functionCount_ > MaxFunctions) return "Too many functions";
        functions_ = body;
        for (uint32_t i = 0; i < functionCount_; ++i)
            if (body.number() >= typeCount_) return "Unknown function type";
        return nullptr;
    }
    const char *table(Reader &body) {
        if (body.number() != 1 || body.byte() != FuncRef) return "Only one table of functions is allowed";
        const bool limited = body.byte();
        const uint32_t size = body.number();
        if (size > MaxTableElements || (limited && body.number() > MaxTableElements)) return "The table is too large";
        return nullptr;
    }
    const char *memory(Reader &body) {
        const bool one = body.number() == 1, limited = body.byte() == 1;
        if (!one || !limited || body.number() != 1 || body.number() != 1)
            return "The memory must be one page that cannot grow";
        memory_ = true;
        return nullptr;
    }
    const char *globals(Reader &body) {
        const uint32_t count = body.number();
        if (count > MaxGlobals) return "Too many globals";
        for (uint32_t i = 0; i < count && !body.failed(); ++i) {
            if (!isValueType(body.byte())) return "Unsupported value type";
            const uint8_t isMutable = body.byte();
            if (isMutable && !block_) return "A scalar module has no mutable globals";
            uint32_t value;
            if (!constant(body, value)) return "Unsupported initial value of a global";
        }
        return nullptr;
    }
    // One constant instruction and `end`. Without imports there is no global another could start from.
    static bool constant(Reader &body, uint32_t &i32) {
        i32 = 0;
        switch (body.byte()) {
            case 0x41: i32 = body.signed32(); break;
            case 0x42: body.skipSigned(64); break;
            case 0x43: body.take(4); break;
            case 0x44: body.take(8); break;
            default: return false;
        }
        return body.byte() == End;
    }
    const char *exports(Reader &body) {
        const char *const entry = block_ ? OSC_STEP_EXPORT : OSC_EVAL_EXPORT;
        for (uint32_t count = body.number(); count && !body.failed(); --count) {
            const uint32_t length = body.number();
            const uint8_t *name = body.take(length);
            const uint8_t kind = body.byte();
            const uint32_t index = body.number();
            if (body.failed()) break;
            if (kind == FunctionExport && !functionExported_ && named(name, length, entry)) {
                if (!signature(index)) return "The exported function has another signature";
                functionExported_ = true;
            } else if (kind == MemoryExport && !memoryExported_ && memory_ && !index && named(name, length, OSC_MEMORY_EXPORT)) {
                memoryExported_ = true;
            } else {
                return block_ ? "Only osc_step_v1 and memory may be exported" : "Only osc_eval_v1 may be exported";
            }
        }
        return nullptr;
    }
    static bool named(const uint8_t *name, uint32_t length, const char *expected) {
        return length == strlen(expected) && !memcmp(name, expected, length);
    }
    // Whether the function has the profile's type. Both sections were read whole before the exports.
    bool signature(uint32_t function) const {
        if (function >= functionCount_) return false;
        Reader functions = functions_, types = types_;
        while (function--) functions.number();
        for (uint32_t type = functions.number(); type; --type) {
            types.byte();
            types.take(types.number());
            types.take(types.number());
        }
        static constexpr uint8_t Evaluate[] = {FunctionType, 5, F64, F64, F64, F64, F64, 1, F64};
        static constexpr uint8_t Step[] = {FunctionType, 1, I32, 1, I32};
        const uint32_t bytes = block_ ? sizeof Step : sizeof Evaluate;
        const uint8_t *type = types.take(bytes);
        return type && !memcmp(type, block_ ? Step : Evaluate, bytes);
    }
    const char *code(Reader &body) {
        bodies_ = body.number();
        for (uint32_t i = 0; i < bodies_ && !body.failed(); ++i) {
            Reader function = body.part(body.number());
            uint32_t locals = 0;
            for (uint32_t groups = function.number(); groups && !function.failed(); --groups) {
                const uint32_t count = function.number();
                if (!isValueType(function.byte())) return "Unsupported value type";
                if (count > MaxLocals - locals) return "Too many local variables in a function";
                locals += count;
            }
            if (function.failed()) return "Malformed section";
        }
        return nullptr;
    }
    const char *data(Reader &body) {
        for (uint32_t count = body.number(); count && !body.failed(); --count) {
            uint32_t offset;
            if (!memory_ || body.number() != 0 || !constant(body, offset)) return "Unsupported data segment";
            const uint32_t bytes = body.number();
            if (offset < OSC_GUEST_OFFSET) return "Data below address 8192: link with --global-base=8192";
            if (offset > OSC_MEMORY_BYTES || bytes > OSC_MEMORY_BYTES - offset) return "Data outside the memory";
            body.take(bytes);
        }
        return nullptr;
    }

    const bool block_;
    bool memory_ = false, functionExported_ = false, memoryExported_ = false;
    uint32_t typeCount_ = 0, functionCount_ = 0, bodies_ = 0;
    Reader types_, functions_;
};
} // namespace

const char *checkModule(const uint8_t *module, uint32_t bytes, bool block) {
    return ModuleCheck(block).run(module, bytes);
}
} // namespace openosc::plugin
