// The .OPL package: plugin.json and a module in, one file out, and the checks of abi.h on the way back.
import {crc32} from "node:zlib";
import {abi, read, records, write} from "./abi.mjs";
import {Module} from "./wasm.mjs";

export class PackageError extends Error {}
const fail = message => { throw new PackageError(message); };

// "dc_voltage", "scope_ch1", ...: the OSC_SOURCE_* names of abi.h, each with the kind it belongs to.
export const sources = Object.fromEntries(Object.keys(abi).filter(key => key.startsWith("OSC_SOURCE_")).map(key => {
    const name = key.slice("OSC_SOURCE_".length).toLowerCase();
    return [name, {kind: /^(scope_|awg$)/.test(name) ? abi.OSC_KIND_BLOCK : abi.OSC_KIND_SCALAR, source: abi[key]}];
}));
export const sourceName = (kind, source) => Object.keys(sources).find(name => sources[name].kind === kind && sources[name].source === source);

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
    if (m.params.length > abi.OSC_MAX_PARAMS) fail(`There are ${m.params.length} settings. The limit is ${abi.OSC_MAX_PARAMS}.`);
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
    const known = ["id", "name", "source", "unit", "decimals", "revision", "params", "files"];
    for (const key of Object.keys(json)) if (!known.includes(key)) fail(`plugin.json: "${key}" is not a known key. Known: ${known.join(", ")}.`);
    if (!Object.hasOwn(sources, json.source)) fail(`plugin.json: source must be one of ${Object.keys(sources).join(", ")}.`);
    if (json.params !== undefined && !Array.isArray(json.params)) fail("plugin.json: params must be a list.");
    const {kind, source} = sources[json.source], block = kind === abi.OSC_KIND_BLOCK;
    if (block && ("unit" in json || "decimals" in json)) fail("plugin.json: a block plugin gives units and decimals with its readouts. Remove unit and decimals.");
    const manifest = {
        id: json.id, name: json.name, kind, source, revision: json.revision ?? 1,
        unit: block ? "-" : json.unit, decimals: block ? 0 : json.decimals ?? 3,
        params: (json.params ?? []).map(p => ({label: p?.label, initial: p?.default, low: p?.min, high: p?.max})),
    };
    checkManifest(manifest);
    return manifest;
}

const checksum = bytes => crc32(bytes.subarray(abi.OSC_PACKAGE_HEADER_BYTES), crc32(bytes.subarray(0, abi.OSC_PACKAGE_CRC_OFFSET)));

export function pack(manifest, wasm) {
    checkManifest(manifest);
    new Module(wasm).check(manifest.kind);
    const {params, ...fields} = manifest, code = abi.OSC_PACKAGE_HEADER_BYTES + params.length * abi.OSC_PACKAGE_PARAM_BYTES;
    const bytes = Buffer.alloc(code + wasm.length);
    write("OscPackageHeader", bytes, 0, {
        ...fields, magic: abi.OSC_PACKAGE_MAGIC, abi_major: abi.OSC_ABI_MAJOR, abi_minor: abi.OSC_ABI_MINOR,
        wasm_bytes: wasm.length, param_count: params.length,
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

// The manifest and the module of a package, after every check the instrument makes.
export function unpack(bytes) {
    bytes = Buffer.from(bytes);
    if (bytes.length < abi.OSC_PACKAGE_HEADER_BYTES || bytes.toString("latin1", 0, 4) !== abi.OSC_PACKAGE_MAGIC) fail("This is not an OPL1 package.");
    const h = read("OscPackageHeader", bytes);
    if (h.abi_major !== abi.OSC_ABI_MAJOR || h.abi_minor !== abi.OSC_ABI_MINOR)
        fail(`The package is for ABI ${h.abi_major}.${h.abi_minor}. This SDK has ABI ${abi.OSC_ABI_MAJOR}.${abi.OSC_ABI_MINOR}.`);
    if (!sourceName(h.kind, h.source)) fail(`Kind ${h.kind} with source ${h.source} is unknown.`);
    checkWhole(h.param_count, "param_count", 0, abi.OSC_MAX_PARAMS);
    checkWhole(h.wasm_bytes, "wasm_bytes", 1, abi.OSC_MAX_WASM_BYTES);
    const code = abi.OSC_PACKAGE_HEADER_BYTES + h.param_count * abi.OSC_PACKAGE_PARAM_BYTES;
    if (bytes.length !== code + h.wasm_bytes) fail(`The package has ${bytes.length} bytes, its header says ${code + h.wasm_bytes}.`);
    if (h.reserved.some(b => b)) fail("Reserved bytes are not zero.");
    if (h.crc32 !== checksum(bytes)) fail("The checksum does not match: the file is damaged.");
    for (const field of ["id", "name", "unit"]) checkField(bytes, 0, "OscPackageHeader", field);
    const params = Array.from({length: h.param_count}, (_, i) => {
        const at = abi.OSC_PACKAGE_HEADER_BYTES + i * abi.OSC_PACKAGE_PARAM_BYTES;
        checkField(bytes, at, "OscPackageParam", "label");
        return read("OscPackageParam", bytes, at);
    });
    const {id, name, unit, kind, source, revision, decimals} = h;
    const manifest = {id, name, kind, source, revision, unit, decimals, params};
    checkManifest(manifest);
    const module = new Module(bytes.subarray(code));
    module.check(kind);
    return {manifest, module};
}
