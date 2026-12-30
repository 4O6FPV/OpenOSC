// What the event ABI adds to a step, as src/plugin/extension.cpp does it: the event beside the blocks of 0.2, and the checks of the
// typed answer. A change of the rules there has to be made here too.
import {abi, bitsOf, items, named, read, records, write} from "./abi.mjs";
import {Options} from "./cues.mjs";
import {checkText, fail} from "./checks.mjs";
import {grantedPorts, ports, sources} from "./package.mjs";

const without = (names, unwanted) => Object.fromEntries(Object.entries(names).filter(([name]) => name !== unwanted));
export const eventKinds = without(named("OSC_EVENT_"), "offset");
export const answers = named("OSC_RESULT_");
const meterFlags = without(named("OSC_METER_"), "indicator"); // That one belongs to a scalar plugin.
const operations = named("OSC_CONTROL_"), widgetKinds = named("OSC_WIDGET_");
const nameOf = (names, value) => Object.keys(names).find(name => names[name] === value);
const pick = (names, name, what) => Object.hasOwn(names, name) ? names[name] : fail(`${what} must be one of ${Object.keys(names).join(", ")}.`);

export const controlPorts = ["capture", "single", "generator", "range"];
const permissions = {timebase: ["capture"], trigger: ["capture"], auto: ["capture"], range: ["range"], single: ["single"], frequency: ["generator"], restore: controlPorts};
const meterSources = Object.fromEntries(Object.entries(sources).filter(([, {kind}]) => kind === abi.OSC_KIND_SCALAR).map(([name, {source}]) => [name, source]));
const MeterGapMs = 2000, Middle = 128, Keys = 4;
const replyHead = ["control", "point_count", "marker_count", "packet_count", "widget_count", "store_size", "clear_panel"];

export class Extension {
    constructor(manifest, {absent, store = []} = {}) {
        this.options = manifest.abiMinor === 5 ? new Options() : null;
        this.instrument = {raw_value: NaN};
        this.declared = manifest.requires | manifest.optional;
        this.ports = grantedPorts(manifest, absent);
        // What every event carries, whatever its kind.
        this.state = {ports: this.ports, cursor_a: abi.OSC_NO_TRIGGER, cursor_b: abi.OSC_NO_TRIGGER, meter_value: NaN, meter_secondary: NaN, store_size: 0};
        this.current = {};
        this.store = new Uint8Array(abi.OSC_STORE_BYTES);
        if (store.length > this.store.length) fail(`The private data has ${store.length} bytes. The limit is ${this.store.length}.`);
        if (store.length && !this.has("store")) fail('The private data needs the port "store".');
        this.store.set(store);
        this.state.store_size = store.length;
        this.widgets = [];
        this.control = null; // The request without an answer yet.
        this.gap = true;
        this.#clear();
    }

    has(port) { return (this.ports & ports[port]) !== 0; }
    wanted(port) { return (this.declared & ports[port]) !== 0; }
    get blockSamples() { return this.has("edges") ? abi.OSC_MAX_EDGES : abi.OSC_BLOCK_SAMPLES; }
    get saved() { return this.store.slice(0, this.state.store_size); }

    #clear() { this.found = {trace: [], markers: [], packets: [], lost: 0}; }
    #need(port, what) { if (!this.has(port)) fail(`${what} without the port "${port}".`); }

