#pragma once
#include "openosc/plugin/runtime.hpp"
#include "openosc/plugin/extension.hpp"
#include "openosc/plugin/stream.hpp"
#include <new>
#include "openosc/plugin/abi.h"

namespace openosc::plugin {
// One job of the block profile (abi.h): the steps over the module's page, each answer checked before any of
// it is used. The picture is drawn in place, row by row, over the one before (the memory holds one), and
// the rows a job never gave are black when it is done. The numbers, the line and the table change at the end
// of the job alone.
//
// ABI 0.2 adds the context, the requests and steps that repeat a block or jump. A 0.1 module's page has
// neither area: what lies there is never written or read. A tick (OSC_INPUT_TICK) is a job of one call without
// samples that changes only what it gives.
class BlockJob {
public:
    struct Result {
        OscReadout readouts[OSC_READOUTS];
        uint32_t readoutCount;
        char status[sizeof(OscOutput::status)];
    };
    union Output {
        Extension extension;
        Output() {}
        uint8_t pixels[OSC_CANVAS_HEIGHT][OSC_CANVAS_WIDTH];
        uint16_t codes[OSC_AWG_MAX_POINTS];
    };
    static_assert(sizeof(Output) == OSC_CANVAS_HEIGHT * OSC_CANVAS_WIDTH, "Extensions share the canvas");
    Extension &install(uint32_t ports, unsigned minor = 3) { return *new (&output_->extension) Extension(ports, minor); }
    void previous(uint8_t code) { previous_ = code; }
    enum class Step : uint8_t { More, Done, Failed };
    explicit BlockJob(Output &output) : output_(&output) {}
#ifdef OPENOSC_GD32H737
    BlockJob() = default;
    void bind(Output *output) { clear(); output_ = output; }
#endif

    // A new job of a module of ABI 0.`minor` with OSC_FEATURE_*: what all its steps share goes into the cleared
    // input() of prepare() (flags with OSC_INPUT_AMPERES, _TICK or _FACE alone) and into context(), then begin().
    // prepare() abandons a job under way.
    OscInput &prepare(uint8_t minor = 1, uint8_t features = 0);
    void begin();
    bool running() const { return running_; }
    const OscInput &input() const { return input_; }
    // Cleared by prepare() but for `dropped` and the reference, which stays until another one is put there.
    OscContext &context() { return context_; }
    // The next block's place in the record, and where its codes go in the module's page.
    uint32_t offset() const { return input_.offset; }
    uint32_t samples() const;
    static uint8_t *samples(Runtime &runtime);
    // The other channel's: to be put there before every step of a job whose context has OSC_CONTEXT_OTHER.
    static uint8_t *others(Runtime &runtime);
    // One call of the module over the block put there. Failed: error(); the caller unloads the module.
    Step step(Runtime &runtime);
    // Ends the job under way without a result. A picture it has begun to draw over is gone.
    void abandon();
    void clear(); // No job, no result.

    const Result &result() const { return result_; } // Of the last job done.
    bool changed() const { return changed_; }        // It is another one than before, or drew.
    uint32_t actions() const { return actions_; }    // OSC_ACTION_* it asked for, all of them declared.
    const uint8_t *pixels() const { return picture_ && !stream_.history ? output_->pixels[0] : nullptr; }
    void stream(uint8_t *history) {
        clear();
        stream_ = {history, history ? reinterpret_cast<uint8_t *>(&output_->pixels) : nullptr};
    }
    bool streaming() const { return stream_.history != nullptr; }
    bool picture() const { return picture_; }
    StreamFrame frame() const { return picture_ ? stream_ : StreamFrame{}; }
    const uint16_t *codes() const { return output_ ? output_->codes : nullptr; }
    unsigned codeCount() const { return codes_; }
    uint32_t codeRate() const { return codeRate_; } // OscRequest::awg_rate with them.
    const char *error() const { return error_; }

private:
    bool scope() const { return input_.channel != 0; }
    bool pictureJob() const { return scope() || (input_.flags & OSC_INPUT_FACE); }
    bool tick() const { return input_.flags & OSC_INPUT_TICK; }
    void place(uint8_t *page, uint32_t count, bool last) const;
    const char *check(const OscOutput &output, bool done) const;
    const char *check(const OscRequest &request, uint32_t status) const;
    bool draw(const OscOutput &output, uint8_t *page);
    void finish(const OscOutput &output, const OscRequest &request);
    Step fail(const char *reason) { error_ = reason; abandon(); return Step::Failed; }
    Output *output_ = nullptr;
    OscInput input_{};     // Without samples: they go straight into the page.
    OscContext context_{}; // Without `other`, for the same reason.
    Result staged_{}, result_{};
    StreamFrame stream_;
    uint32_t drawn_[(OSC_STREAM_HEIGHT + 31) / 32]{}; // The rows this job has given.
    uint32_t dropped_ = 0; // Jobs abandoned since a record was done.
    uint32_t actions_ = 0, codeRate_ = 0;
    const char *error_ = "";
    char message_[40]{};
    uint16_t codes_ = 0;
    bool extensionJob() const { return minor_ == 3 || minor_ == 5; }
    uint8_t minor_ = 1, features_ = 0, previous_ = 0;
    bool running_ = false, touched_ = false, picture_ = false, changed_ = false;
};
} // namespace openosc::plugin
