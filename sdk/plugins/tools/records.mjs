// Scope records from files, as Plugin.scope() takes them: what the instrument saves with Analyze > Save waveform
// (CSV or RAW, also gzipped), or plain bytes of another source.
import {readFileSync} from "node:fs";
import {crc32, gunzipSync} from "node:zlib";
import {resolve} from "node:path";
import {abi} from "./abi.mjs";
import {signals} from "./signals.mjs";

export class RecordError extends Error {}
const fail = message => { throw new RecordError(message); };

const Centre = 128; // The files hold signed codes, a plugin gets 0..255.

// The line from codes to volts of abi.h, from the instrument's own numbers. Nothing for an uncalibrated channel.
const calibration = ({calibrated, voltsPerCode, zeroCode, probe}) => calibrated
    ? {voltsPerCode: voltsPerCode * probe, voltsOffset: (-Centre - zeroCode) * voltsPerCode * probe} : {};

// Both readers give null for a channel that is off.

// src/data/raw_capture.cpp: a header of 160 bytes, then the codes, CH1 and CH2 in turn when both are on.
const Raw = {Magic: "OSCRAW1\0", HeaderBytes: 160, ChannelsAt: 52, ChannelBytes: 40};
function raw(bytes, channel) {
    if (bytes.length < Raw.HeaderBytes || bytes.readUInt32LE(156) !== crc32(bytes.subarray(0, 156))) fail("The header of the RAW file is damaged.");
    const total = bytes.readUInt32LE(16), enabled = bytes[50], data = bytes.subarray(Raw.HeaderBytes);
    if (data.length !== bytes.readUInt32LE(12) || bytes.readUInt32LE(152) !== crc32(data)) fail("The RAW file is damaged or incomplete.");
    const stride = enabled === 3 ? 2 : 1, first = stride === 2 ? channel - 1 : 0;
    if (enabled < 1 || enabled > 3 || data.length !== total * stride) fail("The RAW file contradicts itself: its channels and samples do not give its size.");
    if (!(enabled >> (channel - 1) & 1)) return null;
    const at = Raw.ChannelsAt + (channel - 1) * Raw.ChannelBytes;
    return {
        samples: Uint8Array.from({length: total}, (_, i) => data[first + i * stride] ^ Centre),
        rate: bytes.readUInt32LE(40) / bytes.readUInt32LE(44),
        secondsPerDiv: Number(bytes.readBigUInt64LE(136)) * 1e-9,
        trigger: bytes[49] & 2 ? bytes.readUInt32LE(132) : abi.OSC_NO_TRIGGER,
        amperes: bytes[at + 34] === 1,
        ...calibration({
            calibrated: bytes[at + 31] === 1, voltsPerCode: bytes.readDoubleLE(at + 12), zeroCode: bytes.readDoubleLE(at + 20),
            probe: bytes.readUInt32LE(at + 4) / bytes.readUInt32LE(at + 8),
        }),
    };
}

// src/data/csv.cpp: lines of "# key=value,..." with the settings, a heading, then a line for every sample.
function csv(content, channel) {
    const lines = content.split(/\r?\n/), heading = lines.findIndex(line => line && !line.startsWith("#"));
    const column = (lines[heading] ?? "").split(",").indexOf(`ch${channel}_code`);
    if (column < 0) fail("This is not a Scope CSV of OpenOSC: it has no column with codes.");
    const values = text => Object.fromEntries(text.split(",").map(pair => pair.trim().split("=")));
    const comments = lines.slice(0, heading).map(line => line.slice(1).trim());
    const record = values(comments.filter(line => !/^ch\d:/.test(line)).join(","));
    const own = values(comments.find(line => line.startsWith(`ch${channel}:`))?.slice(4) ?? "");
    const ratio = text => { const [a, b = 1] = String(text).split("/").map(Number); return a / b; };
    const rows = lines.slice(heading + 1).filter(Boolean);
    if (rows.length && !rows[0].split(",")[column]) return null;
    const samples = Uint8Array.from(rows, (line, i) => {
        const text = line.split(",")[column], code = text ? Number(text) : NaN;
        if (!Number.isInteger(code) || code < -Centre || code >= Centre) fail(`Sample ${i} of the CSV has no valid code.`);
        return code + Centre;
    });
    if (samples.length !== Number(record.samples)) fail(`The CSV is incomplete: ${samples.length} of ${record.samples} samples.`);
    return {
        samples, rate: ratio(record.sample_rate),
        trigger: record.triggered === "1" ? Number(record.trigger_index) : abi.OSC_NO_TRIGGER,
        amperes: own.unit === "A",
        ...calibration({calibrated: own.calibrated === "1", voltsPerCode: Number(own.volts_code), zeroCode: Number(own.zero_code), probe: ratio(own.probe)}),
    };
}

// A made-up signal by its name, or else a file. The options are those of the signal or of readRecord().
export const openRecord = (source, {directory, ...options} = {}) =>
    Object.hasOwn(signals, source) ? signals[source](options) : readRecord(directory ? resolve(directory, source) : source, options);

// The record of one channel in a file, with the other channel as `other` when it is on. Plain bytes are codes 0..255,
// or -128..127 with `signed`, and need their `rate`.
export function readRecord(path, {channel = 1, rate, signed = false, voltsPerCode, voltsOffset} = {}) {
    if (voltsPerCode !== undefined && !(voltsPerCode > 0)) fail("The volts per code must be above zero.");
    let bytes = readFileSync(path);
    if (bytes[0] === 0x1f && bytes[1] === 0x8b) bytes = gunzipSync(bytes);
    const isRaw = bytes.toString("latin1", 0, 8) === Raw.Magic;
    let record;
    if (isRaw || /\.csv(\.gz)?$/i.test(path)) {
        const reader = isRaw ? raw : csv;
        if (!isRaw) bytes = bytes.toString("latin1");
        record = reader(bytes, channel) ?? fail(`CH${channel} is off in this record.`);
        const other = reader(bytes, 3 - channel);
        if (other) record.other = other;
    } else record = {samples: signed ? Uint8Array.from(bytes, code => code ^ Centre) : new Uint8Array(bytes), rate, voltsPerCode, voltsOffset};
    if (!(record.rate > 0 && record.rate < Infinity)) fail("The file does not tell its sample rate: give it with --rate, in samples per second.");
    if (!record.samples.length) fail("The record is empty.");
    return record;
}
