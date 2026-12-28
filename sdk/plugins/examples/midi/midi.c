#include "osc_plugin.h"

/* 31,250 baud, 8N1, idle high. The zero crossing is the logic threshold.
 * Publish complete messages as status/data1/data2, with running status expanded. */
static uint32_t start, indexInBlock, bit, byte, highSince, messages, errors;
static uint32_t status, data1, count, first, exclusive;
static double period;
static bool receiving, idleRequired, reset;
static uint32_t total, pending;
struct Realtime { uint32_t first, last, code; };
static struct Realtime queue[3];

/* Preserve the order of packet starts even if a clock byte interrupts a message. */
static void emit(uint32_t from, uint32_t to, uint32_t value, uint32_t flags, const char *label) {
    if (!osc_packet(from, to, value, flags, label) || flags) ++errors;
    else ++messages;
}
static void flush(void) {
    for (unsigned i = 0; i < pending; ++i)
        emit(queue[i].first, queue[i].last, queue[i].code, 0, queue[i].code == 0xf8 ? "Clock" : "Real time");
    pending = 0;
}

static void packet(uint32_t last, uint32_t value, uint32_t flags, const char *label) {
    emit(first, last, value, flags, label);
    flush();
    first = OSC_NO_TRIGGER;
}
static void received(uint32_t last) {
    if (byte >= 0xf8) {
        /* A real-time byte may interrupt a message. Keep the remaining data and running status. */
        if (byte == 0xff) {
            reset = true;
            if (first == OSC_NO_TRIGGER) status = 0;
        }
        if (pending == 3) { ++errors; return; }
        queue[pending++] = (struct Realtime){start, last, byte};
        if (first == OSC_NO_TRIGGER) flush();
        return;
    }
    if (exclusive && byte < 0x80) { ++exclusive; return; }
    if (exclusive) {
        packet(byte == 0xf7 ? last : start - 1, exclusive - 1, byte != 0xf7, "SysEx bytes");
        exclusive = 0;
        if (byte == 0xf7) return;
    }
    if (byte >= 0x80) {
        if (first != OSC_NO_TRIGGER) packet(start - 1, status, 1, "Incomplete");
        first = start;
        reset = false;
        count = 0;
        status = byte;
        if (byte == 0xf0) { exclusive = 1; status = 0; }
        else if (byte >= 0xf4) { packet(last, byte, 0, "System"); status = 0; }
        return;
    }
    if (!status) { first = start; packet(last, byte, 1, "Missing status"); return; }
    if (!count) {
        if (first == OSC_NO_TRIGGER) first = start;
        data1 = byte;
        count = 1;
        if ((status & 0xe0) != 0xc0 && status != 0xf1 && status != 0xf3) return;
    } else ++count;
    const char *label = "MIDI";
    switch (status >> 4) {
    case 8: label = "Note Off"; break;
    case 9: label = byte ? "Note On" : "Note Off"; break;
    case 10: label = "Poly pressure"; break;
    case 11: label = "Control change"; break;
    case 12: label = "Program change"; break;
    case 13: label = "Channel pressure"; break;
    case 14: label = "Pitch bend"; break;
    default: label = "System common"; break;
    }
    packet(last, (status << 16) | (data1 << 8) | (count == 2 ? byte : 0), 0, label);
    count = 0;
    if (status >= 0xf0 || reset) status = 0;
}
/* Process only the centres of bits reached before the next transition. */
static void advance(uint32_t until, uint32_t level) {
    while (receiving) {
        const uint32_t at = start + (uint32_t)((bit + 0.5) * period);
        if (at >= until) return;
        if (!bit && level) { receiving = false; return; }
        if (bit == 9) {
            receiving = false;
            const uint32_t end = start + (uint32_t)(10 * period + 0.5);
            const uint32_t last = (end > total ? total : end) - 1;
            if (level) received(last);
            else {
                if (first == OSC_NO_TRIGGER) first = start;
                packet(last, byte, 1, "Framing error");
                status = count = exclusive = 0;
                idleRequired = true;
            }
            return;
        }
        if (bit) byte |= level << (bit - 1);
        ++bit;
    }
}
OSC_STEP uint32_t step(uint32_t bytes) {
    (void)bytes;
    const OscInput *in = osc_input();
    const OscEvent *e = osc_event();
    if (e->kind != OSC_EVENT_RECORD) return OSC_DONE;
    if (in->flags & OSC_INPUT_FIRST) {
        period = in->sample_rate / 31250;
        if (period < 4) { osc_status("Need at least 125 kS/s"); return OSC_DONE; }
        messages = errors = indexInBlock = status = count = exclusive = highSince = 0;
        first = OSC_NO_TRIGGER;
        total = in->total;
        pending = 0;
        receiving = reset = false;
        idleRequired = true;
    }
    const unsigned end = indexInBlock + 4;
    uint32_t level = indexInBlock ? e->edges[indexInBlock - 1].level : e->initial_level;
    while (indexInBlock < e->edge_count) {
        if (indexInBlock == end) return OSC_AGAIN;
        const OscEdge edge = e->edges[indexInBlock++];
        advance(edge.index, level);
        level = edge.level;
        if (level) highSince = edge.index;
        else if (!receiving && (!idleRequired || edge.index - highSince >= 10 * period)) {
            receiving = true;
            idleRequired = false;
            start = edge.index;
            byte = bit = 0;
        }
    }
    indexInBlock = 0;
    advance(in->offset + in->count, level);
    if (!(in->flags & OSC_INPUT_LAST)) return OSC_MORE;
    if (first != OSC_NO_TRIGGER) packet(total - 1, status, 1, "Incomplete");
    osc_readout("Messages", messages, 0, "-");
    osc_readout("Errors", errors, 0, "-");
    if (receiving || count || exclusive) osc_status("Incomplete message");
    else osc_status("MIDI / 31250 baud");
    return OSC_DONE;
}
