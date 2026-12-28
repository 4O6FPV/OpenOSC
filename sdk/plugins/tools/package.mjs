// The .OPL package: plugin.json and a module in, one file out, and the checks of abi.h on the way back.
import {crc32} from "node:zlib";
import {abi, bitsOf, named, namesOf, read, records, write} from "./abi.mjs";
import {Module} from "./wasm.mjs";

export class PackageError extends Error {}
const fail = message => { throw new PackageError(message); };

// "dc_voltage", "scope_ch1", ...: the OSC_SOURCE_* names of abi.h, each with the kind it belongs to.
export const sources = Object.fromEntries(Object.keys(abi).filter(key => key.startsWith("OSC_SOURCE_")).map(key => {
    const name = key.slice("OSC_SOURCE_".length).toLowerCase();
    return [name, {kind: /^(scope_|awg$|face$)/.test(name) ? abi.OSC_KIND_BLOCK : abi.OSC_KIND_SCALAR, source: abi[key]}];
}));
export const sourceName = (kind, source) => Object.keys(sources).find(name => sources[name].kind === kind && sources[name].source === source);

// "hold", "log", ...: the OSC_FEATURE_* names of abi.h.
export const features = named("OSC_FEATURE_");
const isScope = m => m.kind === abi.OSC_KIND_BLOCK && [abi.OSC_SOURCE_SCOPE_CH1, abi.OSC_SOURCE_SCOPE_CH2].includes(m.source);
const isContinuity = m => m.kind === abi.OSC_KIND_SCALAR && m.source === abi.OSC_SOURCE_CONTINUITY;
const needs02 = m => isContinuity(m) || (m.kind === abi.OSC_KIND_BLOCK && m.source === abi.OSC_SOURCE_FACE);
const featuresFor = m => isContinuity(m) ? {indicator: abi.OSC_METER_INDICATOR} : features;
// 0.1 has four settings, 0.2 more for what works in blocks.
const settingsOf = m => m.kind === abi.OSC_KIND_BLOCK && m.abiMinor > 1 ? abi.OSC_BLOCK_PARAMS : abi.OSC_MAX_PARAMS;
const Minors = Array.from({length: abi.OSC_ABI_MINOR}, (_, i) => i + 1);
const versionName = minor => `${abi.OSC_ABI_MAJOR}.${minor}`;

const width = (record, field) => records[record].fields[field].count;
const printable = /^[ -~]+$/, identifier = /^[a-z0-9._-]+$/;

function checkText(value, what, limit, pattern = printable) {
    if (typeof value !== "string" || !pattern.test(value))
        fail(`${what} must be ${pattern === identifier ? "lowercase letters, digits, dots, hyphens and underscores" : "printable ASCII text"}.`);
    if (value.length >= limit) fail(`${what} has ${value.length} characters. The limit is ${limit - 1}.`);
}
function checkWhole(value, what, low, high) {
    if (!Number.isInteger(value) || value < low || value > high) fail(`${what} must be a whole number from ${low} to ${high}.`);
}

// The rules for what a plugin says about itself, for plugin.json and for a finished package alike.
function checkManifest(m) {
    checkText(m.id, "id", width("OscPackageHeader", "id"), identifier);
    checkText(m.name, "name", width("OscPackageHeader", "name"));
    checkText(m.unit, "unit", width("OscPackageHeader", "unit"));
    checkWhole(m.revision, "revision", 1, 0xffffffff);
    checkWhole(m.decimals, "decimals", 0, abi.OSC_MAX_DECIMALS);
    if (needs02(m) && m.abiMinor < 2) fail("This source requires ABI 0.2.");
    if (m.features && !(isScope(m) && m.abiMinor > 1) && !(isContinuity(m) && m.features === abi.OSC_METER_INDICATOR))
        fail("Only a Scope plugin of ABI 0.2 can have Scope features.");
    if (m.params.length > settingsOf(m)) fail(`There are ${m.params.length} settings. The limit is ${settingsOf(m)}.`);
    for (const [i, p] of m.params.entries()) {
        checkText(p.label, `The label of setting ${i + 1}`, width("OscPackageParam", "label"));
        if (![p.initial, p.low, p.high].every(Number.isFinite)) fail(`"${p.label}": default, min and max must be numbers.`);
        if (!(p.low <= p.initial && p.initial <= p.high)) fail(`"${p.label}": the default must lie between min and max.`);
    }
}

// How far one press of Left or Right moves a setting on the instrument (src/ui/editors/plugin_properties.cpp): the
// power of ten that makes 200 to 2000 steps of its range. 0: the setting is fixed.
export const stepOf = ({low, high}) => high > low ? Number(`1e${Math.floor(Math.log10((high - low) / 200))}`) : 0;

