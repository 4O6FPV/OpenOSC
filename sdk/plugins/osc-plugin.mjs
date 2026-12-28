#!/usr/bin/env node
// The plugin developer's tool: docs/PLUGINS.md.
import {readFileSync, statSync, writeFileSync} from "node:fs";
import {basename, resolve} from "node:path";
import {parseArgs} from "node:util";
import {abi} from "./tools/abi.mjs";
import {Plugin, PluginError} from "./tools/host.mjs";
import {PackageError, sourceName, stepOf} from "./tools/package.mjs";
import {png} from "./tools/png.mjs";
import {readRecord, RecordError} from "./tools/records.mjs";
import {sine, video} from "./tools/signals.mjs";
import {build, BuildError} from "./tools/toolchain.mjs";
import {ModuleError} from "./tools/wasm.mjs";

const usage = `Usage: node osc-plugin.mjs COMMAND PLUGIN ... [options]

PLUGIN is a directory with a plugin.json, which is compiled first, or an .OPL package.

  build DIRECTORY [-o FILE.OPL]     Compile and pack. The default file is DIRECTORY.OPL, here.
  info PLUGIN                       Check a package and show what it says about itself.
  eval PLUGIN READING...            A DMM plugin's result for each reading, in V, A, ohm, F, Hz or degrees C.
  scope PLUGIN RECORD               Run a Scope plugin over a record. RECORD is a CSV or RAW file saved by the
                                    instrument, a file of plain bytes with --rate, or a made-up signal: sine, pal, ntsc.
  awg PLUGIN                        Make a generator plugin's table.

Options:
  --set "LABEL=VALUE"   A setting of the plugin, by its label or its number from 1. Repeat for more.
  --png FILE            scope: write the picture. --scale N enlarges it, 3 by default.
  --csv FILE            awg: write the table, ready for /openosc/AWG.
  --model NAME          awg: zt703s (default) or zt706s, which differ in the lengths they play.
  --rate HZ             The sample rate of plain bytes or of a made-up signal.
  --samples N           The length of a made-up signal, up to 524288.
  --noise V             Noise of a made-up signal.  --frequency HZ: of the sine.  --start S: into the video frame.
  --signed              Plain bytes are -128..127 instead of 0..255.
  --volts-per-code V, --volts-offset V   The scale of plain bytes. Without them only the codes are known.
`;
class UsageError extends Error {}
const fail = message => { throw new UsageError(message); };

const options = {
    output: {type: "string", short: "o"}, set: {type: "string", multiple: true}, png: {type: "string"}, scale: {type: "string"},
    csv: {type: "string"}, model: {type: "string"}, rate: {type: "string"}, samples: {type: "string"}, noise: {type: "string"},
    frequency: {type: "string"}, start: {type: "string"}, signed: {type: "boolean"}, "volts-per-code": {type: "string"},
    "volts-offset": {type: "string"}, help: {type: "boolean", short: "h"},
};
const models = {zt703s: {minimum: 2, maximum: abi.OSC_AWG_MAX_POINTS}, zt706s: {minimum: 20, maximum: 255}}; // docs/AWG.md
const signals = {sine, pal: options => video({...options, system: "pal"}), ntsc: options => video({...options, system: "ntsc"})};
const MaxSamples = 524288;

function number(text, what) {
    const value = text.trim() ? Number(text) : NaN;
    return Number.isFinite(value) ? value : fail(`${what}: "${text}" is not a number.`);
}
const numbers = (values, names) => Object.fromEntries(Object.entries(names).filter(([option]) => values[option] !== undefined)
    .map(([option, name]) => [name, number(values[option], `--${option}`)]));

function compile(directory) {
    const built = build(directory);
    for (const warning of built.warnings) console.error(warning);
    return built.package;
}
const load = path => new Plugin(statSync(path).isDirectory() ? compile(path) : readFileSync(path));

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
    const lines = [`${m.name}, revision ${m.revision} (${m.id})`, `Input: ${sourceName(m.kind, m.source)}. At most ${limit} instructions a call. ${bytes} bytes.`];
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
function save(path, data) {
    writeFileSync(path, data);
    console.log(`Written: ${path}`);
}

const commands = {
    build(values, directory, ...rest) {
        if (!directory || rest.length) fail("build takes one directory.");
        const bytes = compile(directory);
        console.log(describe(new Plugin(bytes), bytes.length));
        save(values.output ?? `${basename(resolve(directory)).toUpperCase()}.OPL`, bytes);
    },
    info(values, path, ...rest) {
        if (!path || rest.length) fail("info takes one plugin.");
        const bytes = statSync(path).isDirectory() ? compile(path) : readFileSync(path);
        console.log(describe(new Plugin(bytes), bytes.length));
    },
    eval(values, path, ...readings) {
        if (!readings.length) fail("eval takes a plugin and one or more readings.");
        const plugin = load(path), set = settings(plugin, values.set), {unit, decimals} = plugin.manifest;
        for (const text of readings) console.log(`${text}: ${show({value: plugin.evaluate(number(text, "The reading"), set), decimals, unit})}`);
        console.log(`At most ${plugin.peak} of ${plugin.limit} instructions.`);
    },
    scope(values, path, source, ...rest) {
        if (!source || rest.length) fail("scope takes a plugin and one record.");
        const plugin = load(path);
        let record;
        if (Object.hasOwn(signals, source)) {
            const wanted = numbers(values, {rate: "rate", samples: "samples", noise: "noise", frequency: "frequency", start: "start"});
            if (wanted.rate !== undefined && !(wanted.rate > 0)) fail("--rate must be above zero.");
            if (wanted.samples !== undefined && !(Number.isInteger(wanted.samples) && wanted.samples > 0 && wanted.samples <= MaxSamples)) fail(`--samples must be a whole number from 1 to ${MaxSamples}.`);
            record = signals[source](wanted);
        } else record = readRecord(source, {
            channel: plugin.manifest.source === abi.OSC_SOURCE_SCOPE_CH2 ? 2 : 1, signed: values.signed,
            ...numbers(values, {rate: "rate", "volts-per-code": "voltsPerCode", "volts-offset": "voltsOffset"}),
        });
        const scale = values.scale === undefined ? 3 : number(values.scale, "--scale");
        if (!(Number.isInteger(scale) && scale >= 1 && scale <= 10)) fail("--scale must be a whole number from 1 to 10.");
        const result = plugin.scope(record, settings(plugin, values.set));
        report(plugin, result);
        if (values.png) save(values.png, png(result.pixels, scale));
    },
    awg(values, path, ...rest) {
        if (!path || rest.length) fail("awg takes one plugin.");
        const model = (values.model ?? "zt703s").toLowerCase();
        if (!Object.hasOwn(models, model)) fail(`--model must be ${Object.keys(models).join(" or ")}.`);
        const plugin = load(path), result = plugin.awg(models[model], settings(plugin, values.set));
        report(plugin, result);
        console.log(result.codes.length ? `${result.codes.length} points, codes ${Math.min(...result.codes)} to ${Math.max(...result.codes)}.` : "No table.");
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
    const known = [UsageError, BuildError, ModuleError, PackageError, PluginError, RecordError].some(type => error instanceof type);
    if (!known && !error.code) throw error;
    console.error(`${error.message}${error instanceof UsageError || error.code?.startsWith("ERR_PARSE_ARGS") ? "\nnode osc-plugin.mjs --help shows the commands." : ""}`);
    process.exitCode = 1;
}
