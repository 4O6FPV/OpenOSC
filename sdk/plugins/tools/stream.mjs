// ABI 0.4 between two steps of a job: the instrument samples, filters and measures bytes of the plugin's page.
import {abi, read, records, write} from "./abi.mjs";
import {fail} from "./checks.mjs";
import {isFormat} from "./picture.mjs";

const {OSC_STREAM_OFFSET: requestAt, OSC_STREAM_RESULT_OFFSET: resultAt} = abi;
const resultEnd = resultAt + records.OscStreamResult.bytes;
const One = 65536; // One byte of the source in `stride`.
const MaxBias = 65536;

function checkRange(what, value, low, high) {
    if (value < low || value > high) fail(`OscStream.${what} is ${value}. It must be from ${low} to ${high}.`);
}

// What OscStreamResult says about the bytes OscStream asks for.
function measure(memory, {count, source, stride, taps, bias, weights, threshold}) {
    checkRange("count", count, 0, abi.OSC_BLOCK_SAMPLES);
    checkRange("taps", taps, 0, abi.OSC_STREAM_TAPS);
    checkRange("bias", bias, -MaxBias, MaxBias);
    checkRange("threshold", threshold, 0, 255);
    const at = i => source + Math.floor(i * stride / One), end = at(count - 1) + Math.max(taps, 1);
    if (end > abi.OSC_MEMORY_BYTES) fail(`OscStream reads bytes ${source} to ${end - 1}. The page has ${abi.OSC_MEMORY_BYTES}.`);
    if (source < resultEnd && end > resultAt) fail(`OscStream reads bytes ${source} to ${end - 1}, over OscStreamResult at ${resultAt} to ${resultEnd - 1}.`);
    const used = weights.slice(0, taps), samples = new Uint8Array(abi.OSC_BLOCK_SAMPLES), given = samples.subarray(0, count);
    for (let i = 0; i < count; ++i) {
        const from = at(i);
        given[i] = taps ? Math.min(Math.max(used.reduce((sum, weight, j) => sum + weight * memory[from + j], bias + 128) >> 8, 0), 255) : memory[from];
    }
    const crossing = given.findIndex((sample, i) => i > 0 && given[i - 1] < threshold && sample >= threshold);
    return {minimum: Math.min(...given), maximum: Math.max(...given), sum: given.reduce((a, b) => a + b, 0), crossing: Math.max(crossing, 0), samples};
}

export class StreamPage {
    #memory;
    constructor(memory) { this.#memory = memory; }

    // Before a step. The first one of a job sees no result.
    prepare(first) {
        this.#memory.fill(0, requestAt, requestAt + records.OscStream.bytes);
        if (first) this.#clearResult();
    }

    // After a step: leaves the result for the next one and returns the format of the rows.
    process(done) {
        const request = read("OscStream", this.#memory, requestAt);
        if (!isFormat(request.format)) fail(`OscStream.format is ${request.format}: there is no such format of rows.`);
        if (done && request.count) fail("OscStream.count must be 0 with OSC_DONE: no step follows to see the result.");
        if (request.count) write("OscStreamResult", this.#memory, resultAt, measure(this.#memory, request));
        else this.#clearResult();
        return request.format;
    }

    #clearResult() { this.#memory.fill(0, resultAt, resultEnd); }
}
