#!/usr/bin/env node
// The plugin developer's tool: docs/PLUGINS.md.
import {readFileSync, statSync, writeFileSync} from "node:fs";
import {basename, dirname, resolve} from "node:path";
import {parseArgs} from "node:util";
import {crc32} from "node:zlib";
import {abi} from "./tools/abi.mjs";
import {Plugin, PluginError} from "./tools/host.mjs";
import {envelope, monitor} from "./tools/monitor.mjs";
import {presets} from "./tools/preset.mjs";
import {describeAbi, PackageError, sourceName, stepOf} from "./tools/package.mjs";
import {png} from "./tools/png.mjs";
import {openRecord, RecordError} from "./tools/records.mjs";
import {replay, SessionError} from "./tools/replay.mjs";
import {build, BuildError} from "./tools/toolchain.mjs";
import {ModuleError} from "./tools/wasm.mjs";

const usage = `Usage: node osc-plugin.mjs COMMAND PLUGIN ... [options]

PLUGIN is a directory with a plugin.json, which is compiled first, or an .OPL package.

  preset UART.json [-o UART.OPR]     Pack named UART settings without a module.
  build DIRECTORY [-o FILE.OPL]     Compile and pack. The default file is DIRECTORY.OPL, here.
  info PLUGIN                       Check a package and show what it says about itself.
  eval PLUGIN READING...            A DMM plugin's result for each reading, in V, A, ohm, F, Hz or degrees C.
  scope PLUGIN RECORD...            Run a Scope plugin over one or more records in turn. RECORD is a CSV or RAW file saved by
                                    the instrument, a file of plain bytes with --rate, or sine, pal, ntsc, pal-bars, ntsc-bars.
  replay PLUGIN SESSION.json        Play a session of events and records to an extension and check what it expects.
  awg PLUGIN                        Make a generator plugin's table.
  face PLUGIN                       Draw the DMM digit atlas. Use --png FILE to see the digits.
  reference RECORD -o NAME.REF      Make a reference for NAME.OPL from a capture. Use --channel 2 for CH2.

Options:
  --set "LABEL=VALUE"   A setting of the plugin, by its label or its number from 1. Repeat for more.
  --png FILE            scope: write the last picture. --scale N enlarges it, 3 by default.
  --csv FILE            awg: write the table, ready for /openosc/AWG.
  --model NAME          awg: zt703s (default) or zt706s, which differ in the lengths they play.
  --rate HZ             The sample rate of plain bytes or of a made-up signal.
  --samples N           The length of a made-up signal, up to 524288.
  --noise V             Noise of a made-up signal.  --frequency HZ: of the sine.  --start S: into the video frame.
  --signed              Plain bytes are -128..127 instead of 0..255.
  --volts-per-code V, --volts-offset V   The scale of plain bytes. Without them only the codes are known.

Scope plugins of ABI 0.2 and 0.4:
  --channel N           Work on CH1 or CH2 whatever the plugin prefers.
  --other RECORD        The other channel for the feature "dual". A CSV or RAW file with both channels has it already.
  --armed               The user allows the plugin's actions: hold, log and save. A granted hold ends the run.
  --held                The instrument is in HOLD.
  --key N               The user presses the plugin's key F3 before record N.
  --reference RECORD    The reference trace, as the envelope of a record.
  --interval MS         The time between two records, 500 by default. The feature "ticks" gets a call every 250 ms.
  --ticks N             Calls after the last record.

Extensions of ABI 0.3 and 0.5 take these too: --key sends F3, --ticks needs the port "timer", and --armed also allows requests.
  --cursors A,B         The cursors, as samples of the record.
  --absent PORT,PORT    Optional ports the instrument lacks.
`;
class UsageError extends Error {}
const fail = message => { throw new UsageError(message); };

const options = {
    output: {type: "string", short: "o"}, set: {type: "string", multiple: true}, png: {type: "string"}, scale: {type: "string"},
    csv: {type: "string"}, model: {type: "string"}, rate: {type: "string"}, samples: {type: "string"}, noise: {type: "string"},
    frequency: {type: "string"}, start: {type: "string"}, signed: {type: "boolean"}, "volts-per-code": {type: "string"},
    "volts-offset": {type: "string"}, channel: {type: "string"}, other: {type: "string"}, armed: {type: "boolean"}, held: {type: "boolean"},
    key: {type: "string"}, reference: {type: "string"}, interval: {type: "string"}, ticks: {type: "string"}, cursors: {type: "string"}, absent: {type: "string"}, help: {type: "boolean", short: "h"},
};
const models = {zt703s: {minimum: 2, maximum: abi.OSC_AWG_MAX_POINTS, rate: 10e6}, zt706s: {minimum: 20, maximum: 255, rate: 200e6}}; // docs/AWG.md
const MaxSamples = 524288;

