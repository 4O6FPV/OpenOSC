// Synthetic Scope records to try a plugin without an instrument. Every record is {samples, rate, voltsPerCode,
// voltsOffset, trigger?, secondsPerDiv?} with the codes of an 8-bit converter, as abi.h describes them.

const Volts = {perCode: 0.02, offset: -2.56}; // 500 mV/div at 25 codes a division, zero in the middle.

function record(count, rate, level, noise, seed = 1) {
    const samples = new Uint8Array(count);
    for (let i = 0; i < count; ++i) {
        seed = Math.imul(seed, 1103515245) + 12345 >>> 0; // The same noise in every run.
        const volts = level(i / rate) + noise * ((seed >>> 8) / 0x800000 - 1);
        samples[i] = Math.max(0, Math.min(255, Math.round((volts - Volts.offset) / Volts.perCode)));
    }
    return {samples, rate, voltsPerCode: Volts.perCode, voltsOffset: Volts.offset};
}

export function sine({samples = 65536, rate = 1e6, frequency = 1000, amplitude = 1, noise = 0} = {}) {
    return {...record(samples, rate, t => amplitude * Math.sin(2 * Math.PI * frequency * t), noise), secondsPerDiv: samples / rate / 10};
}

// The two standards, in microseconds. `before`: equalising pulses at half lines before and after the field sync.
const systems = {
    pal: {lines: 625, line: 64, burst: 4.43361875, setup: 0, first: 23, active: 287, before: 5, broad: 5, blank: 10.5},
    ntsc: {lines: 525, line: 1001 / 15.75, burst: 3.579545, setup: 0.0536, first: 18, active: 240, before: 6, broad: 6, blank: 9.6},
};

// Eight grey steps from white to black over a frame that is darker at its lower half: up, down, left and right differ.
export const bars = (x, y) => (1 - Math.floor(x * 8) / 7) * (y < 0.5 ? 1 : 0.5);

// 75% bars from white to black. Bit order is green, red, blue from most to least significant.
function colourBars(x, _y, angle, sign) {
    const bits = 7 - Math.floor(x * 8);
    const r = bits & 2 ? 0.75 : 0, g = bits & 4 ? 0.75 : 0, b = bits & 1 ? 0.75 : 0;
    const y = 0.299 * r + 0.587 * g + 0.114 * b;
    return y + 0.492 * (b - y) * Math.sin(angle) + sign * 0.877 * (r - y) * Math.cos(angle);
}

export const testCard = options => video({...options, picture: colourBars});

// A composite video signal. `start`: seconds into the frame, 0 is the first field sync. picture(x, y): 0..1.
export function video({system = "pal", samples = 524288, rate = 12.5e6, start = 0.005, interlaced = true, colour = 0, noise = 0,
                       amplitude = 1, offset = 0, hum = 0, line, picture = bars} = {}) {
    const s = systems[system], period = line ?? s.line, half = period / 2;
    const fields = interlaced ? [s.lines, s.lines] : [s.lines - 1, s.lines - 1]; // Half lines a field.
    const frame = fields[0] + fields[1];
    const volts = seconds => {
        const us = (seconds + start) * 1e6, h = Math.floor(us / half) % frame, second = h >= fields[0];
        const n = second ? h - fields[0] : h, length = fields[second ? 1 : 0], t = us % half; // Half line n of this field.
        const angle = 2 * Math.PI * s.burst * us;
        const chroma = Math.sin(angle);
        const sign = system === "pal" && Math.floor(us / period) % 2 ? -1 : 1;
        const drift = offset + hum * Math.sin(2 * Math.PI * 50 * seconds);
        const level = (() => {
            if (n < s.broad) return t < half - 4.7 ? -0.3 : 0;
            if (n < s.broad + s.before || n >= length - s.before) return t < 2.35 ? -0.3 : 0;
            // From here whole lines; they begin at the half lines whose number in the frame is even.
            const later = h % 2 ? t + half : t, number = (h - h % 2 - (second ? fields[0] : 0)) / 2;
            if (later < 4.7) return h % 2 ? 0 : -0.3;
            if (later < s.blank) {
                if (!(colour || picture === colourBars) || later <= 5.6 || later >= 7.8) return 0;
                // The alternating burst phase distinguishes PAL from NTSC with a 4.43 MHz carrier.
                return 0.15 * (system === "pal" ? Math.SQRT1_2 * (sign * Math.cos(angle) - chroma) : -chroma);
            }
            const x = (later - s.blank) / (period - 1.6 - s.blank), y = (number - s.first) / s.active;
            if (x >= 1 || y < 0 || y >= 1) return 0;
            if (picture === colourBars) return s.setup + (0.7 - s.setup) * colourBars(x, y, angle, sign);
            const luma = Math.max(0, Math.min(1, picture(x, y)));
            return s.setup + (0.7 - s.setup) * luma + colour * chroma;
        })();
        return amplitude * level + drift;
    };
    return {...record(samples, rate, volts, noise), secondsPerDiv: samples / rate / 10};
}

// By the names a user gives them.
const system = (make, name) => options => make({...options, system: name});
export const signals = {sine, pal: system(video, "pal"), ntsc: system(video, "ntsc"), "pal-bars": system(testCard, "pal"), "ntsc-bars": system(testCard, "ntsc")};
