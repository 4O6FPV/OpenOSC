// Declarative UART profiles. The file contains fixed records, never commands or a Wasm module.
import {crc32} from "node:zlib";
import {abi, records, write} from "./abi.mjs";
import {PackageError} from "./package.mjs";

const fail = message => { throw new PackageError(message); };
const keys = ["name", "baud", "bits", "parity", "stop", "msbFirst", "inverted", "format", "channel"];

export function presets(list) {
    if (!Array.isArray(list) || !list.length || list.length > abi.OSC_UART_PRESETS)
        fail(`Expected 1 to ${abi.OSC_UART_PRESETS} UART presets.`);
    const layout = records.OscUartPreset;
    const bytes = Buffer.alloc(layout.bytes * list.length);
    list.forEach((entry, i) => {
        if (!entry || typeof entry !== "object" || Object.keys(entry).some(k => !keys.includes(k)))
            fail(`Preset ${i + 1} accepts only ${keys.join(", ")}.`);
        const {name, baud, bits = 8, parity = "none", stop = 1, msbFirst = false, inverted = false, format = "hex", channel = 1} = entry;
        if (typeof name !== "string" || !/^[ -~]{1,15}$/.test(name) || !name.trim()) fail("Give each preset a name of 1 to 15 printable ASCII characters.");
        if (!Number.isInteger(baud) || baud < 50 || baud > 20000000) fail("Baud must be an integer from 50 to 20000000.");
        const index = ["none", "even", "odd", "mark", "space"].indexOf(parity);
        if (index < 0 || ![5, 6, 7, 8, 9].includes(bits) || ![1, 1.5, 2].includes(stop) ||
            ![1, 2].includes(channel) || !["hex", "ascii"].includes(format) ||
            typeof inverted !== "boolean" || typeof msbFirst !== "boolean") fail(`Invalid UART settings for "${name}".`);
        const pos = i * layout.bytes, end = pos + layout.fields.crc.offset;
        write("OscUartPreset", bytes, pos, {magic: "UAR1", name, baud, bits, parity: index, stop_half_bits: 2 * stop,
            msb_first: +msbFirst, inverted: +inverted, ascii: +(format === "ascii"), channel: channel - 1});
        bytes.writeUInt32LE(crc32(bytes.subarray(pos, end)), end);
    });
    return bytes;
}