function number(text, what) {
    const value = text.trim() ? Number(text) : NaN;
    return Number.isFinite(value) ? value : fail(`${what}: "${text}" is not a number.`);
}
function whole(values, option, low, high, otherwise) {
    if (values[option] === undefined) return otherwise;
    const value = number(values[option], `--${option}`);
    return Number.isInteger(value) && value >= low && value <= high ? value : fail(`--${option} must be a whole number from ${low} to ${high}.`);
}
const numbers = (values, names) => Object.fromEntries(Object.entries(names).filter(([option]) => values[option] !== undefined)
    .map(([option, name]) => [name, number(values[option], `--${option}`)]));

function compile(directory) {
    const built = build(directory);
    for (const warning of built.warnings) console.error(warning);
    return built.package;
}
const bytesOf = path => statSync(path).isDirectory() ? compile(path) : readFileSync(path);
const load = (path, options) => new Plugin(bytesOf(path), options);

// The settings in the plugin's order; undefined where the plugin's own value stays.
function settings(plugin, given = []) {
    const {params} = plugin.manifest, values = Array(params.length).fill(undefined);
    for (const text of given) {
        const at = text.lastIndexOf("="), name = text.slice(0, at).trim();
        const index = params.findIndex((p, i) => p.label === name || String(i + 1) === name);
        if (at < 0 || index < 0) fail(`--set "${text}": use ${params.length ? params.map(p => `"${p.label}=VALUE"`).join(" or ") : "none, the plugin has no settings"}.`);
        values[index] = number(text.slice(at + 1), `--set "${name}"`);
    }
    return values;
}

function describe({manifest: m, limit}, bytes) {
    const input = m.requires && !((m.requires | m.optional) & abi.OSC_PORT_RECORD) ? "events" : sourceName(m.kind, m.source);
    const lines = [`${m.name}, revision ${m.revision} (${m.id})`, `Input: ${input}. At most ${limit} instructions a call. ${bytes} bytes.`];
    const {version, ...facilities} = describeAbi(m);
    lines.push([`ABI ${version}.`, ...Object.entries(facilities).filter(([, names]) => names.length)
        .map(([what, names]) => `${what[0].toUpperCase()}${what.slice(1)}: ${names.join(", ")}.`)].join(" "));
    if (m.kind === abi.OSC_KIND_SCALAR) lines.push(`Result: ${m.unit}, ${m.decimals} decimals.`);
    m.params.forEach((p, i) => lines.push(`Setting ${i + 1}: "${p.label}" ${p.initial}, from ${p.low} to ${p.high} in steps of ${stepOf(p)}`));
    return lines.join("\n");
}
const show = ({value, decimals, unit}) => `${Number.isNaN(value) ? "--" : value.toFixed(decimals)} ${unit}`.trim();
function report(plugin, {status, readouts, steps}) {
    if (status) console.log(status);
    for (const r of readouts) console.log(`${r.label}: ${show(r)}`);
    console.log(`${steps} steps. The longest, step ${plugin.counts.indexOf(plugin.peak)}, took ${plugin.peak} of ${plugin.limit} instructions.`);
}
function wishes({result: {actions, control}, armed}) {
    const wanted = [...actions, ...control ? [`${control.op} ${control.value}${control.channel ? ` on channel ${control.channel}` : ""}`] : []];
    return wanted.length ? `Asks for ${wanted.join(", ")}${armed ? "" : ": not allowed without --armed"}` : "";
}
// What an extension found in a record, in numbers and one by one.
const found = ({trace, markers, packets, lost}) => trace ? [[trace.length, "points"], [markers.length, "markers"], [packets.length, "packets"], [lost, "packets lost"]]
    .filter(([count]) => count).map(([count, what]) => `${count} ${what}`) : [];
