// Runs a package on the computer as the instrument does: the same blocks, the same limits and the same
// checks of what comes back. A plugin that breaks a rule here is stopped on the instrument.
import {abi, read, records, write} from "./abi.mjs";
import {unpack} from "./package.mjs";
import {Module} from "./wasm.mjs";

export class PluginError extends Error {}
const fail = message => { throw new PluginError(message); };

const field = (record, name) => records[record].fields[name];
const samplesAt = field("OscInput", "samples").offset, rowsAt = field("OscOutput", "rows").offset;
export const Width = abi.OSC_CANVAS_WIDTH, Height = abi.OSC_CANVAS_HEIGHT;

const Runaway = 1e7; // A call is let run past the limit up to here, to tell the author how much it needs.

export class Plugin {
    constructor(bytes) {
        const {manifest, module} = unpack(bytes);
        this.manifest = manifest;
        this.block = manifest.kind === abi.OSC_KIND_BLOCK;
        this.limit = this.block ? abi.OSC_STEP_INSTRUCTIONS : abi.OSC_EVAL_INSTRUCTIONS;
        this.counts = []; // The instructions of every call so far.
        const {exports} = new WebAssembly.Instance(new WebAssembly.Module(module.metered(Runaway)));
        this.exports = exports;
        this.memory = this.block ? new Uint8Array(exports[abi.OSC_MEMORY_EXPORT].buffer) : null;
        this.sequence = 0;
    }

    get peak() { return this.counts.reduce((a, b) => Math.max(a, b), 0); }

    // The settings by position, the package's own values where none is given.
    params(values = []) {
        if (values.length > this.manifest.params.length) fail(`The plugin has ${this.manifest.params.length} settings.`);
        const all = this.manifest.params.map((p, i) => {
            const value = values[i] ?? p.initial;
            if (!(value >= p.low && value <= p.high)) fail(`"${p.label}" must be from ${p.low} to ${p.high}.`);
            return value;
        });
        return [...all, ...Array(abi.OSC_MAX_PARAMS - all.length).fill(0)];
    }

