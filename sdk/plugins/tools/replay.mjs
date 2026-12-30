// A session of an extension from a JSON file (docs/PLUGINS.md): events and records at their times, with what has to come of them.
import {abi} from "./abi.mjs";
import {eventKinds} from "./extension.mjs";
import {Plugin} from "./host.mjs";
import {openRecord} from "./records.mjs";

export class SessionError extends Error {}
const fail = message => { throw new SessionError(message); };
const DefaultStepMs = 100;

function known(object, names, what) {
    if (typeof object !== "object" || !object || Array.isArray(object)) fail(`${what} must be an object.`);
    for (const key of Object.keys(object)) if (!names.includes(key)) fail(`${what}: "${key}" is not a known key. Known: ${names.join(", ")}.`);
}

// The settings by label over `values`.
function changed(plugin, values, given = {}) {
    const next = [...values];
    for (const [label, value] of Object.entries(given)) {
        const index = plugin.manifest.params.findIndex(p => p.label === label);
        if (index < 0) fail(`The plugin has no setting "${label}".`);
        next[index] = value;
    }
    return next;
}

// Where `actual` is not as `expected` says. Objects may name some of the fields. null stands for NaN too: JSON has none.
export function differences(expected, actual, tolerance, path = "") {
    const show = value => JSON.stringify(value) ?? "nothing", wrong = [`${path || "result"}: ${show(actual)} instead of ${show(expected)}`];
    if (expected === null) return actual === null || Number.isNaN(actual) ? [] : wrong;
    if (typeof expected === "number" && typeof actual === "number")
        return Math.abs(actual - expected) <= tolerance * Math.abs(expected) ? [] : wrong;
    if (typeof expected !== "object") return actual === expected ? [] : wrong;
    if (typeof actual !== "object" || !actual) return wrong;
    if (Array.isArray(expected) && actual.length !== expected.length) return [`${path}: ${actual.length} entries instead of ${expected.length}`];
    return Object.entries(expected).flatMap(([key, value]) => differences(value, actual[key], tolerance, Array.isArray(expected) ? `${path}[${key}]` : path ? `${path}.${key}` : key));
}

/*
 * Yields {kind, now_ms, result, armed, problems} for every entry of session.events. The instrument's "start" comes first by itself.
 * session   {settings: {LABEL: value}, absent: [port], store: "hex", channel, armed, held, tolerance, events}.
 * an entry  {event, at or after, expect, armed, held} with the detail of Plugin.event(), {settings} for new values, or for
 *           "record" {record: file or signal} with the options of openRecord() and `other`. armed and held stay for the next ones.
 */
export function* replay(bytes, session, directory = ".") {
    known(session, ["settings", "absent", "store", "channel", "armed", "held", "tolerance", "events"], "The session");
    if (!Array.isArray(session.events) || !session.events.length) fail("The session has no events.");
    const {absent, store = "", channel, tolerance = 1e-6} = session;
    if (typeof store !== "string" || !/^([0-9a-f]{2})*$/i.test(store)) fail("The session's store must be bytes in hex.");
    const plugin = new Plugin(bytes, {absent, store: Buffer.from(store, "hex")});
    if (!plugin.extension) fail('A session is for a plugin of ABI 0.3 or 0.5.');
    let values = changed(plugin, plugin.manifest.params.map(p => p.initial), session.settings), {armed = false, held = false} = session, now_ms = 1000;
    if (session.events[0].event !== "start") plugin.event("start", {}, values, {now_ms, channel, armed, held});

    for (const [i, entry] of session.events.entries()) {
        const {event: kind, at, after, expect, armed: allow = armed, held: hold = held, settings, ...detail} = entry ?? {};
        try {
            if (!Object.hasOwn(eventKinds, kind)) fail(`"event" must be one of ${Object.keys(eventKinds).join(", ")}.`);
            if (at !== undefined && after !== undefined) fail('Use "at" or "after".');
            const next = at ?? now_ms + (after ?? DefaultStepMs);
            if (!(next >= now_ms)) fail(`The time goes back from ${now_ms} to ${next} ms.`);
            if (settings && kind !== "settings") fail('New settings come with the event "settings".');
            now_ms = next;
            [armed, held] = [allow, hold];
            if (settings) values = changed(plugin, values, settings);
            if (kind === "meter" && detail.meter_held !== undefined) { detail.held = detail.meter_held; delete detail.meter_held; }
            const state = {now_ms, channel, armed, held};
            const result = kind === "record" ? plugin.scope(recordOf(detail, plugin, directory, channel), values, state) : plugin.event(kind, detail, values, state);
            yield {kind, now_ms, result, armed, record: plugin.sequence, source: detail.record, problems: expect === undefined ? [] : differences(expect, {...result, store: Buffer.from(plugin.extension.saved).toString("hex")}, tolerance)};
        } catch (error) {
            error.message = `Event ${i + 1} (${kind}): ${error.message}`;
            throw error;
        }
    }
}

function recordOf({record, other, ...options}, plugin, directory, channel = plugin.manifest.source) {
    if (typeof record !== "string") fail('A record needs "record": a file or the name of a signal.');
    const open = (source, number) => openRecord(source, {...options, channel: number, directory});
    const second = channel === abi.OSC_SOURCE_SCOPE_CH1 ? abi.OSC_SOURCE_SCOPE_CH2 : abi.OSC_SOURCE_SCOPE_CH1;
    return {...open(record, channel), ...other === undefined ? {} : {other: open(other, second)}};
}