const details = ({markers = [], packets = [], widgets = []}) => [
    ...markers.map(m => `Marker at ${m.index}: ${m.text}`), ...packets.map(p => `Packet ${p.first} to ${p.last}: 0x${p.value.toString(16)}, flags 0x${p.flags.toString(16)} ${p.text}`.trimEnd()),
    ...widgets.map(w => `${w.kind} ${w.x},${w.y} to ${w.x2},${w.y2} #${w.rgb.toString(16).padStart(6, "0")} ${w.text}`.trimEnd()),
];
// One line for each job of a run. Ticks that change nothing are left out.
function* lines(events, name) {
    let shown = "";
    for (const event of events) {
        const {status, readouts} = event.result, text = [status, ...readouts.map(r => `${r.label} ${show(r)}`), ...found(event.result)].filter(Boolean).join("; ");
        const wish = wishes(event);
        if (event.kind === "record" || text !== shown || wish)
            yield `${(event.now_ms / 1000).toFixed(2)} s, ${event.kind === "record" ? `record ${event.record}, ${event.source ?? name(event.record)}` : event.kind}: ${text}${wish && ` [${wish}]`}`;
        shown = text;
    }
}
function save(path, data) {
    writeFileSync(path, data);
    console.log(`Written: ${path}`);
}

// A function that takes a RECORD of the command line and a channel to a record.
function recordReader(values) {
    const wanted = numbers(values, {rate: "rate", samples: "samples", noise: "noise", frequency: "frequency", start: "start"});
    if (wanted.rate !== undefined && !(wanted.rate > 0)) fail("--rate must be above zero.");
    whole(values, "samples", 1, MaxSamples);
    const plain = {signed: values.signed, ...numbers(values, {"volts-per-code": "voltsPerCode", "volts-offset": "voltsOffset"})};
    return (source, channel) => openRecord(source, {...wanted, ...plain, channel});
}

