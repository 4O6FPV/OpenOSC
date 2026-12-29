// The ABI's numbers and record layouts, read from include/openosc/plugin/abi.h: the header stays the only
// place that defines them.
import {readFileSync} from "node:fs";
import {fileURLToPath} from "node:url";

export const firmwareInclude = fileURLToPath(new URL("../../../include/", import.meta.url));
const source = readFileSync(`${firmwareInclude}openosc/plugin/abi.h`, "utf8").replace(/\/\*[\s\S]*?\*\//g, "");

export const abi = {};

// Constants are sums, products and shifts of integers and of the names before them.
function number(expression) {
    const text = expression.replace(/\b(0x[0-9a-f]+|\d+)u\b/gi, "$1").replace(/\bOSC_\w+/g, name => {
        if (typeof abi[name] !== "number") throw new Error(`abi.h: ${name} is used before its value`);
        return String(abi[name]);
    });
    if (!/^[\da-fx+*<() ]+$/i.test(text)) throw new Error(`abi.h: cannot read "${expression}"`);
    return Function(`"use strict"; return (${text}) >>> 0;`)();
}

for (const [, name, value] of source.matchAll(/^#define (OSC_\w+) ("[^"]*"|[^"\s].*)$/gm))
    abi[name] = value.startsWith('"') ? value.slice(1, -1) : number(value);
for (const [, body] of source.matchAll(/\benum \{([^}]*)\}/g))
    for (const [, name, value] of body.matchAll(/(OSC_\w+) = ([^,\n]+)/g)) abi[name] = number(value.trim());

// The constants of one prefix by the rest of their names in lower case: {hold: 1, log: 2, ...} for "OSC_FEATURE_".
export const named = prefix => Object.fromEntries(Object.entries(abi).filter(([name]) => name.startsWith(prefix))
    .map(([name, value]) => [name.slice(prefix.length).toLowerCase(), value]));
export const bitsOf = (names, list) => list.reduce((bits, name) => bits | names[name], 0);
export const namesOf = (names, bits) => Object.keys(names).filter(name => bits & names[name]);

const types = {char: [1, "Text"], uint8_t: [1, "Uint8"], int16_t: [2, "Int16"], uint16_t: [2, "Uint16"], int32_t: [4, "Int32"], uint32_t: [4, "Uint32"], float: [4, "Float32"], double: [8, "Float64"]};

// Fields in C order with natural alignment: {offset, size, count, type} by name. A union's members share an offset.
function layout(body) {
    const fields = {};
    let end = 0, align = 1, union = null;
    for (const line of body.split(/[;{}]/).map(s => s.trim()).filter(Boolean)) {
        if (line === "union") { union = {start: null, end: 0}; continue; }
        const [, type, names] = line.match(/^(\w+) (.+)$/s);
        const [size, kind] = types[type] ?? [records[type].bytes, type];
        const alignment = types[type]?.[0] ?? records[type].align;
        align = Math.max(align, alignment);
        for (const declarator of names.split(",").map(s => s.trim())) {
            const [name, ...dimensions] = declarator.split("[").map(s => s.replace("]", ""));
            const count = dimensions.reduce((product, d) => product * number(d), 1);
            const at = Math.ceil((union?.start ?? end) / alignment) * alignment;
            fields[name] = {offset: at, size, count, type: kind, array: dimensions.length > 0};
            if (union) { union.start ??= at; union.end = Math.max(union.end, at + size * count); }
            end = union ? union.end : at + size * count;
        }
    }
    return {fields, align, bytes: Math.ceil(end / align) * align};
}

export const records = {};
for (const [, name, body] of source.matchAll(/typedef struct (\w+) \{([\s\S]*?)\n\} \1;/g)) records[name] = layout(body);

const text = bytes => {
    const end = bytes.indexOf(0);
    return Buffer.from(end < 0 ? bytes : bytes.subarray(0, end)).toString("latin1");
};

// Reads one record at `offset` of a Uint8Array into a plain object: all its fields, or those of the list `only`.
export function read(name, bytes, offset = 0, only = Object.keys(records[name].fields)) {
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const result = {};
    for (const field of only) {
        const {offset: at, size, count, type, array} = records[name].fields[field], start = offset + at;
        if (type === "Text") result[field] = text(bytes.subarray(start, start + count));
        else if (type === "Uint8" && array) result[field] = bytes.slice(start, start + count);
        else {
            const one = i => records[type] ? read(type, bytes, start + i * size) : view[`get${type}`](start + i * size, true);
            result[field] = array ? Array.from({length: count}, (_, i) => one(i)) : one(0);
        }
    }
    return result;
}

// The first `count` records of an array field, for a list whose length another field gives.
export function items(name, field, bytes, offset, count) {
    const {offset: at, size, type} = records[name].fields[field];
    return Array.from({length: count}, (_, i) => read(type, bytes, offset + at + i * size));
}

// Writes the named fields; the others keep their bytes.
export function write(name, bytes, offset, values) {
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    for (const [field, value] of Object.entries(values)) {
        const {offset: at, size, count, type, array} = records[name].fields[field];
        const start = offset + at;
        if (type === "Text") {
            bytes.fill(0, start, start + count);
            bytes.set(Buffer.from(value, "latin1").subarray(0, count), start);
        } else if (type === "Uint8" && array) bytes.set(value.subarray(0, count), start);
        else (array ? value : [value]).forEach((v, i) => records[type] ? write(type, bytes, start + i * size, v) : view[`set${type}`](start + i * size, v, true));
    }
}
