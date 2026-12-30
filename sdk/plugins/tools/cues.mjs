// Mirror the device's validated options and clock for deterministic offline replay.
import {abi, items, read, records} from "./abi.mjs";
import {checkText, fail} from "./checks.mjs";

export class Options {
    falling = 128;
    rising = 128;
    rules = [];
    menus = [];
    reset() {
        this.active = this.candidate = this.sequence = undefined;
        this.consecutive = 0;
    }
    accept(memory, host, done) {
        const at = abi.OSC_OPTIONS_OFFSET;
        const {set, falling, rising, menu_count, rule_count} = read("OscOptions", memory, at, ["set", "falling", "rising", "menu_count", "rule_count"]);
        if (!set) return;
        const start = host.current.kind === abi.OSC_EVENT_START;
        if (!done || (!start && host.current.kind !== abi.OSC_EVENT_SETTINGS) ||
            set & ~(abi.OSC_SET_RULES | abi.OSC_SET_EDGES | abi.OSC_SET_MENUS)) fail("Invalid extension options.");
        const fields = records.OscOptions.fields;
        if (set & abi.OSC_SET_MENUS) {
            if (!start || menu_count > abi.OSC_MENUS) fail("Invalid plugin menus.");
            this.menus = [];
            for (let i = 0; i < menu_count; ++i) {
                const base = at + fields.menus.offset + i * fields.menus.size;
                const {parameter, count} = read("OscMenu", memory, base);
                if (parameter >= abi.OSC_BLOCK_PARAMS || this.menus.some(m => m.parameter === parameter) ||
                    count < 2 || count > abi.OSC_CHOICES) fail("Invalid plugin menu.");
                const field = records.OscMenu.fields.labels, width = field.count / abi.OSC_CHOICES;
                const labels = Array.from({length: count}, (_, j) => {
                    const pos = base + field.offset + j * width;
                    checkText(memory, pos, width, "choice");
                    if (!memory[pos]) fail("Empty choice.");
                    return Buffer.from(memory.subarray(pos, memory.indexOf(0, pos))).toString("ascii");
                });
                this.menus.push({parameter, labels});
            }
        }
        if (set & abi.OSC_SET_EDGES) {
            if (!host.has("threshold") || !falling || falling > rising || rising > 255) fail("Invalid edge thresholds.");
            Object.assign(this, {falling, rising});
        }
        if (set & abi.OSC_SET_RULES) {
            if (!host.has("cues") || rule_count > abi.OSC_RULES) fail("Invalid meter rules.");
            this.rules = items("OscOptions", "rules", memory, at, rule_count);
            this.rules.forEach((rule, n) => {
                const {low, high, hysteresis, pitch_hz, source, pulses, confirm, on_ms, off_ms, rgb} = rule;
                const caption = records.OscRule.fields.caption;
                checkText(memory, at + fields.rules.offset + n * fields.rules.size + caption.offset, caption.count, "caption");
                if (!rule.function || rule.function > abi.OSC_DMM_LOOP || !source || source > abi.OSC_SOURCE_CONTINUITY ||
                    !Number.isFinite(low - hysteresis) || !Number.isFinite(high + hysteresis) || low > high || hysteresis < 0 ||
                    rule.caption_ms > 10000 || rule.flags & ~abi.OSC_RULE_BODY || rgb > 0xffffff || on_ms < 40 || on_ms > 500 || off_ms < 40 || off_ms > 500 ||
                    !pulses || pulses > 4 || !confirm || confirm > 8 ||
                    (pitch_hz && (!host.has("sound") || pitch_hz < 100 || pitch_hz > 8000))) fail("Invalid meter rule.");
            });
            this.reset();
        }
    }
    sample(now, state, instrument) {
        const {meter_flags, meter_value, meter_source, meter_sequence} = state;
        if (meter_flags & (abi.OSC_METER_HELD | abi.OSC_METER_RELATIVE) ||
            instrument.status !== abi.OSC_READING_OK || !Number.isFinite(meter_value)) return this.reset();
        if (meter_sequence === this.sequence) return;
        if (meter_sequence !== (this.sequence + 1 >>> 0)) this.reset();
        this.sequence = meter_sequence;
        const matches = (r, margin = 0) => r.function === instrument.function && r.source === meter_source &&
            meter_value >= r.low - margin && meter_value <= r.high + margin;
        if (this.active && matches(this.active, this.active.hysteresis)) return;
        this.active = undefined;
        const candidate = this.rules.find(r => matches(r));
        if (candidate !== this.candidate) this.consecutive = 0;
        this.candidate = candidate;
        if (candidate && ++this.consecutive >= candidate.confirm) {
            this.active = candidate;
            this.candidate = undefined;
            this.began = now;
        }
    }
    cue(now) {
        if (!this.active) return null;
        const {caption, pulses, on_ms, off_ms, rgb} = this.active, period = on_ms + off_ms;
        const elapsed = now - this.began >>> 0;
        const lifetime = this.active.caption_ms;
        return {caption: lifetime && elapsed >= lifetime ? "" : caption, rgb: elapsed < period * pulses && elapsed % period < on_ms ? rgb : 0};
    }
}