const commands = {
    reference(values, path, ...rest) {
        if (!path || rest.length || !values.output?.toLowerCase().endsWith(".ref"))
            fail("reference takes one record and -o FILE.REF");
        const input = recordReader(values)(path, whole(values, "channel", 1, 2, 1));
        if (input.samples.length < abi.OSC_CANVAS_WIDTH) fail("The record needs at least one sample per column.");
        const {low, high} = envelope(input), data = Buffer.concat([Buffer.from("REF1"), low, high, Buffer.alloc(4)]);
        data.writeUInt32LE(crc32(data.subarray(0, -4)), data.length - 4);
        save(values.output, data);
    },
    preset(values, file, ...rest) {
        if (!file || rest.length) fail("preset takes one JSON file.");
        let data;
        try { data = JSON.parse(readFileSync(file, "utf8")); }
        catch (error) { fail(error.message); }
        save(values.output ?? "UART.OPR", presets(data));
    },
    build(values, directory, ...rest) {
        if (!directory || rest.length) fail("build takes one directory.");
        const bytes = compile(directory);
        console.log(describe(new Plugin(bytes), bytes.length));
        save(values.output ?? `${basename(resolve(directory)).toUpperCase()}.OPL`, bytes);
    },
    info(values, path, ...rest) {
        if (!path || rest.length) fail("info takes one plugin.");
        const bytes = bytesOf(path);
        console.log(describe(new Plugin(bytes), bytes.length));
    },
    eval(values, path, ...readings) {
        if (!readings.length) fail("eval takes a plugin and one or more readings.");
        const plugin = load(path), set = settings(plugin, values.set), {unit, decimals} = plugin.manifest;
        for (const text of readings) console.log(`${text}: ${show({value: plugin.evaluate(number(text, "The reading"), set), decimals, unit})}`);
        console.log(`At most ${plugin.peak} of ${plugin.limit} instructions.`);
    },
    scope(values, path, ...sources) {
        if (!sources.length) fail("scope takes a plugin and one or more records.");
        const plugin = load(path, {absent: values.absent?.split(",")}), {extension} = plugin, scale = whole(values, "scale", 1, 10, 3);
        for (const name of ["cursors", "absent"]) if (!extension && values[name] !== undefined) fail(`--${name} is for a plugin of ABI 0.3 or 0.5.`);
        if (extension && values.png) fail("An extension gives no picture for --png: its widgets are listed.");
        const cursors = values.cursors?.split(",").map(text => number(text, "--cursors"));
        if (cursors && (cursors.length !== 2 || cursors.some(at => !Number.isInteger(at) || at < 0))) fail("--cursors takes two samples: A,B.");
        const channel = whole(values, "channel", 1, 2, plugin.manifest.source === abi.OSC_SOURCE_SCOPE_CH2 ? 2 : 1);
        const record = recordReader(values), reference = values.reference === undefined ? undefined : envelope(record(values.reference, channel));
        const taken = function* () {
            for (const source of sources) yield {...record(source, channel), ...(values.other === undefined ? {} : {other: record(values.other, 3 - channel)})};
        };
        const run = monitor(plugin, taken(), settings(plugin, values.set), {
            channel, reference, armed: values.armed, held: values.held, key: whole(values, "key", 1, sources.length, 0),
            interval_ms: whole(values, "interval", 1, 3600000, 500), ticks: whole(values, "ticks", 0, 10000, 0), ...cursors && {cursors: {a: cursors[0], b: cursors[1]}},
        });
        let last, final = null;
        const watched = function* () {
            for (last of run) {
                if (last.kind === "record") final = last.result;
                yield last;
            }
        };
        const several = extension || sources.length > 1 || values.ticks !== undefined;
        for (const line of lines(watched(), n => basename(sources[n - 1]))) if (several) console.log(line);
        const {result} = last, wish = wishes(last);
        if (!several) {
            report(plugin, result);
            if (wish) console.log(`${wish}.`);
        } else {
            if (extension) for (const line of details({...final, widgets: extension.widgets})) console.log(line);
            console.log(`At most ${plugin.peak} of ${plugin.limit} instructions a step.`);
        }
        if (values.png) save(values.png, png(result.pixels, scale));
    },
    replay(values, path, file, ...rest) {
        if (!file || rest.length) fail("replay takes a plugin and one session.");
        const bytes = bytesOf(path);
        let session, wrong = 0, count = 0;
        try {
            session = JSON.parse(readFileSync(file, "utf8"));
        } catch (error) {
            if (error.code) throw error;
            fail(`${file}: ${error.message}`);
        }
        const watched = function* () {
            for (const event of replay(bytes, session, dirname(file))) {
                ++count;
                yield event;
                for (const problem of event.problems) console.log(`    Wrong: ${problem}`);
                wrong += event.problems.length > 0;
            }
        };
        for (const line of lines(watched(), () => "")) console.log(line);
        console.log(`${count} events, ${wrong ? `${wrong} not as expected` : "all as expected"}.`);
        if (wrong) process.exitCode = 1;
    },
    face(values, path, ...rest) {
        if (!path || rest.length) fail("face takes one plugin.");
        const plugin = load(path), result = plugin.face(settings(plugin, values.set));
        report(plugin, result);
        if (values.png) save(values.png, png(result.pixels, whole(values, "scale", 1, 10, 3), true));
    },
    awg(values, path, ...rest) {
        if (!path || rest.length) fail("awg takes one plugin.");
        const model = (values.model ?? "zt703s").toLowerCase();
        if (!Object.hasOwn(models, model)) fail(`--model must be ${Object.keys(models).join(" or ")}.`);
        const plugin = load(path), result = plugin.awg(models[model], settings(plugin, values.set));
        report(plugin, result);
        console.log(result.codes.length ? `${result.codes.length} points, codes ${Math.min(...result.codes)} to ${Math.max(...result.codes)}.` : "No table.");
        if (result.rate) console.log(`Suggested sample rate: ${result.rate} S/s.${result.rate > models[model].rate ? ` The ${model.toUpperCase()} plays up to ${models[model].rate}.` : ""}`);
        if (values.csv && result.codes.length) save(values.csv, `code\n${result.codes.join("\n")}\n`);
    },
};

try {
    const {values, positionals: [command, ...operands]} = parseArgs({options, allowPositionals: true});
    if (values.help || !command) console.log(usage);
    else if (Object.hasOwn(commands, command)) commands[command](values, ...operands);
    else fail(`Unknown command "${command}".`);
} catch (error) {
    // What the author can put right is told in a line; anything else is a fault of the tool and keeps its trace.
    const known = [UsageError, BuildError, ModuleError, PackageError, PluginError, RecordError, SessionError].some(type => error instanceof type);
    if (!known && !error.code) throw error;
    console.error(`${error.message}${error instanceof UsageError || error.code?.startsWith("ERR_PARSE_ARGS") ? "\nnode osc-plugin.mjs --help shows the commands." : ""}`);
    process.exitCode = 1;
}
