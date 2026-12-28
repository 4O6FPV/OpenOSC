#pragma once
#include "openosc/plugin/runtime.hpp"
#include "openosc/plugin/abi.h"

namespace openosc::plugin {
// One job of the block profile (abi.h): the steps over the module's page, each answer checked before any of
// it is used. The picture is drawn in place, row by row, over the one before (the memory holds one), and
// the rows a job never gave are black when it is done. The numbers, the line and the table change at the end
// of the job alone.
class BlockJob {
public:
    struct Result {
        OscReadout readouts[OSC_READOUTS];
        uint32_t readoutCount;
        char status[sizeof(OscOutput::status)];
    };
    union Output {
        uint8_t pixels[OSC_CANVAS_HEIGHT][OSC_CANVAS_WIDTH];
        uint16_t codes[OSC_AWG_MAX_POINTS];
    };
    enum class Step : uint8_t { More, Done, Failed };
    explicit BlockJob(Output &output) : output_(output) {}

    // A new job: what all its steps share goes into the cleared input() of prepare() (flags with
    // OSC_INPUT_AMPERES alone), then begin(). prepare() abandons a job under way.
    OscInput &prepare();
    void begin();
    bool running() const { return running_; }
    const OscInput &input() const { return input_; }
    // The next block's place in the record, and where its codes go in the module's page.
    uint32_t offset() const { return input_.offset; }
    uint32_t samples() const;
    static uint8_t *samples(Runtime &runtime);
    // One call of the module over the block put there. Failed: error(); the caller unloads the module.
    Step step(Runtime &runtime);
    // Ends the job under way without a result. A picture it has begun to draw over is gone.
    void abandon();
    void clear(); // No job, no result.

    const Result &result() const { return result_; } // Of the last job done.
    const uint8_t *pixels() const { return picture_ ? output_.pixels[0] : nullptr; }
    unsigned codeCount() const { return codes_; }
    const char *error() const { return error_; }

private:
    bool scope() const { return input_.channel != 0; }
    const char *check(const OscOutput &output, bool done) const;
    void draw(const OscOutput &output);
    void finish(const OscOutput &output);
    Step fail(const char *reason) { error_ = reason; abandon(); return Step::Failed; }
    Output &output_;
    OscInput input_{}; // Without samples: they go straight into the page.
    Result staged_{}, result_{};
    uint32_t drawn_[(OSC_CANVAS_HEIGHT + 31) / 32]{}; // The rows this job has given.
    const char *error_ = "";
    char message_[40]{};
    uint16_t codes_ = 0;
    bool running_ = false, touched_ = false, picture_ = false;
};
} // namespace openosc::plugin