    // The instrument answers a request before it sends anything else. Only new settings may come before a refusal.
    #answered(kind) {
        if (this.control && kind !== "result" && !(this.control.denied && kind === "settings")) fail(`The request "${this.control.op}" waits for its answer: event("result") comes first.`);
    }
    beginRecord() {
        this.#answered("record");
        this.current = {kind: eventKinds.record};
        this.edgeOffset = 0;
        this.edgeStart = undefined;
        this.#clear();
    }
    // {a, b}: record indices; null: the cursors are gone.
    setCursors(cursors) {
        this.#need("cursors", "Cursors");
        const {a = abi.OSC_NO_TRIGGER, b = abi.OSC_NO_TRIGGER} = cursors ?? {};
        Object.assign(this.state, {cursor_a: a, cursor_b: b});
    }

    // The next event, for one call. `detail` by kind: Plugin.event().
    begin(kind, detail, now_ms) {
        const number = pick(eventKinds, kind, "An event");
        if (kind === "record") fail("A record is a job of scope().");
        this.#answered(kind);
        if (Object.hasOwn(ports, kind)) this.#need(kind, `The event "${kind}"`);
        this.current = {kind: number, ...this[`_${kind}`]?.(detail, now_ms)};
    }
    _settings({cursors}) {
        if (cursors !== undefined) return this.setCursors(cursors);
        this.widgets = [];
        if (this.options) { this.options.reset(); this.options.rules = []; }
        this.gap = true;
    }
    _key({key = 3}) {
        if (!Number.isInteger(key) || key < 1 || key > Keys) fail(`The key must be from 1 to ${Keys}.`);
        return {key};
    }
    _command({command}) {
        const limit = records.OscEvent.fields.command.count;
        if (typeof command !== "string" || !/^[ -~]+$/.test(command) || command.length >= limit) fail(`A command has 1 to ${limit - 1} printable ASCII characters.`);
        return {command};
    }
    _result({result = "ok"}) {
        if (!this.control) fail("There is no request to answer.");
        const {op, denied} = this.control;
        if (denied && result !== "ok" && result !== "denied") fail("The request was denied already: the user did not allow it.");
        this.control = null;
        return {result: denied ? answers.denied : pick(answers, result, "A result"), operation: operations[op]};
    }
    _fft({hz, bands}) {
        if (!(hz > 0) || bands?.length !== abi.OSC_FFT_BANDS) fail(`A spectrum has {hz, bands}: ${abi.OSC_FFT_BANDS} amplitudes and the width of one band.`);
        Object.assign(this.state, {fft_hz: hz, bands});
    }
    _instrument({mode, frequency_hz = 0, enabled = false, confirmed = false}) {
        if (!Number.isFinite(frequency_hz) || frequency_hz < 0) fail("Invalid generator frequency.");
        Object.assign(this.instrument, {mode: pick(named("OSC_MODE_"), mode, "Instrument mode"), frequency_hz,
            generator_flags: (enabled ? abi.OSC_GEN_ENABLED : 0) | (confirmed ? abi.OSC_GEN_CONFIRMED : 0)});
        if (mode !== "meter") this.options.reset();
    }
    // A reading of the DMM. GAP follows a pause, a function change or a lost or invalid reading.
    _meter({value = NaN, secondary = NaN, source, ms, sequence, function: fn, status, range = 0,
            full_scale = 0, raw_value = NaN, raw_source, secondary_source, ...flags}, now_ms) {
        const last = this.state, unknown = Object.keys(flags).find(name => !Object.hasOwn(meterFlags, name) || name === "valid");
        if (unknown) fail(`"${unknown}" is no part of a reading.`);
        if (this.options) {
            const i = this.instrument;
            const f = pick(named("OSC_DMM_"), fn ?? "unknown", "DMM function");
            const s = pick(named("OSC_READING_"), status ?? (Number.isFinite(value) ? "ok" : "invalid"), "Reading status");
            if (s !== abi.OSC_READING_OK) value = NaN;
            if (i.function !== f || i.status !== s || i.range !== range) this.gap = true;
            if (!Number.isInteger(range) || range < 0 || range > 255 || !Number.isFinite(full_scale) || full_scale < 0)
                fail("Invalid meter range.");
            Object.assign(i, {function: f, status: s, range, full_scale, raw_value,
                raw_source: raw_source ? pick(meterSources, raw_source, "Raw source") : 0,
                secondary_source: secondary_source ? pick(meterSources, secondary_source, "Secondary source") : 0});
        }
        const valid = Number.isFinite(value);
        const number = !valid && this.options && !source ? 0 : pick(meterSources, source, "The source of a reading");
        const at = ms ?? now_ms, next = (last.meter_sequence ?? 0) + 1 >>> 0, count = sequence ?? next, passed = at - (last.meter_ms ?? 0);
        const gap = flags.gap || this.gap || passed <= 0 || passed > MeterGapMs || count !== next || number !== last.meter_source;
        const all = {...flags, gap, valid}, bits = bitsOf(meterFlags, Object.keys(all).filter(name => all[name]));
        this.gap = !valid;
        Object.assign(last, {meter_flags: bits, meter_sequence: count, meter_ms: at, meter_source: number, meter_value: valid ? value : NaN, meter_secondary: secondary});
        this.options?.sample(now_ms, last, this.instrument);
    }

    // The host's side of the page before a call. `samples` is the block at `offset` of a record, `previous` the code before it.
    place(memory, samples, offset, previous, input, context, other) {
        if (this.options) {
            memory.fill(0, abi.OSC_INSTRUMENT_OFFSET, abi.OSC_REQUEST_OFFSET);
            write("OscInstrument", memory, abi.OSC_INSTRUMENT_OFFSET, this.instrument);
            memory.fill(0, abi.OSC_OPTIONS_OFFSET, abi.OSC_OPTIONS_OFFSET + records.OscOptions.bytes);
        }
        memory.fill(0, abi.OSC_EVENT_OFFSET, abi.OSC_EVENT_OFFSET + records.OscEvent.bytes);
        write("OscEvent", memory, abi.OSC_EVENT_OFFSET, {
            ...this.state, ...this.current,
            ...samples.length && this.has("edges") ? edgesOf(samples, offset, previous, this) : {}, ...samples.length && this.has("stats") ? statistics(samples) : {},
            ...samples.length && other?.length && this.has("stats") ? moments(samples, input, context, other, this.state) : {},
        });
        if (this.has("store")) memory.set(this.store, abi.OSC_STORE_OFFSET);
        memory.fill(0, abi.OSC_REPLY_OFFSET, abi.OSC_REPLY_OFFSET + records.OscReply.bytes);
    }

    // What the call answered, checked. Points, markers and packets gather in `found`; the rest takes effect with OSC_DONE.
    accept(memory, {total, done, armed}) {
        const reply = read("OscReply", memory, abi.OSC_REPLY_OFFSET, replyHead);
        this.options?.accept(memory, this, done);
        this.#recordOutput(memory, reply, total);
        const {control, widget_count, store_size, clear_panel} = reply;
        if (!done) {
            if (widget_count || clear_panel || store_size || control.op) fail("Widgets, private data and requests come with OSC_DONE.");
            return null;
        }
        if (widget_count || clear_panel) this.#panel(memory, reply);
        if (store_size) {
            this.#need("store", "The plugin keeps data");
            if (store_size > this.store.length) fail(`The private data has ${store_size} bytes. The limit is ${this.store.length}.`);
            this.store.set(memory.subarray(abi.OSC_STORE_OFFSET, abi.OSC_STORE_OFFSET + store_size));
            this.state.store_size = store_size;
        }
        return control.op ? this.#request(control, armed) : null;
    }

    #list(memory, field, count, port) {
        if (!count) return [];
        this.#need(port, `The plugin gives ${field}`);
        const {offset, size, type, count: limit} = records.OscReply.fields[field];
        if (count > limit) fail(`There are ${count} ${field} in one call. The limit is ${limit}.`);
        const text = records[type].fields.text;
        if (text) for (let i = 0; i < count; ++i) checkText(memory, abi.OSC_REPLY_OFFSET + offset + i * size + text.offset, text.count, `${field}[${i}].text`);
        return items("OscReply", field, memory, abi.OSC_REPLY_OFFSET, count);
    }
    #recordOutput(memory, {point_count, marker_count, packet_count}, total) {
        const {trace, markers, packets} = this.found;
        const inside = (index, what) => { if (index >= total) fail(`${what} is at sample ${index} of ${total ? `a record with ${total}` : "no record"}.`); };
        for (const point of this.#list(memory, "points", point_count, "trace")) {
            inside(point.index, "A trace point");
            if (!Number.isFinite(point.value)) fail(`The trace point at ${point.index} has no finite value.`);
            if (trace.length && trace.at(-1).index >= point.index) fail(`The trace goes from sample ${trace.at(-1).index} to ${point.index}: it must go forward.`);
            if (trace.push(point) > abi.OSC_TRACE_POINTS) fail(`The trace has more than ${abi.OSC_TRACE_POINTS} points.`);
        }
        for (const marker of this.#list(memory, "markers", marker_count, "marker")) {
            inside(marker.index, "A marker");
            if (markers.push(marker) > abi.OSC_MARKERS) fail(`There are more than ${abi.OSC_MARKERS} markers.`);
        }
        for (const packet of this.#list(memory, "packets", packet_count, "decoder")) {
            inside(packet.last, "A packet");
            if (packet.first > packet.last) fail(`A packet goes from sample ${packet.first} back to ${packet.last}.`);
            if (packets.length && packets.at(-1).first > packet.first) fail(`The packet at ${packet.first} comes after the one at ${packets.at(-1).first}.`);
            if (packets.length < abi.OSC_PACKETS) packets.push(packet);
            else ++this.found.lost;
        }
    }
    #panel(memory, {widget_count, clear_panel}) {
        this.#need("panel", "The plugin draws");
        if (clear_panel > 1) fail("clear_panel must be 0 or 1.");
        const added = this.#list(memory, "widgets", widget_count, "panel").map(({kind, ...widget}) => {
            const name = nameOf(widgetKinds, kind) ?? fail(`There is no widget of kind ${kind}.`), {x, y, x2, y2, rgb} = widget;
            const on = (value, size) => value >= 0 && value < size;
            if (![x, x2].every(v => on(v, abi.OSC_CANVAS_WIDTH)) || ![y, y2].every(v => on(v, abi.OSC_CANVAS_HEIGHT))) fail(`The ${name} ${x},${y} to ${x2},${y2} leaves the picture.`);
            if (rgb > 0xffffff) fail(`The colour of a ${name} must be 0xRRGGBB.`);
            return {kind: name, ...widget};
        });
        this.widgets = [...clear_panel ? [] : this.widgets, ...added];
        if (this.widgets.length > abi.OSC_WIDGETS) fail(`The picture has ${this.widgets.length} widgets. The limit is ${abi.OSC_WIDGETS}.`);
    }
    #request({op, channel, value}, armed) {
        const name = nameOf(operations, op) ?? fail(`There is no request ${op}.`);
        if (!permissions[name].some(port => this.has(port))) fail(`The plugin asks for "${name}" without the port ${permissions[name].map(port => `"${port}"`).join(" or ")}.`);
        if (!Number.isFinite(value)) fail(`The request "${name}" has no finite value.`);
        if (name === "range" && channel !== 1 && channel !== 2) fail(`The request "range" is for channel ${channel}.`);
        this.control = {op: name, channel, value, denied: !armed};
        return {op: name, channel, value};
    }
}

