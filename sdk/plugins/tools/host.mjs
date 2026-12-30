// Runs a package on the computer as the instrument does: the same blocks, the same limits and the same
// checks of what comes back. A plugin that breaks a rule here is stopped on the instrument.
import {abi, named, namesOf, read, records, write} from "./abi.mjs";
import {checkText, fail, PluginError} from "./checks.mjs";
import {controlPorts, Extension} from "./extension.mjs";
import {features, isStream, unpack} from "./package.mjs";
import {canvas, stream} from "./picture.mjs";
import {StreamPage} from "./stream.mjs";
import {Module} from "./wasm.mjs";

export {PluginError};
// Keep the original exports for tools using the RGB332 canvas. A stream uses plugin.picture instead.
export const Width = canvas.width, Height = canvas.height;

const field = (record, name) => records[record].fields[name];
const samplesAt = field("OscInput", "samples").offset, rowsAt = field("OscOutput", "rows").offset;
const outputHead = ["first_row", "row_count", "awg_count", "readout_count", "readouts", "status"];
const none = new Uint8Array(0);

const contextFlags = named("OSC_CONTEXT_"), actions = named("OSC_ACTION_");
const saves = ["raw", "csv", "png"]; // Ways to do what the feature "save" allows.

const Runaway = 1e7; // A call is let run past the limit up to here, to tell the author how much it needs.

export class Plugin {
    // For an extension: `absent` lists the ports this instrument lacks, `store` is the private data of an earlier run.
    constructor(bytes, options) {
        const {manifest, module} = unpack(bytes);
        this.manifest = manifest;
        this.block = manifest.kind !== abi.OSC_KIND_SCALAR;
        this.extension = manifest.kind === abi.OSC_KIND_EXTENSION ? new Extension(manifest, options) : null;
        this.limit = this.block ? abi.OSC_STEP_INSTRUCTIONS : abi.OSC_EVAL_INSTRUCTIONS;
        this.counts = []; // The instructions of every call so far.
        const {exports} = new WebAssembly.Instance(new WebAssembly.Module(module.metered(Runaway)));
        this.exports = exports;
        this.memory = this.block ? new Uint8Array(exports[abi.OSC_MEMORY_EXPORT].buffer) : null;
        this.stream = isStream(manifest) ? new StreamPage(this.memory) : null;
        this.picture = this.stream ? stream : canvas;
        this.sequence = 0;
        this.extended = this.block && manifest.abiMinor > 1;
        this.clock = 0;    // now_ms of the last job.
        this.recorded = 0; // record_ms of the last record.
        this.dropped = 0;  // Jobs since the last finished record.
        this.shown = {...this.extension ? {} : {pixels: this.picture.blank()}, readouts: [], status: ""}; // On the instrument's screen.
    }

    // A feature of 0.2, or a port of an extension.
    has(name) { return this.extension ? this.extension.has(name) : (this.manifest.features & features[name]) !== 0; }
    get #acting() { return ["hold", "log", "save", ...this.extension ? controlPorts : []]; }
    get acts() { return this.#acting.some(name => this.has(name)); }
    #lacks(name) {
        if (!this.extension) return `plugin.json lacks the feature "${name}"`;
        return `${this.extension.wanted(name) ? "this instrument" : "plugin.json"} lacks the port "${name}"`;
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
        return [...all, ...Array(abi.OSC_BLOCK_PARAMS - all.length).fill(0)];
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
        if (this.block) fail(`This is ${this.extension ? "an extension" : "a block plugin"}.`);
        const result = this.#call(abi.OSC_EVAL_EXPORT, x, ...this.params(values).slice(0, abi.OSC_MAX_PARAMS));
        return Number.isFinite(result) ? result : NaN;
    }

