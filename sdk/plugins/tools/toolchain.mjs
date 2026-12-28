// Compiles a plugin directory with clang and wasm-ld into the module of its package.
import {spawnSync} from "node:child_process";
import {mkdtempSync, readFileSync, rmSync} from "node:fs";
import {tmpdir} from "node:os";
import {join, resolve} from "node:path";
import {fileURLToPath} from "node:url";
import {abi, firmwareInclude} from "./abi.mjs";
import {manifestOf, pack} from "./package.mjs";
import {Module} from "./wasm.mjs";

export class BuildError extends Error {}
const fail = message => { throw new BuildError(message); };
const sdk = name => fileURLToPath(new URL(`../${name}`, import.meta.url));
const StackBytes = 8192;

function run(program, args) {
    const {status, stdout, stderr, error} = spawnSync(program, args, {encoding: "utf8"});
    return {ok: !error && status === 0, text: `${stdout ?? ""}${stderr ?? ""}`.trim() || error?.message || ""};
}

// The program of an environment variable, or the first one in PATH that passes `usable`.
function find(variable, base, usable) {
    if (process.env[variable]) return process.env[variable];
    const versions = Array.from({length: 16}, (_, i) => `${base}-${30 - i}`);
    return [base, ...versions].find(usable);
}

function toolchain() {
    const clang = find("CLANG", "clang", program => / wasm32 /.test(run(program, ["--print-targets"]).text))
        ?? fail("No clang with the wasm32 target was found. Install LLVM's clang (15 or later), or set CLANG to its path.");
    const linker = find("WASM_LD", "wasm-ld", program => run(program, ["--version"]).ok)
        ?? fail("wasm-ld was not found. Install LLVM's lld, or set WASM_LD to its path.");
    return {clang, linker};
}

function description(directory) {
    const content = readFileSync(join(directory, "plugin.json"), "utf8");
    try {
        return JSON.parse(content);
    } catch (error) {
        return fail(`plugin.json: ${error.message}`);
    }
}

// {manifest, wasm, package, warnings} of the plugin whose plugin.json is in `directory`.
export function build(directory) {
    const json = description(directory), manifest = manifestOf(json);
    if (!Array.isArray(json.files) || !json.files.length || json.files.some(file => typeof file !== "string")) fail('plugin.json: files must list the C files, for example ["plugin.c"].');
    const {clang, linker} = toolchain(), work = mkdtempSync(join(tmpdir(), "osc-plugin-"));
    try {
        const warnings = [], objects = [...json.files.map(file => resolve(directory, file)), sdk("support/memory.c")].map((file, i) => {
            const object = join(work, `${i}.o`);
            const {ok, text} = run(clang, ["--target=wasm32-unknown-unknown", "-mcpu=mvp", "-std=c11", "-O2", "-fno-unroll-loops", "-mllvm", "-disable-lsr", "-ffreestanding", "-fno-math-errno",
                "-ffunction-sections", "-fdata-sections", "-Wall", "-Wextra", `-DOSC_PLUGIN_ABI_MINOR=${manifest.abiMinor}`, `-DOSC_PLUGIN_FEATURES=${manifest.features}`, `-I${sdk("include")}`, `-I${firmwareInclude}`, "-c", file, "-o", object]);
            if (!ok) fail(text);
            if (text) warnings.push(text);
            return object;
        });
        const output = join(work, "plugin.wasm");
        // LLVM 22 made --stack-first the default: the stack would lie over the input and output blocks.
        const order = /--no-stack-first/.test(run(linker, ["--help"]).text) ? ["--no-stack-first"] : [];
        const {ok, text} = run(linker, ["--no-entry", "--gc-sections", "--strip-debug", "--compress-relocations", "--fatal-warnings", ...order,
            `--global-base=${abi.OSC_GUEST_OFFSET}`, `--initial-memory=${abi.OSC_MEMORY_BYTES}`, `--max-memory=${abi.OSC_MEMORY_BYTES}`,
            "-z", `stack-size=${StackBytes}`, ...objects, "-o", output]);
        if (!ok) fail(/undefined symbol/.test(text) ? `${text}\nA plugin has no C library. osc_math.h has log, exp, pow, sin and cos.` : text);
        const wasm = new Module(readFileSync(output)).normalized(manifest.kind, StackBytes);
        return {manifest, wasm, package: pack(manifest, wasm), warnings};
    } finally {
        rmSync(work, {recursive: true, force: true});
    }
}
