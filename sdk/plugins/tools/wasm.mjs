// WebAssembly 1.0 modules as the instrument takes them: reads what the linker made, keeps the parts the
// profile allows, and checks the result again the way a finished package is checked.
import {abi} from "./abi.mjs";

const Section = {Custom: 0, Type: 1, Import: 2, Function: 3, Table: 4, Memory: 5, Global: 6, Export: 7, Start: 8, Element: 9, Code: 10, Data: 11};
const names = Object.fromEntries(Object.entries(Section).map(([name, id]) => [id, name.toLowerCase()]));
const Kind = {Function: 0, Table: 1, Memory: 2, Global: 3};
const F64 = 0x7c, I32 = 0x7f;
const magic = Buffer.from("0061736d01000000", "hex");
const signatures = {
    [abi.OSC_KIND_SCALAR]: {name: abi.OSC_EVAL_EXPORT, parameters: Array(1 + abi.OSC_MAX_PARAMS).fill(F64), results: [F64]},
    [abi.OSC_KIND_BLOCK]: {name: abi.OSC_STEP_EXPORT, parameters: [I32], results: [I32]},
};
signatures[abi.OSC_KIND_EXTENSION] = signatures[abi.OSC_KIND_BLOCK]; // The same step with more in its page.

export class ModuleError extends Error {}
const fail = message => { throw new ModuleError(message); };

class Reader {
    constructor(bytes, at = 0) { this.bytes = bytes; this.at = at; }
    get more() { return this.at < this.bytes.length; }
    byte() { return this.more ? this.bytes[this.at++] : fail("The module ends in the middle of an item."); }
    take(count) {
        if (count > this.bytes.length - this.at) fail("The module ends in the middle of an item.");
        return this.bytes.subarray(this.at, this.at += count);
    }
    unsigned() {
        let value = 0;
        for (let shift = 0; shift < 35; shift += 7) {
            const b = this.byte();
            value += (b & 127) * 2 ** shift;
            if (b < 128) return value;
        }
        return fail("An integer is longer than WebAssembly 1.0 allows.");
    }
    signed() { // As far as the tools need it: the address of a segment, the first value of a global.
        let value = 0n, shift = 0n, b;
        do { b = this.byte(); value |= BigInt(b & 127) << shift; shift += 7n; } while (b > 127 && shift < 70n);
        return Number(b & 64 ? value - (1n << shift) : value);
    }
    text() { return Buffer.from(this.take(this.unsigned())).toString("latin1"); }
    vector(item) { return Array.from({length: this.unsigned()}, (_, i) => item(i)); }
}

const leb = value => {
    const out = [];
    do { out.push(value % 128 + (value > 127 ? 128 : 0)); value = Math.floor(value / 128); } while (value);
    return Buffer.from(out);
};
const signedLeb = value => {
    const out = [];
    for (;;) {
        const b = value & 127;
        value >>= 7;
        if ((value === 0 && !(b & 64)) || (value === -1 && b & 64)) return Buffer.from([...out, b]);
        out.push(b | 128);
    }
};
const text = value => Buffer.concat([leb(value.length), Buffer.from(value, "latin1")]);
const vector = items => Buffer.concat([leb(items.length), ...items]);
const section = (id, body) => Buffer.concat([Buffer.of(id), leb(body.length), body]);

// One instruction: {op, start, end, target?}. Refuses every opcode after WebAssembly 1.0.
function instruction(r, where) {
    const start = r.at, op = r.byte(), item = {op, start};
    if (op >= 0x02 && op <= 0x04) {
        const type = r.byte();
        if (![0x40, 0x7c, 0x7d, 0x7e, 0x7f].includes(type)) fail(`${where} has a block with several values. Compile with -mcpu=mvp.`);
    } else if (op === 0x0c || op === 0x0d || op === 0x10 || (op >= 0x20 && op <= 0x24)) item.target = r.unsigned();
    else if (op === 0x0e) { r.vector(() => r.unsigned()); r.unsigned(); }
    else if (op === 0x11) { r.unsigned(); if (r.byte()) fail(`${where} calls through a second table. Compile with -mcpu=mvp.`); }
    else if (op >= 0x28 && op <= 0x3e) { r.unsigned(); r.unsigned(); }
    else if (op === 0x3f || op === 0x40) r.byte();
    else if (op === 0x41 || op === 0x42) r.signed();
    else if (op === 0x43) r.take(4);
    else if (op === 0x44) r.take(8);
    else if (!(op <= 0x01 || op === 0x05 || op === 0x0b || op === 0x0f || op === 0x1a || op === 0x1b || (op >= 0x45 && op <= 0xbf)))
        fail(`${where} uses instruction 0x${op.toString(16)}, which is not in WebAssembly 1.0. Compile with -mcpu=mvp.`);
    item.end = r.at;
    return item;
}
const usesMemory = op => op >= 0x28 && op <= 0x40;