    #call(name, ...args) {
        const counter = this.exports[Module.Count];
        counter.value = 0;
        const call = this.counts.length + 1;
        let result;
        try {
            result = this.exports[name](...args);
        } catch (error) {
            fail(`Call ${call} ${counter.value > Runaway ? "does not come to an end" : `failed: ${error.message}`}.`);
        }
        this.counts.push(counter.value);
        if (counter.value > this.limit) fail(`Call ${call} takes ${counter.value} instructions. The limit is ${this.limit}.`);
        return result;
    }

    // The scalar result for one reading; NaN for "no value".
    evaluate(x, values) {
        if (this.block) fail("This is a block plugin.");
        const result = this.#call(abi.OSC_EVAL_EXPORT, x, ...this.params(values));
        return Number.isFinite(result) ? result : NaN;
    }

    // One call over a prepared input: what the output block says, checked, with `more`.
    #step(input, samples) {
        const {OSC_INPUT_OFFSET: at, OSC_OUTPUT_OFFSET: out} = abi;
        write("OscInput", this.memory, at, {...input, count: samples.length});
        this.memory.set(samples, at + samplesAt);
        this.memory.fill(0, out, out + rowsAt);
        const status = this.#call(abi.OSC_STEP_EXPORT, samplesAt + samples.length) >>> 0;
        if (status !== abi.OSC_DONE && status !== abi.OSC_MORE) fail(`The plugin stopped with error ${status}.`);
        const more = status === abi.OSC_MORE;
        if (more && input.flags & abi.OSC_INPUT_LAST) fail("The plugin asks for more after the last block.");
        const o = read("OscOutput", this.memory, out);
        const raw = (name, start, record) => this.#text(start + field(record, name).offset, field(record, name).count, name);
        raw("status", out, "OscOutput");
        if (o.readout_count > abi.OSC_READOUTS) fail("readout_count is too high.");
        const readouts = o.readouts.slice(0, o.readout_count);
        readouts.forEach((r, i) => {
            const start = out + field("OscOutput", "readouts").offset + i * records.OscReadout.bytes;
            raw("label", start, "OscReadout");
            raw("unit", start, "OscReadout");
            if (r.decimals > abi.OSC_MAX_DECIMALS) fail(`Readout "${r.label}" asks for ${r.decimals} decimals.`);
            if (Math.abs(r.value) === Infinity) fail(`Readout "${r.label}" is infinite.`);
        });
        return {more, output: o, readouts};
    }

    #text(start, size, name) {
        const bytes = this.memory.subarray(start, start + size), end = bytes.indexOf(0);
        if (end < 0) fail(`The output field "${name}" has no NUL.`);
        if (bytes.subarray(0, end).some(b => b < 0x20 || b > 0x7e)) fail(`The output field "${name}" is not printable ASCII.`);
    }

    // One job over a Scope record {samples, rate, secondsPerDiv, trigger, voltsPerCode, voltsOffset, amperes}: {pixels,
    // readouts, status, steps}. `stopAfter` drops the job after that many steps, as the instrument may.
    scope(record, values, {stopAfter = Infinity, sequence = ++this.sequence} = {}) {
        const {kind, source} = this.manifest;
        if (kind !== abi.OSC_KIND_BLOCK || source === abi.OSC_SOURCE_AWG) fail("This plugin does not work on a Scope record.");
        const total = record.samples.length, params = this.params(values), size = abi.OSC_BLOCK_SAMPLES;
        const result = {pixels: new Uint8Array(Width * Height), readouts: [], status: "", steps: 0};
        for (let offset = 0; offset < total && result.steps < stopAfter; offset += size) {
            const last = offset + size >= total;
            const {more, output, readouts} = this.#step({
                flags: (offset ? 0 : abi.OSC_INPUT_FIRST) | (last ? abi.OSC_INPUT_LAST : 0) | (record.amperes ? abi.OSC_INPUT_AMPERES : 0),
                sequence, step: result.steps++, offset, total,
                channel: source, trigger: record.trigger ?? abi.OSC_NO_TRIGGER, awg_min_points: 0, awg_max_points: 0,
                sample_rate: record.rate, seconds_per_div: record.secondsPerDiv ?? 0,
                volts_per_code: record.voltsPerCode ?? 0, volts_offset: record.voltsOffset ?? 0, params,
            }, record.samples.subarray(offset, offset + size));
            const {first_row: first, row_count: count} = output;
            if (count > abi.OSC_OUTPUT_ROWS || first > Height || first + count > Height) fail(`Rows ${first}+${count} do not fit the picture.`);
            result.pixels.set(output.rows.subarray(0, count * Width), first * Width);
            if (readouts.length) result.readouts = readouts.filter(r => r.label);
            if (output.status) result.status = output.status;
            if (!more) return result;
        }
        return result;
    }

    // One generator job for tables of `minimum` to `maximum` points: {codes, readouts, status, steps}.
    awg({minimum = 2, maximum = abi.OSC_AWG_MAX_POINTS} = {}, values) {
        if (this.manifest.kind !== abi.OSC_KIND_BLOCK || this.manifest.source !== abi.OSC_SOURCE_AWG) fail("This plugin does not make a generator table.");
        const params = this.params(values), sequence = ++this.sequence, result = {codes: [], readouts: [], status: "", steps: 0};
        for (;;) {
            const step = result.steps++, last = step + 1 === abi.OSC_AWG_MAX_STEPS;
            const {more, output, readouts} = this.#step({
                flags: (step ? 0 : abi.OSC_INPUT_FIRST) | (last ? abi.OSC_INPUT_LAST : 0), sequence, step, offset: 0, total: 0, channel: 0,
                trigger: abi.OSC_NO_TRIGGER, awg_min_points: minimum, awg_max_points: maximum,
                sample_rate: 0, seconds_per_div: 0, volts_per_code: 0, volts_offset: 0, params,
            }, new Uint8Array(0));
            if (readouts.length) result.readouts = readouts.filter(r => r.label);
            if (output.status) result.status = output.status;
            if (more) continue;
            const count = output.awg_count;
            if (count && (count < minimum || count > maximum)) fail(`The table has ${count} points. This instrument plays ${minimum} to ${maximum}.`);
            result.codes = output.codes.slice(0, count);
            const wrong = result.codes.findIndex(code => code > abi.OSC_AWG_MAX_CODE);
            if (wrong >= 0) fail(`Point ${wrong} is ${result.codes[wrong]}. The highest code is ${abi.OSC_AWG_MAX_CODE}.`);
            return result;
        }
    }
}
