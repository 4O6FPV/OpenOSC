// The pictures a block plugin draws in rows: the canvas in RGB332, and the larger one of ABI 0.4 in RGB565.
import {abi, read, records} from "./abi.mjs";
import {fail} from "./checks.mjs";

const rowsAt = abi.OSC_OUTPUT_OFFSET + records.OscOutput.fields.rows.offset;

/*
 * width, height   in pixels.
 * rows            the most rows of one step.
 * blank()         black pixels for a new job.
 * put()           the rows of one step, from the plugin's page into `pixels`.
 * rgb()           one pixel as red, green and blue of 0..255.
 */
export const canvas = {
    width: abi.OSC_CANVAS_WIDTH, height: abi.OSC_CANVAS_HEIGHT, rows: abi.OSC_OUTPUT_ROWS,
    blank() { return new Uint8Array(this.width * this.height); },
    put(pixels, memory, first, count) { pixels.set(memory.subarray(rowsAt, rowsAt + count * this.width), first * this.width); },
    rgb: c => [(c >> 5) * 255 / 7, (c >> 2 & 7) * 255 / 7, (c & 3) * 85],
};

const clip = value => Math.min(Math.max(value, 0), 255);
const pack = (r, g, b) => r >> 3 << 11 | g >> 2 << 5 | b >> 3;

// Full-range YUV as RGB565.
function yuv(y, u, v) {
    u -= 128;
    v -= 128;
    return pack(clip(y + (359 * v + 128 >> 8)), clip(y + (-88 * u - 183 * v + 128 >> 8)), clip(y + (454 * u + 128 >> 8)));
}

// Plane `name` of a planar row, sample by sample: `size` bytes at the address `word`, or OSC_STREAM_CONSTANT with one value for all.
function plane(memory, name, word, size) {
    const value = word - abi.OSC_STREAM_CONSTANT;
    if (value >= 0 && value <= 255) return () => value;
    if (word + size > memory.length) fail(`Plane ${name} of a row is at ${word}. It takes ${size} bytes of the page, or OSC_STREAM_CONSTANT + 0..255.`);
    return x => memory[word + x];
}

// The rows of ABI 0.4 by OscStream.format: the bytes from one to the next, and row(memory, at), which gives pixel x as RGB565.
const formats = {
    [abi.OSC_STREAM_RGB565]: {bytes: 2 * abi.OSC_STREAM_WIDTH, row: (memory, at) => x => memory[at + 2 * x] | memory[at + 2 * x + 1] << 8},
    [abi.OSC_STREAM_YUYV]: {bytes: 2 * abi.OSC_STREAM_WIDTH, row: (memory, at) => x => yuv(memory[at + 2 * x], memory[at + 4 * (x >> 1) + 1], memory[at + 4 * (x >> 1) + 3])},
    [abi.OSC_STREAM_GRAY8]: {bytes: abi.OSC_STREAM_WIDTH, row: (memory, at) => x => pack(memory[at + x], memory[at + x], memory[at + x])},
    [abi.OSC_STREAM_PLANAR]: {bytes: records.OscStreamPlanes.bytes, row(memory, at) {
        const words = read("OscStreamPlanes", memory, at), width = abi.OSC_STREAM_WIDTH;
        const y = plane(memory, "y", words.y, width), u = plane(memory, "u", words.u, width / 2), v = plane(memory, "v", words.v, width / 2);
        return x => yuv(y(x), u(x >> 1), v(x >> 1));
    }},
};
export const isFormat = format => Object.hasOwn(formats, format);

export const stream = {
    width: abi.OSC_STREAM_WIDTH, height: abi.OSC_STREAM_HEIGHT, rows: abi.OSC_STREAM_ROWS,
    blank() { return new Uint16Array(this.width * this.height); },
    put(pixels, memory, first, count, format) {
        const {bytes, row} = formats[format];
        for (let y = 0; y < count; ++y) {
            const pixel = row(memory, rowsAt + y * bytes);
            for (let x = 0; x < this.width; ++x) pixels[(first + y) * this.width + x] = pixel(x);
        }
    },
    rgb(c) {
        const r = c >> 11, g = c >> 5 & 63, b = c & 31;
        return [r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2];
    },
};

export const pictureOf = pixels => pixels instanceof Uint16Array ? stream : canvas;