export class Module {
    constructor(bytes) {
        this.bytes = bytes = Buffer.from(bytes);
        if (!bytes.subarray(0, 8).equals(magic)) fail("This is not a WebAssembly 1.0 module.");
        if (!WebAssembly.validate(bytes)) fail("The WebAssembly validator refuses the module.");
        this.sections = new Map();
        this.custom = new Map();
        const r = new Reader(bytes, 8);
        while (r.more) {
            const id = r.byte(), body = r.take(r.unsigned());
            if (id === Section.Custom) { const c = new Reader(body); this.custom.set(c.text(), body.subarray(c.at)); }
            else if (!(id in names)) fail(`Section ${id} is not in WebAssembly 1.0. Compile with -mcpu=mvp.`);
            else this.sections.set(id, body);
        }
        this.types = this.#items(Section.Type, r => {
            r.byte();
            return {parameters: [...r.take(r.unsigned())], results: [...r.take(r.unsigned())]};
        });
        this.functions = this.#items(Section.Function, r => r.unsigned());
        this.exports = this.#items(Section.Export, r => ({name: r.text(), kind: r.byte(), index: r.unsigned()}));
        this.globals = this.#items(Section.Global, r => {
            const type = r.byte(), mutable = r.byte() === 1, start = r.at;
            const {op} = instruction(r, "A global");
            const value = op === 0x41 ? new Reader(r.bytes, start + 1).signed() : null;
            r.byte();
            return {type, mutable, value};
        });
        this.data = this.#items(Section.Data, r => {
            if (r.unsigned()) fail("A data segment is not in WebAssembly 1.0 form. Compile with -mcpu=mvp.");
            const start = r.at, {op} = instruction(r, "A data segment");
            const address = op === 0x41 ? new Reader(r.bytes, start + 1).signed() : fail("A data segment has no fixed address.");
            r.byte();
            return {address, size: r.take(r.unsigned()).length};
        });
        this.#readNames();
        this.code = this.#items(Section.Code, (r, i) => this.#body(r.take(r.unsigned()), i));
    }

    #items(id, item) {
        const body = this.sections.get(id);
        if (!body) return [];
        const r = new Reader(body);
        return r.vector(i => item(r, i));
    }

    #readNames() { // The linker's names, for messages only.
        this.names = {functions: new Map(), globals: new Map()};
        if (!this.custom.has("name")) return;
        const r = new Reader(this.custom.get("name"));
        while (r.more) {
            const id = r.byte(), part = new Reader(r.take(r.unsigned()));
            const target = id === 1 ? this.names.functions : id === 7 ? this.names.globals : null;
            if (target) part.vector(() => target.set(part.unsigned(), part.text()));
        }
    }

    functionName(index) { return this.names.functions.get(index) ?? `Function ${index}`; }

    #body(bytes, index) {
        const r = new Reader(bytes);
        let locals = 0;
        r.vector(() => { locals += r.unsigned(); r.byte(); });
        const start = r.at, instructions = [];
        while (r.more) instructions.push(instruction(r, this.functionName(index)));
        return {bytes, start, locals, instructions};
    }

    #uses(test) {
        for (const [i, {instructions}] of this.code.entries())
            if (instructions.some(test)) return this.functionName(i);
        return null;
    }

    // What no plugin may have, in either profile. Throws a ModuleError.
    #checkCommon(kind) {
        const imports = this.#items(Section.Import, r => {
            const from = r.text(), name = r.text(), what = r.byte();
            if (what === Kind.Function) r.unsigned();
            else fail(`The module imports ${from}.${name}.`);
            return name;
        });
        if (imports.length)
            fail(`The module calls ${imports.join(", ")}, which it does not define. There is no C library and no host function to call.`);
        if (this.sections.has(Section.Start)) fail("The module has a start function.");
        const {name, parameters, results} = signatures[kind];
        const entry = this.exports.find(e => e.name === name && e.kind === Kind.Function);
        if (!entry) fail(`The module does not export ${name}.`);
        const type = this.types[this.functions[entry.index]];
        if (type.parameters.join() !== parameters.join() || type.results.join() !== results.join())
            fail(`${name} has another signature than in abi.h.`);
        this.#checkLimits();
        const grow = this.#uses(({op}) => op === 0x40);
        if (grow) fail(`${grow} grows the memory. It has one page of 64 KiB.`);
        return entry;
    }

    #checkLimits() {
        const within = (count, limit, what) => { if (count > limit) fail(`${what}: ${count}. The limit is ${limit}.`); };
        within(this.types.length, abi.OSC_MODULE_TYPES, "Function signatures");
        within(this.functions.length, abi.OSC_MODULE_FUNCTIONS, "Functions");
        within(this.globals.length, abi.OSC_MODULE_GLOBALS, "Global variables of WebAssembly");
        const tables = this.#items(Section.Table, r => {
            r.byte();
            const limited = r.byte(), size = r.unsigned();
            return limited ? r.unsigned() : size;
        });
        for (const size of tables) within(size, abi.OSC_MODULE_TABLE_ELEMENTS, "Functions called through a pointer");
        for (const {parameters} of this.types) within(parameters.length, abi.OSC_FUNCTION_PARAMETERS, "Parameters of a function");
        for (const [i, {locals}] of this.code.entries())
            within(locals, abi.OSC_FUNCTION_LOCALS, `Local variables of ${this.functionName(i)}`);
    }

    // The bytes for a package: only what the profile needs, without names. `stackBytes` is what the linker reserved.
    normalized(kind, stackBytes) {
        const entry = this.#checkCommon(kind);
        const kept = [Section.Type, Section.Function], exports = [[entry.name, Kind.Function, entry.index]];
        if (kind === abi.OSC_KIND_SCALAR) {
            const user = this.#uses(({op}) => usesMemory(op) || op === 0x11 || op === 0x23 || op === 0x24);
            if (user) fail(`${user} uses memory or a global variable. A scalar plugin has only its arguments and local numbers: no arrays, tables, static data or addresses of variables.`);
        } else {
            const stack = this.globals.findIndex((g, i) => this.names.globals.get(i) === "__stack_pointer");
            const top = this.globals[stack < 0 ? 0 : stack]?.value;
            if (top !== undefined && (top - stackBytes < abi.OSC_GUEST_OFFSET || top > abi.OSC_MEMORY_BYTES))
                fail("The linker placed the stack over the input and output blocks. It must lie after the data: --no-stack-first.");
            kept.push(Section.Table, Section.Memory, Section.Global, Section.Element, Section.Data);
            exports.push([abi.OSC_MEMORY_EXPORT, Kind.Memory, 0]);
        }
        const parts = [magic];
        for (let id = Section.Type; id <= Section.Data; ++id) {
            if (id === Section.Export) parts.push(section(id, vector(exports.map(([name, what, index]) =>
                Buffer.concat([text(name), Buffer.of(what), leb(index)])))));
            else if ((kept.includes(id) || id === Section.Code) && this.sections.has(id)) parts.push(section(id, this.sections.get(id)));
        }
        const result = Buffer.concat(parts);
        new Module(result).check(kind);
        return result;
    }

    // The rules of abi.h for the module inside a package.
    check(kind) {
        this.#checkCommon(kind);
        const block = kind !== abi.OSC_KIND_SCALAR;
        if (this.bytes.length > abi.OSC_MAX_WASM_BYTES)
            fail(`The module has ${this.bytes.length} bytes. The limit is ${abi.OSC_MAX_WASM_BYTES}.`);
        if (this.custom.size) fail("The module has custom sections.");
        const allowed = [Section.Type, Section.Function, Section.Export, Section.Code, ...(block
            ? [Section.Table, Section.Memory, Section.Global, Section.Element, Section.Data] : [])];
        for (const id of this.sections.keys())
            if (!allowed.includes(id)) fail(`A ${block ? "block" : "scalar"} plugin cannot have a ${names[id]} section.`);
        if (this.exports.length !== (block ? 2 : 1)) fail("The module exports more than the ABI names.");
        if (!block) return;
        if (!this.exports.some(e => e.name === abi.OSC_MEMORY_EXPORT && e.kind === Kind.Memory)) fail("The module does not export its memory.");
        const [memory] = this.#items(Section.Memory, r => r.byte() === 1 && r.unsigned() === 1 && r.unsigned() === 1);
        if (!memory) fail("The memory must be exactly one page: initial and maximum 65536 bytes.");
        for (const {address, size} of this.data)
            if (address < abi.OSC_GUEST_OFFSET || address + size > abi.OSC_MEMORY_BYTES)
                fail(`A data segment at ${address} lies in the input and output blocks. Link with --global-base=${abi.OSC_GUEST_OFFSET}.`);
    }

    // A copy that counts its instructions as the instrument does and stops itself at `limit`. The count is in
    // the exported global Meter.Count. It is never lower than the instrument's.
    metered(limit) {
        const types = this.types.length, meter = this.functions.length, global = this.globals.length;
        const count = n => Buffer.concat([Buffer.of(0x41), signedLeb(n), Buffer.of(0x10), leb(meter)]);
        const appended = (id, item) => {
            const body = this.sections.get(id);
            if (!body) return section(id, vector([item]));
            const r = new Reader(body), items = r.unsigned();
            return section(id, Buffer.concat([leb(items + 1), body.subarray(r.at), item]));
        };
        const bodies = this.code.map(({bytes, start, instructions}) => {
            const parts = [bytes.subarray(0, start)];
            // A run of instructions that execute together is counted before it. The end of a block is reached by
            // branches too, so it belongs to the run after it.
            let run = [], runCount = 0;
            const flush = () => { if (runCount) parts.push(count(runCount)); parts.push(...run); run = []; runCount = 0; };
            for (const [i, {op, start: from, end}] of instructions.entries()) {
                const piece = bytes.subarray(from, end), last = i === instructions.length - 1;
                if (op === 0x0b && !last) { flush(); parts.push(piece); runCount = 1; continue; }
                run.push(piece);
                ++runCount;
                if ((op >= 0x02 && op <= 0x05) || (op >= 0x0c && op <= 0x0f) || last) flush();
            }
            const body = Buffer.concat(parts);
            return Buffer.concat([leb(body.length), body]);
        });
        const check = Buffer.concat([Buffer.of(0, 0x23), leb(global), Buffer.of(0x20, 0, 0x6a, 0x24), leb(global), Buffer.of(0x23), leb(global),
            Buffer.of(0x41), signedLeb(limit), Buffer.of(0x4b, 0x04, 0x40, 0x00, 0x0b, 0x0b)]);
        bodies.push(Buffer.concat([leb(check.length), check]));
        const parts = [magic];
        for (let id = Section.Type; id <= Section.Data; ++id) {
            if (id === Section.Type) parts.push(appended(id, Buffer.of(0x60, 1, I32, 0)));
            else if (id === Section.Function) parts.push(appended(id, leb(types)));
            else if (id === Section.Global) parts.push(appended(id, Buffer.of(I32, 1, 0x41, 0, 0x0b)));
            else if (id === Section.Export) parts.push(appended(id, Buffer.concat([text(Module.Count), Buffer.of(Kind.Global), leb(global)])));
            else if (id === Section.Code) parts.push(section(id, vector(bodies)));
            else if (this.sections.has(id)) parts.push(section(id, this.sections.get(id)));
        }
        return Buffer.concat(parts);
    }
    static Count = "osc.instructions";
}