// plugin.json (docs/PLUGINS.md) as the manifest of a package.
export function manifestOf(json) {
    if (typeof json !== "object" || !json) fail("plugin.json must hold one object.");
    const known = ["id", "name", "source", "abi", "features", "unit", "decimals", "revision", "params", "files"];
    for (const key of Object.keys(json)) if (!known.includes(key)) fail(`plugin.json: "${key}" is not a known key. Known: ${known.join(", ")}.`);
    if (!Object.hasOwn(sources, json.source)) fail(`plugin.json: source must be one of ${Object.keys(sources).join(", ")}.`);
    if (json.params !== undefined && !Array.isArray(json.params)) fail("plugin.json: params must be a list.");
    const {kind, source} = sources[json.source], block = kind === abi.OSC_KIND_BLOCK;
    if (block && ("unit" in json || "decimals" in json)) fail("plugin.json: a block plugin gives units and decimals with its readouts. Remove unit and decimals.");
    const wanted = json.features ?? [], settings = json.params ?? [], features = featuresFor({kind, source});
    if (!Array.isArray(wanted) || new Set(wanted).size !== wanted.length || wanted.some(name => !Object.hasOwn(features, name)))
        fail(`plugin.json: features must be a list of different names out of ${Object.keys(features).join(", ")}.`);
    if (json.abi !== undefined && !Minors.some(minor => versionName(minor) === json.abi)) fail(`plugin.json: abi must be ${Minors.map(m => `"${versionName(m)}"`).join(" or ")}.`);
    // The lowest version that has all the plugin asks for: it runs on more instruments.
    const abiMinor = json.abi ? Number(json.abi.split(".")[1]) : wanted.length || needs02({kind, source}) || (block && settings.length > abi.OSC_MAX_PARAMS) ? 2 : 1;
    const manifest = {
        id: json.id, name: json.name, kind, source, abiMinor, features: bitsOf(features, wanted), revision: json.revision ?? 1,
        unit: block ? "-" : json.unit, decimals: block ? 0 : json.decimals ?? 3,
        params: settings.map(p => ({label: p?.label, initial: p?.default, low: p?.min, high: p?.max})),
    };
    checkManifest(manifest);
    return manifest;
}

const checksum = bytes => crc32(bytes.subarray(abi.OSC_PACKAGE_HEADER_BYTES), crc32(bytes.subarray(0, abi.OSC_PACKAGE_CRC_OFFSET)));

export function pack(manifest, wasm) {
    checkManifest(manifest);
    new Module(wasm).check(manifest.kind);
    const {params, abiMinor, features: flags, ...fields} = manifest, code = abi.OSC_PACKAGE_HEADER_BYTES + params.length * abi.OSC_PACKAGE_PARAM_BYTES;
    const bytes = Buffer.alloc(code + wasm.length);
    write("OscPackageHeader", bytes, 0, {
        ...fields, magic: abi.OSC_PACKAGE_MAGIC, abi_major: abi.OSC_ABI_MAJOR, abi_minor: abiMinor,
        wasm_bytes: wasm.length, param_count: params.length, reserved: Uint8Array.of(flags),
    });
    params.forEach((p, i) => write("OscPackageParam", bytes, abi.OSC_PACKAGE_HEADER_BYTES + i * abi.OSC_PACKAGE_PARAM_BYTES, p));
    bytes.set(wasm, code);
    write("OscPackageHeader", bytes, 0, {crc32: checksum(bytes)});
    return bytes;
}

// A text field: at least one character, one NUL, and zero to its end.
function checkField(bytes, offset, record, field) {
    const {offset: at, count} = records[record].fields[field];
    const raw = bytes.subarray(offset + at, offset + at + count), end = raw.indexOf(0);
    if (end < 1 || raw.subarray(end).some(b => b)) fail(`The text field "${field}" is not terminated and padded with zeros.`);
}

export const describeAbi = m => ({version: versionName(m.abiMinor), features: namesOf(featuresFor(m), m.features)});

// The manifest and the module of a package, after every check the instrument makes.
export function unpack(bytes) {
    bytes = Buffer.from(bytes);
    if (bytes.length < abi.OSC_PACKAGE_HEADER_BYTES || bytes.toString("latin1", 0, 4) !== abi.OSC_PACKAGE_MAGIC) fail("This is not an OPL1 package.");
    const h = read("OscPackageHeader", bytes);
    if (h.abi_major !== abi.OSC_ABI_MAJOR || !Minors.includes(h.abi_minor))
        fail(`The package is for ABI ${h.abi_major}.${h.abi_minor}. This SDK knows ${Minors.map(versionName).join(" and ")}.`);
    if (!sourceName(h.kind, h.source)) fail(`Kind ${h.kind} with source ${h.source} is unknown.`);
    checkWhole(h.param_count, "param_count", 0, settingsOf({kind: h.kind, abiMinor: h.abi_minor}));
    checkWhole(h.wasm_bytes, "wasm_bytes", 1, abi.OSC_MAX_WASM_BYTES);
    const code = abi.OSC_PACKAGE_HEADER_BYTES + h.param_count * abi.OSC_PACKAGE_PARAM_BYTES;
    if (bytes.length !== code + h.wasm_bytes) fail(`The package has ${bytes.length} bytes, its header says ${code + h.wasm_bytes}.`);
    const [flags, ...reserved] = h.reserved;
    if (reserved.some(b => b) || (h.abi_minor === 1 && flags)) fail("Reserved bytes are not zero.");
    if (h.crc32 !== checksum(bytes)) fail("The checksum does not match: the file is damaged.");
    for (const field of ["id", "name", "unit"]) checkField(bytes, 0, "OscPackageHeader", field);
    const params = Array.from({length: h.param_count}, (_, i) => {
        const at = abi.OSC_PACKAGE_HEADER_BYTES + i * abi.OSC_PACKAGE_PARAM_BYTES;
        checkField(bytes, at, "OscPackageParam", "label");
        return read("OscPackageParam", bytes, at);
    });
    const {id, name, unit, kind, source, abi_minor: abiMinor, revision, decimals} = h;
    const manifest = {id, name, kind, source, abiMinor, features: flags, revision, unit, decimals, params};
    checkManifest(manifest);
    const module = new Module(bytes.subarray(code));
    module.check(kind);
    return {manifest, module};
}
