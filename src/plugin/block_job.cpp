#if OPENOSC_PLUGINS
#include "openosc/plugin/block_job.hpp"
#include "openosc/plugin/text.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace openosc::plugin {
namespace {
constexpr size_t InputHead = offsetof(OscInput, samples), OutputHead = offsetof(OscOutput, rows);
// The module's own writes and the host's never overlap in time: it runs only inside Runtime::step().
OscInput &inputOf(uint8_t *page) { return *reinterpret_cast<OscInput *>(page + OSC_INPUT_OFFSET); }
OscOutput &outputOf(uint8_t *page) { return *reinterpret_cast<OscOutput *>(page + OSC_OUTPUT_OFFSET); }
} // namespace

uint8_t *BlockJob::samples(Runtime &runtime) { return inputOf(runtime.memory()).samples; }
uint32_t BlockJob::samples() const { return std::min<uint32_t>(OSC_BLOCK_SAMPLES, input_.total - input_.offset); }
OscInput &BlockJob::prepare() {
    abandon();
    std::memset(&input_, 0, sizeof input_);
    return input_;
}
void BlockJob::begin() {
    staged_ = {};
    std::memset(drawn_, 0, sizeof drawn_);
    running_ = true;
}
void BlockJob::abandon() {
    if (touched_) picture_ = false; // Rows of two jobs.
    running_ = touched_ = false;
}
void BlockJob::clear() {
    abandon();
    picture_ = false;
    codes_ = 0;
    result_ = {};
}
BlockJob::Step BlockJob::step(Runtime &runtime) {
    uint8_t *page = runtime.memory();
    const uint32_t count = scope() ? samples() : 0;
    const bool last = scope() ? input_.offset + count == input_.total : input_.step + 1 == OSC_AWG_MAX_STEPS;
    OscInput &in = inputOf(page);
    std::memcpy(&in, &input_, InputHead);
    in.flags = input_.flags | (input_.step ? 0U : unsigned(OSC_INPUT_FIRST)) | (last ? unsigned(OSC_INPUT_LAST) : 0U);
    in.count = count;
    OscOutput &out = outputOf(page);
    std::memset(&out, 0, OutputHead);
    uint32_t status = 0;
    if (!runtime.step(InputHead + count, status)) return fail(runtime.error());
    if (status != OSC_DONE && status != OSC_MORE) {
        std::snprintf(message_, sizeof message_, "The module gave up: code %lu", (unsigned long)status);
        return fail(message_);
    }
    const bool done = status == OSC_DONE;
    if (!done && last) return fail("The module did not finish its last step");
    if (const char *reason = check(out, done)) return fail(reason);
    if (out.readout_count) {
        staged_.readoutCount = 0;
        for (unsigned i = 0; i < out.readout_count; ++i)
            if (out.readouts[i].label[0]) staged_.readouts[staged_.readoutCount++] = out.readouts[i]; // Without a label: hidden.
    }
    if (out.status[0]) std::memcpy(staged_.status, out.status, sizeof staged_.status);
    if (scope() && out.row_count) draw(out);
    if (done) { finish(out); return Step::Done; }
    ++input_.step;
    input_.offset += count;
    return Step::More;
}
// The module wrote it: nothing in it is trusted. The same rules as the SDK's own host (sdk/plugins/tools/
// host.mjs), so what passes there runs here: the fields of the other profile, and a table before the end,
// are not read.
const char *BlockJob::check(const OscOutput &out, bool done) const {
    if (scope()) {
        if (out.row_count > OSC_OUTPUT_ROWS || out.first_row > OSC_CANVAS_HEIGHT - out.row_count) return "The module drew outside its picture";
    } else if (done && out.awg_count) {
        if (out.awg_count < input_.awg_min_points || out.awg_count > input_.awg_max_points) return "The table has a wrong number of points";
        if (std::any_of(out.codes, out.codes + out.awg_count, [](uint16_t code) { return code > OSC_AWG_MAX_CODE; }))
            return "The table has a code above 4095";
    }
    if (out.readout_count > OSC_READOUTS) return "The module gave too many readouts";
    for (unsigned i = 0; i < out.readout_count; ++i) {
        const auto &readout = out.readouts[i];
        if (!text(readout.label) || !text(readout.unit) || readout.decimals > OSC_MAX_DECIMALS || std::isinf(readout.value))
            return "The module gave an invalid readout";
    }
    return text(out.status) ? nullptr : "The module gave an invalid status line";
}
void BlockJob::draw(const OscOutput &out) {
    std::memcpy(output_.pixels[out.first_row], out.rows, out.row_count * OSC_CANVAS_WIDTH);
    for (uint32_t y = out.first_row; y < out.first_row + out.row_count; ++y) drawn_[y / 32] |= 1U << (y % 32);
    touched_ = true;
}
void BlockJob::finish(const OscOutput &out) {
    if (scope()) {
        if (touched_)
            for (uint32_t y = 0; y < OSC_CANVAS_HEIGHT; ++y)
                if (!(drawn_[y / 32] >> (y % 32) & 1)) std::memset(output_.pixels[y], 0, OSC_CANVAS_WIDTH);
        picture_ = touched_;
    } else {
        std::memcpy(output_.codes, out.codes, out.awg_count * sizeof *out.codes);
        codes_ = uint16_t(out.awg_count);
    }
    result_ = staged_;
    running_ = touched_ = false;
}
} // namespace openosc::plugin
#endif