    // One call over a prepared input: what the output block says and what the plugin asks for, checked. `previous` is the code
    // before the block.
    #step({params, ...input}, context, samples = none, other = none, previous = 0) {
        const {OSC_INPUT_OFFSET: at, OSC_OUTPUT_OFFSET: out, OSC_CONTEXT_OFFSET: beside, OSC_REQUEST_OFFSET: asked} = abi;
        write("OscInput", this.memory, at, {...input, params: params.slice(0, abi.OSC_MAX_PARAMS), count: samples.length});
        this.memory.set(samples, at + samplesAt);
        if (this.extended) {
            this.memory.fill(0, beside, beside + records.OscContext.bytes);
            write("OscContext", this.memory, beside, {...context, params, other});
            this.memory.fill(0, asked, asked + records.OscRequest.bytes);
        }
        this.extension?.place(this.memory, samples, input.offset, previous, input, context, other);
        this.stream?.prepare(input.step === 0);
        this.memory.fill(0, out, out + rowsAt);
        const status = this.#call(abi.OSC_STEP_EXPORT, samplesAt + samples.length) >>> 0;
        const request = this.extended ? read("OscRequest", this.memory, asked) : {actions: 0, awg_rate: 0};
        this.#checkStatus(status, input, request);
        const o = read("OscOutput", this.memory, out, outputHead);
        if (this.extension && (o.row_count || o.awg_count || request.awg_rate)) fail("An extension has no rows of a picture and no generator table: it draws with widgets.");
        const raw = (name, start, record) => checkText(this.memory, start + field(record, name).offset, field(record, name).count, name);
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
        const armed = (context.flags & contextFlags.armed) !== 0, done = status === abi.OSC_DONE;
        const format = this.stream?.process(done);
        return {status, output: o, format, readouts, request, control: this.extension?.accept(this.memory, {total: input.total, done, armed}) ?? null};
    }

    #checkStatus(status, {flags, channel, total}, {next_offset: next, actions: bits}) {
        const tick = flags & abi.OSC_INPUT_TICK, scope = channel !== 0, done = status === abi.OSC_DONE;
        if (status === abi.OSC_AGAIN || status === abi.OSC_SEEK) {
            if (!this.extended) fail('OSC_AGAIN and OSC_SEEK need "abi": "0.2" in plugin.json.');
            if (!scope || tick) fail(`OSC_AGAIN and OSC_SEEK are for the samples of a record. ${!tick ? "A generator table" : this.extension ? "Another event" : "A tick"} has none.`);
            if (status === abi.OSC_SEEK && next >= total) fail(`OSC_SEEK to sample ${next} of a record with ${total}.`);
        } else if (status === abi.OSC_MORE) {
            if (tick) fail(`${this.extension ? "An event" : "A tick"} is one call: return OSC_DONE.`);
            if (flags & abi.OSC_INPUT_LAST) fail("The plugin asks for more after the last block.");
        } else if (!done) fail(`The plugin stopped with error ${status}.`);
        if (!bits) return;
        const names = namesOf(actions, bits);
        if (!scope || bits >>> 0 !== names.reduce((sum, name) => sum + actions[name], 0)) fail(`The plugin asks for unknown actions: ${bits}.`);
        if (!done) fail(`The plugin asks for ${names.join(", ")} before OSC_DONE.`);
        for (const name of names) {
            const feature = saves.includes(name) ? "save" : name;
            if (!this.has(feature)) fail(`The plugin asks for "${name}", but ${this.#lacks(feature)}.`);
            if (tick && name !== "log") fail(`The plugin asks for "${name}" on ${this.extension ? "an event without a record" : "a tick"}. Only "log" is possible there.`);
        }
        if (names.filter(name => saves.includes(name)).length > 1) fail(`The plugin asks for ${names.join(", ")}: one file a record.`);
    }

    // The rows, the numbers and the line of one step, into `result`.
    #draw(result, {output, format, readouts}) {
        const {first_row: first, row_count: count} = output, {rows, height} = this.picture;
        if (count > rows || first + count > height) fail(`Rows ${first}+${count} do not fit the picture.`);
        if (result.pixels) this.picture.put(result.pixels, this.memory, first, count, format);
        if (readouts.length) result.readouts = readouts.filter(r => r.label);
        if (output.status) result.status = output.status;
    }

    /*
     * What all steps of a job see beside the samples, by the names of OscContext: now_ms, record_ms and dropped; the flags held,
     * armed and key; reference {low, high}, 160 codes each. Without now_ms a job comes 100 ms after the one before.
     */
    #context({now_ms = this.clock + 100, record_ms, dropped = this.dropped, held, armed, key, reference}) {
        this.clock = now_ms;
        for (const [name, value] of Object.entries({key, reference})) if (value && !this.has(name)) fail(`The input "${name}": ${this.#lacks(name)}.`);
        if (key && this.extension) fail('An extension gets its keys as events: event("key").');
        if (armed && !this.acts) fail(this.extension ? `The plugin has no port with an action to allow: ${this.#acting.join(", ")}.`
            : 'plugin.json lacks a feature with an action to allow: "hold", "log" or "save".');
        if (reference && ![reference.low, reference.high].every(codes => codes.length === canvas.width)) fail(`A reference has ${canvas.width} low and ${canvas.width} high codes.`);
        const flags = (held && contextFlags.held) | (armed && contextFlags.armed) | (key && contextFlags.key) | (reference && contextFlags.reference);
        return {now_ms, record_ms, dropped, flags, ref_low: reference?.low ?? none, ref_high: reference?.high ?? none};
    }

    // The channel a job is for: a 0.2 plugin can be switched to the other one.
    #channel(channel = this.manifest.source) {
        const {kind, source} = this.manifest;
        if (kind === abi.OSC_KIND_SCALAR || (!this.extension && (source === abi.OSC_SOURCE_AWG || source === abi.OSC_SOURCE_FACE))) fail("This plugin does not work on a Scope record.");
        if (channel !== source && !this.extended) fail("The channel of a 0.1 plugin is fixed.");
        if (![abi.OSC_SOURCE_SCOPE_CH1, abi.OSC_SOURCE_SCOPE_CH2].includes(channel)) fail(`There is no channel ${channel}.`);
        return channel;
    }

    /*
     * One job over a Scope record {samples, rate, secondsPerDiv, trigger, voltsPerCode, voltsOffset, amperes, other}: {pixels, readouts,
     * status, actions, steps}. `pixels` is 160x120 of RGB332 in bytes, for ABI 0.4 300x160 of RGB565 in a Uint16Array: tools/picture.mjs.
     * `other` is the second channel, {samples, voltsPerCode, voltsOffset, amperes}, for the feature "dual". The options are
     * `channel`, those of #context, `sequence` (the same number: the same record again) and `stopAfter`, which drops the job
     * after that many steps, as the instrument may.
     * An extension gives {readouts, status, actions, steps, trace, markers, packets, lost, widgets, control}.
     */
    scope(record, values, {stopAfter = Infinity, sequence = ++this.sequence, channel, ...state} = {}) {
        channel = this.#channel(channel);
        const {extension} = this;
        let size = extension?.blockSamples ?? abi.OSC_BLOCK_SAMPLES;
        if (extension?.has("trace")) size = Math.min(size, 32 * Math.ceil(record.samples.length / abi.OSC_TRACE_POINTS));
        if (extension && !this.has("record")) fail(`No records: ${this.#lacks("record")}.`);
        const total = record.samples.length, params = this.params(values), context = this.#context(state);
        extension?.beginRecord();
        this.recorded = context.record_ms ??= context.now_ms;
        const other = this.has("dual") ? record.other : undefined;
        if (other && other.samples.length !== total) fail("Both channels of a record have the same length.");
        if (other) Object.assign(context, {flags: context.flags | contextFlags.other, other_per_code: other.voltsPerCode ?? 0, other_offset: other.voltsOffset ?? 0});
        if (other?.amperes && extension) context.flags |= contextFlags.other_amperes;
        const result = {...extension ? {...extension.found, control: null} : {pixels: this.picture.blank()}, readouts: [], status: "", actions: [], steps: 0};
        let drew = false;
        for (let offset = 0; offset < total && result.steps < stopAfter;) {
            const step = result.steps++, last = offset + size >= total;
            if (step === abi.OSC_SCOPE_MAX_STEPS) fail(`The plugin did not finish a record in ${step} steps.`);
            const answer = this.#step({
                flags: (step ? 0 : abi.OSC_INPUT_FIRST) | (last ? abi.OSC_INPUT_LAST : 0) | (record.amperes ? abi.OSC_INPUT_AMPERES : 0),
                sequence, step, offset, total, channel, trigger: record.trigger ?? abi.OSC_NO_TRIGGER, awg_min_points: 0, awg_max_points: 0,
                sample_rate: record.rate, seconds_per_div: record.secondsPerDiv ?? 0,
                volts_per_code: record.voltsPerCode ?? 0, volts_offset: record.voltsOffset ?? 0, params,
            }, context, record.samples.subarray(offset, offset + size), other?.samples.subarray(offset, offset + size), record.samples[Math.max(offset - 1, 0)]);
            context.flags &= ~contextFlags.key; // One press, seen once.
            this.#draw(result, answer);
            drew ||= answer.output.row_count > 0;
            if (answer.status === abi.OSC_DONE) {
                result.actions = namesOf(actions, answer.request.actions);
                if (extension) Object.assign(result, {lost: extension.found.lost, widgets: extension.widgets, control: answer.control});
                this.dropped = 0;
                this.shown = {pixels: result.pixels, readouts: result.readouts, status: result.status};
                return result;
            }
            if (answer.status === abi.OSC_MORE) offset += size;
            else if (answer.status === abi.OSC_SEEK) offset = answer.request.next_offset;
        }
        if (result.steps) ++this.dropped;
        if (drew && !extension) this.shown.pixels = this.picture.blank(); // The instrument keeps one picture, and this job drew over it.
        return result;
    }

    // One call between two records, for the feature "ticks", with the options of scope(). What the plugin leaves alone stays on the screen.
    tick(values, options) {
        if (this.extension) fail('An extension gets events: event("timer").');
        if (!this.has("ticks")) fail('plugin.json lacks the feature "ticks".');
        return this.#idle({pixels: this.shown.pixels.slice()}, values, options).result;
    }

    /*
     * One event of an extension, with the options of scope(): {readouts, status, actions, steps, widgets, control}. `detail` by kind:
     *   start, timer   nothing. The instrument sends "start" before anything else.
     *   settings       nothing for new values, or {cursors: {a, b}} in samples for cursors that moved; null: they are gone.
     *   meter          {value, source: "dc_current", secondary, ms, sequence, held, auto, relative, ac, gap}. No value: an invalid reading.
     *   key            {key: 1..4}, F3 by default.
     *   command        {command: "text"}
     *   result         {result: "ok"}, the answer to the last `control`. One the user did not allow is denied in any case.
     *   fft            {hz, bands}: the width of a band and 64 amplitudes.
     */
    event(kind, detail = {}, values, {now_ms = this.clock + 100, ...options} = {}) {
        if (!this.extension) fail('Events need "abi": "0.3" or "0.5" in plugin.json.');
        this.extension.begin(kind, detail, now_ms);
        if (kind === "settings") Object.assign(this, {dropped: 0, shown: {readouts: [], status: ""}}); // Nothing of the old ones stays.
        const {result, control} = this.#idle({}, values, {...options, now_ms});
        return {...result, widgets: this.extension.widgets, control,
            ...(this.extension.has("cues") ? {cue: this.extension.options.cue(now_ms)} : {})};
    }

    // One call without samples, on top of what is shown.
    #idle(own, values, {channel, ...state} = {}) {
        channel = this.#channel(channel);
        const result = {...this.shown, ...own, actions: [], steps: 1}, context = this.#context(state);
        context.record_ms ??= this.recorded;
        const answer = this.#step({
            flags: abi.OSC_INPUT_FIRST | abi.OSC_INPUT_LAST | abi.OSC_INPUT_TICK, sequence: 0, step: 0, offset: 0, total: 0, channel,
            trigger: abi.OSC_NO_TRIGGER, awg_min_points: 0, awg_max_points: 0, sample_rate: 0, seconds_per_div: 0, volts_per_code: 0, volts_offset: 0,
            params: this.params(values),
        }, context);
        this.#draw(result, answer);
        result.actions = namesOf(actions, answer.request.actions);
        this.shown = {pixels: result.pixels, readouts: result.readouts, status: result.status};
        return {result, control: answer.control};
    }

    // One generator job for tables of `minimum` to `maximum` points: {codes, rate, readouts, status, steps}. rate 0: the present one.
    awg({minimum = 2, maximum = abi.OSC_AWG_MAX_POINTS} = {}, values) {
        if (this.manifest.kind !== abi.OSC_KIND_BLOCK || this.manifest.source !== abi.OSC_SOURCE_AWG) fail("This plugin does not make a generator table.");
        return this.#generate(values, minimum, maximum, false);
    }

    // A single A8 atlas, five digits across and two down. Reuse it for subsequent readings.
    face(values) {
        if (this.manifest.kind !== abi.OSC_KIND_BLOCK || this.manifest.source !== abi.OSC_SOURCE_FACE) fail("This plugin does not make a meter face.");
        return this.#generate(values, 0, 0, true);
    }

    #generate(values, minimum, maximum, face) {
        const params = this.params(values), sequence = ++this.sequence, context = this.#context({record_ms: 0});
        const result = {readouts: [], status: "", steps: 0, ...face ? {pixels: this.picture.blank()} : {codes: [], rate: 0}};
        for (;;) {
            const step = result.steps++, last = step + 1 === abi.OSC_AWG_MAX_STEPS;
            const {status, output, readouts, request} = this.#step({
                flags: (face ? abi.OSC_INPUT_FACE : 0) | (step ? 0 : abi.OSC_INPUT_FIRST) | (last ? abi.OSC_INPUT_LAST : 0),
                sequence, step, offset: 0, total: 0, channel: 0,
                trigger: abi.OSC_NO_TRIGGER, awg_min_points: minimum, awg_max_points: maximum,
                sample_rate: 0, seconds_per_div: 0, volts_per_code: 0, volts_offset: 0, params,
            }, context);
            if (face) {
                this.#draw(result, {output, readouts});
                if (status === abi.OSC_DONE) return result;
                continue;
            }
            if (readouts.length) result.readouts = readouts.filter(r => r.label);
            if (output.status) result.status = output.status;
            if (status === abi.OSC_MORE) continue;
            const count = output.awg_count;
            if (count && (count < minimum || count > maximum)) fail(`The table has ${count} points. This instrument plays ${minimum} to ${maximum}.`);
            result.codes = read("OscOutput", this.memory, abi.OSC_OUTPUT_OFFSET, ["codes"]).codes.slice(0, count);
            const wrong = result.codes.findIndex(code => code > abi.OSC_AWG_MAX_CODE);
            if (wrong >= 0) fail(`Point ${wrong} is ${result.codes[wrong]}. The highest code is ${abi.OSC_AWG_MAX_CODE}.`);
            if (count) result.rate = request.awg_rate;
            return result;
        }
    }
}