// Preserve hysteresis across consecutive blocks and when repeating a block.
function edgesOf(samples, offset, previous, host) {
    const {falling = Middle, rising = Middle} = host.options ?? {};
    const edges = [], initial_level = offset === host.edgeStart ? host.initialLevel :
        offset && offset === host.edgeOffset ? host.edgeLevel : Number(previous >= rising);
    host.edgeStart = offset;
    host.initialLevel = initial_level;
    let level = initial_level;
    samples.forEach((code, i) => {
        const next = Number(code >= (level ? falling : rising));
        if (next !== level) edges.push({index: offset + i, level: next});
        level = next;
    });
    host.edgeOffset = offset + samples.length;
    host.edgeLevel = level;
    return {initial_level, edge_count: edges.length, edges};
}
function moments(samples, input, context, other, {cursor_a, cursor_b}) {
    if (!input.volts_per_code || !context.other_per_code) return {};
    const gated = cursor_a < input.total && cursor_b < input.total;
    const from = gated ? Math.min(cursor_a, cursor_b) : 0, to = gated ? Math.max(cursor_a, cursor_b) : input.total - 1;
    let pair_count = 0, sum_xy = 0, sum_xx = 0, sum_yy = 0, peak_xy = 0, peak_index = 0;
    for (let i = 0; i < samples.length; ++i) {
        const at = input.offset + i;
        if (at < from || at > to) continue;
        const x = input.volts_offset + samples[i] * input.volts_per_code;
        const y = context.other_offset + other[i] * context.other_per_code;
        if (!pair_count || x * y > peak_xy) { peak_xy = x * y; peak_index = at; }
        sum_xx += x * x;
        sum_xy += x * y;
        sum_yy += y * y;
        ++pair_count;
    }
    return {pair_count, peak_index, sum_xx, sum_xy, sum_yy, peak_xy};
}
function statistics(samples) {
    let minimum = 255, maximum = 0, sum = 0, squares = 0;
    for (const code of samples) {
        minimum = Math.min(minimum, code);
        maximum = Math.max(maximum, code);
        sum += code;
        squares += code * code;
    }
    return {minimum, maximum, mean: sum / samples.length, rms: Math.sqrt(squares / samples.length)};
}
