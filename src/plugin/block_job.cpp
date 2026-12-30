#if OPENOSC_PLUGINS
#include "openosc/plugin/block_job.hpp"
#include "openosc/plugin/text.hpp"
#include "stream_processor.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace openosc::plugin {
namespace {
constexpr size_t InputHead = offsetof(OscInput, samples), OutputHead = offsetof(OscOutput, rows);
constexpr uint32_t FileActions = OSC_ACTION_RAW | OSC_ACTION_CSV | OSC_ACTION_PNG;
// The module's own writes and the host's never overlap in time: it runs only inside Runtime::step().
OscInput &inputOf(uint8_t *page) { return *reinterpret_cast<OscInput *>(page + OSC_INPUT_OFFSET); }
OscContext &contextOf(uint8_t *page) { return *reinterpret_cast<OscContext *>(page + OSC_CONTEXT_OFFSET); }
OscRequest &requestOf(uint8_t *page) { return *reinterpret_cast<OscRequest *>(page + OSC_REQUEST_OFFSET); }
OscOutput &outputOf(uint8_t *page) { return *reinterpret_cast<OscOutput *>(page + OSC_OUTPUT_OFFSET); }
} // namespace

uint8_t *BlockJob::samples(Runtime &runtime) { return inputOf(runtime.memory()).samples; }
uint8_t *BlockJob::others(Runtime &runtime) { return contextOf(runtime.memory()).other; }
uint32_t BlockJob::samples() const {
    uint32_t count = std::min<uint32_t>(OSC_BLOCK_SAMPLES, input_.total - input_.offset);
    if (extensionJob()) {
        const auto &extension = output_->extension;
        if (extension.has(OSC_PORT_EDGES)) count = std::min<uint32_t>(count, OSC_MAX_EDGES);
        // A uniformly sampled full-width trace fits the reply and instruction limit in one pass.
        if (extension.has(OSC_PORT_TRACE)) {
            const uint32_t stride = (input_.total + OSC_TRACE_POINTS - 1) / OSC_TRACE_POINTS;
            count = std::min(count, stride * 32);
        }
    }
    return count;
}
OscInput &BlockJob::prepare(uint8_t minor, uint8_t features) {
    abandon();
    minor_ = minor; features_ = features;
    std::memset(&input_, 0, sizeof input_);
    std::memset(&context_, 0, offsetof(OscContext, ref_low));
    context_.dropped = dropped_;
    return input_;
}
void BlockJob::begin() {
    // A tick goes on from the last result.
    staged_ = tick() ? result_ : Result{};
    std::memset(drawn_, tick() && picture_ ? 0xFF : 0, sizeof drawn_);
    running_ = true;
}
void BlockJob::abandon() {
    if (running_ && scope() && !tick()) ++dropped_;
    if (touched_) picture_ = false; // Rows of two jobs.
    running_ = touched_ = false;
}
void BlockJob::clear() {
    abandon();
    picture_ = false;
    codes_ = 0;
    codeRate_ = dropped_ = 0;
    result_ = {};
}
// The host's side of the page, fresh in every call: nothing the module left there counts.
void BlockJob::place(uint8_t *page, uint32_t count, bool last) const {
    OscInput &in = inputOf(page);
    std::memcpy(&in, &input_, InputHead);
    in.flags = input_.flags | (input_.step ? 0U : unsigned(OSC_INPUT_FIRST)) | (last ? unsigned(OSC_INPUT_LAST) : 0U);
    in.count = count;
    std::memset(&outputOf(page), 0, OutputHead);
    if (minor_ < 2) return;
    OscContext &context = contextOf(page);
    std::memcpy(&context, &context_, offsetof(OscContext, other));
    if (input_.step) context.flags &= ~uint32_t(OSC_CONTEXT_KEY);
    const uint32_t others = context_.flags & OSC_CONTEXT_OTHER ? count : 0;
    std::memset(context.other + others, 0, sizeof context.other - others);
    std::memcpy(context.ref_low, context_.ref_low, sizeof context.ref_low);
    std::memcpy(context.ref_high, context_.ref_high, sizeof context.ref_high);
    std::memset(&requestOf(page), 0, sizeof(OscRequest));
}
BlockJob::Step BlockJob::step(Runtime &runtime) {
    uint8_t *page = runtime.memory();
    const uint32_t count = scope() ? samples() : 0;
    const bool last = scope() ? input_.offset + count == input_.total : input_.step + 1 == OSC_AWG_MAX_STEPS;
    place(page, count, last);
    if (minor_ == 4) {
        if (!streaming() || !scope()) return fail("Open the stream picture first");
        StreamProcessor(page).prepare(input_.step == 0);
    }
    if (extensionJob()) output_->extension.prepare(page, inputOf(page), previous_);
    uint32_t status = 0;
    if (!runtime.step(InputHead + count, status)) return fail(runtime.error());
    if (status > uint32_t(minor_ >= 2 && scope() ? OSC_SEEK : OSC_MORE)) {
        std::snprintf(message_, sizeof message_, "The module gave up: code %lu", (unsigned long)status);
        return fail(message_);
    }
    const OscOutput &out = outputOf(page);
    const OscRequest request = minor_ >= 2 ? requestOf(page) : OscRequest{};
    const bool done = status == OSC_DONE;
    if (!done && (tick() || (status == OSC_MORE && last))) return fail("The module did not finish its last step");
    if (const char *reason = check(out, done)) return fail(reason);
    if (const char *reason = check(request, status)) return fail(reason);
    if (minor_ == 4 && !StreamProcessor(page).process(done)) return fail("Invalid stream request");
    if (extensionJob()) {
        if (out.row_count || out.awg_count || request.awg_rate) return fail("Use typed extension outputs");
        if (const char *why = output_->extension.accept(page, input_, done, context_.flags & OSC_CONTEXT_ARMED))
            return fail(why);
    }
    if (out.readout_count) {
        staged_.readoutCount = 0;
        for (unsigned i = 0; i < out.readout_count; ++i)
            if (out.readouts[i].label[0]) staged_.readouts[staged_.readoutCount++] = out.readouts[i]; // Without a label: hidden.
    }
    if (out.status[0]) std::memcpy(staged_.status, out.status, sizeof staged_.status);
    if (pictureJob() && out.row_count && !draw(out, page)) return fail("Invalid stream plane");
    if (done) { finish(out, request); return Step::Done; }
    ++input_.step;
    if (status == OSC_MORE) input_.offset += count;
    else if (status == OSC_SEEK) input_.offset = request.next_offset;
    return Step::More;
}
// The module wrote it: nothing in it is trusted. The same rules as the SDK's own host (sdk/plugins/tools/
// host.mjs), so what passes there runs here: the fields of the other profile, and a table before the end,
// are not read.
const char *BlockJob::check(const OscOutput &out, bool done) const {
    if (pictureJob()) {
        const unsigned rows = minor_ == 4 ? OSC_STREAM_ROWS : OSC_OUTPUT_ROWS;
        const unsigned height = minor_ == 4 ? OSC_STREAM_HEIGHT : OSC_CANVAS_HEIGHT;
        if (out.row_count > rows || out.first_row > height - out.row_count) return "The module drew outside its picture";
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
// The same for what only 0.2 has. An action needs its feature whether or not the user lets it through.
const char *BlockJob::check(const OscRequest &request, uint32_t status) const {
    if (request.actions && (!scope() || status != OSC_DONE)) return "Actions require a finished Scope job";
    if (status == OSC_SEEK && request.next_offset >= input_.total) return "The module asked for samples past the record";
    if (status != OSC_DONE && input_.step + 1 >= OSC_SCOPE_MAX_STEPS) return "The module takes too many steps";
    uint32_t allowed = features_ & OSC_FEATURE_LOG ? OSC_ACTION_LOG : 0;
    if (!tick()) allowed |= (features_ & OSC_FEATURE_HOLD ? OSC_ACTION_HOLD : 0) | (features_ & OSC_FEATURE_SAVE ? FileActions : 0);
    if (request.actions & ~allowed) return "The module asked for an action it may not have";
    const uint32_t file = request.actions & FileActions;
    return file & (file - 1) ? "The module asked for two files at once" : nullptr;
}
bool BlockJob::draw(const OscOutput &out, uint8_t *page) {
    if (minor_ == 4) {
        if (!StreamProcessor(page).draw(stream_, out)) return false;
    } else std::memcpy(output_->pixels[out.first_row], out.rows, out.row_count * OSC_CANVAS_WIDTH);
    for (uint32_t y = out.first_row; y < out.first_row + out.row_count; ++y) drawn_[y / 32] |= 1U << (y % 32);
    touched_ = true;
    return true;
}
void BlockJob::finish(const OscOutput &out, const OscRequest &request) {
    changed_ = touched_ || std::memcmp(&staged_, &result_, sizeof staged_);
    if (extensionJob()) {
        changed_ = true;
        if (!tick()) dropped_ = 0;
        actions_ = request.actions;
    } else if (pictureJob()) {
        if (touched_) {
            const unsigned height = minor_ == 4 ? OSC_STREAM_HEIGHT : OSC_CANVAS_HEIGHT;
            for (unsigned y = 0; y < height; ++y) {
                if (drawn_[y / 32] >> (y % 32) & 1) continue;
                if (minor_ == 4) std::memset(stream_.row(y), 0, StreamFrame::RowBytes);
                else std::memset(output_->pixels[y], 0, OSC_CANVAS_WIDTH);
            }
        }
        picture_ = touched_ || (tick() && picture_);
        if (!tick()) dropped_ = 0;
        actions_ = request.actions;
    } else {
        std::memcpy(output_->codes, out.codes, out.awg_count * sizeof *out.codes);
        codes_ = uint16_t(out.awg_count);
        codeRate_ = codes_ ? request.awg_rate : 0;
    }
    result_ = staged_;
    running_ = touched_ = false;
}
} // namespace openosc::plugin
#endif
