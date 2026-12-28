// A plugin over several records, as it lives on the instrument: the clock runs, ticks fill the time without a record, and a
// granted "hold" ends the captures. An extension gets "start" first, "timer" for a tick and an answer to every request.
import {abi} from "./abi.mjs";
import {PluginError} from "./checks.mjs";

export const TickMs = 250; // At most one tick in this time.
const Answers = 100; // Requests in a row before the plugin is taken for one that never stops asking.

/*
 * Yields {kind: "record" | "tick" or the event of an extension, record, sequence, now_ms, result, armed, granted} for every job. `record`
 * counts from 1, `result` is that of Plugin.scope(), tick() or event(), `granted` lists the actions the instrument follows: all of them
 * while `armed`.
 *
 * records      any iterable of records; they come every `interval_ms`.
 * ticks        calls after the last record, for a plugin with the feature "ticks".
 * key          the number of the record at which the user presses F3 for the plugin; 0: never.
 * cursors      {a, b} for an extension.
 * answer       what an allowed request of an extension gets, "ok" by default.
 * state        held, armed, reference and channel, as for Plugin.scope().
 */
export function* monitor(plugin, records, values, {interval_ms = 500, ticks = 0, key = 0, start_ms = 1000, held = false, cursors, answer = "ok", ...state} = {}) {
    const {extension} = plugin;
    let now_ms = start_ms, record = 0;
    const event = (kind, result) => {
        const granted = state.armed ? result.actions : [];
        held ||= granted.includes("hold");
        return {kind, record, sequence: kind === "record" ? plugin.sequence : 0, now_ms, result, armed: Boolean(state.armed), granted};
    };
    // One event of an extension, and the answers to what it asks for.
    function* send(kind, detail) {
        yield event(kind, plugin.event(kind, detail, values, {...state, now_ms, held}));
        yield* answers();
    }
    function* answers() {
        for (let i = 0; extension?.control; ++i) {
            if (i === Answers) throw new PluginError(`The plugin asks for "${extension.control.op}" after ${i} answers without a record between.`);
            yield event("result", plugin.event("result", extension.control.denied ? {} : {result: answer}, values, {...state, now_ms, held}));
        }
    }
    function* idle(count) {
        for (let i = 0; i < count; ++i) {
            now_ms += TickMs;
            if (extension) yield* send("timer");
            else yield event("tick", plugin.tick(values, {...state, now_ms, held}));
        }
    }
    const between = plugin.has(extension ? "timer" : "ticks") ? Math.ceil(interval_ms / TickMs) - 1 : 0;
    if (extension) yield* send("start");
    if (cursors) yield* send("settings", {cursors});
    for (const next of records) {
        if (record) {
            const due = now_ms + interval_ms;
            yield* idle(between);
            now_ms = due;
        }
        ++record;
        if (extension && record === key) yield* send("key");
        yield event("record", plugin.scope(next, values, {...state, now_ms, held, key: !extension && record === key}));
        yield* answers();
        if (held) break;
    }
    yield* idle(ticks);
}

// The lowest and the highest code of a record in each of the 160 columns of a reference.
export function envelope({samples}) {
    const columns = abi.OSC_CANVAS_WIDTH, low = new Uint8Array(columns), high = new Uint8Array(columns);
    for (let x = 0; x < columns; ++x) {
        const from = Math.floor(x * samples.length / columns), to = Math.max(from + 1, Math.floor((x + 1) * samples.length / columns));
        const part = samples.subarray(from, to);
        low[x] = part.reduce((a, b) => Math.min(a, b), 255);
        high[x] = part.reduce((a, b) => Math.max(a, b), 0);
    }
    return {low, high};
}
