#ifndef OPENOSC_PLUGIN_ABI_H
#define OPENOSC_PLUGIN_ABI_H
/*
 * OpenOSC plugin ABI 0.5: the one definition of what the instrument, a plugin and the packager agree on.
 * Included by the firmware (C++17), by a plugin (C11, wasm32) and by host tools, so it is plain C with
 * fixed layouts. The guide for authors is docs/PLUGINS.md.
 *
 * All integers and IEEE 754 binary64 fields are little endian. The 0.5 host also runs 0.1 through 0.4 packages
 * with their original layouts and limits. All extensions use previously unused space in the same page.
 */
#include <stddef.h>
#include <stdint.h>

#define OSC_ABI_MAJOR 0
#define OSC_ABI_MINOR 5

#ifdef __cplusplus
#define OSC_STATIC_ASSERT(condition, message) static_assert(condition, message)
extern "C" {
#else
#define OSC_STATIC_ASSERT(condition, message) _Static_assert(condition, message)
#endif

/* ---- The package: one .OPL file ------------------------------------------------------------------- */

#define OSC_PACKAGE_MAGIC "OPL1"
#define OSC_PACKAGE_HEADER_BYTES 96u
#define OSC_PACKAGE_PARAM_BYTES 40u
#define OSC_PACKAGE_CRC_OFFSET 92u
#define OSC_MAX_PARAMS 4u
#define OSC_BLOCK_PARAMS 12u
#define OSC_MAX_DECIMALS 6u
#define OSC_MAX_WASM_BYTES 16384u
#define OSC_MAX_PACKAGE_BYTES (OSC_PACKAGE_HEADER_BYTES + OSC_BLOCK_PARAMS * OSC_PACKAGE_PARAM_BYTES + OSC_MAX_WASM_BYTES)

/* What a plugin computes on: the kind and the source together. */
enum {
    OSC_KIND_SCALAR = 1, /* osc_eval_v1: one displayed DMM reading in, one number out. */
    OSC_KIND_EXTENSION = 3, /* 0.3: stateful event processing and typed results. */
    OSC_KIND_BLOCK = 2   /* osc_step_v1: a Scope record in blocks, or a generator table. */
};
/* The sources of OSC_KIND_SCALAR. The reading arrives in the base unit given here. */
enum {
    OSC_SOURCE_DC_VOLTAGE = 1,  /* V */
    OSC_SOURCE_AC_VOLTAGE = 2,  /* V */
    OSC_SOURCE_DC_CURRENT = 3,  /* A */
    OSC_SOURCE_AC_CURRENT = 4,  /* A */
    OSC_SOURCE_RESISTANCE = 5,  /* ohm */
    OSC_SOURCE_CAPACITANCE = 6, /* F */
    OSC_SOURCE_FREQUENCY = 7,   /* Hz */
    OSC_SOURCE_TEMPERATURE = 8, /* degrees Celsius */
    OSC_SOURCE_CONTINUITY = 9   /* 0.2: live ohms in continuity mode */
};
/* The sources of OSC_KIND_BLOCK. */
enum {
    OSC_SOURCE_SCOPE_CH1 = 1,
    OSC_SOURCE_SCOPE_CH2 = 2,
    OSC_SOURCE_AWG = 3,
    OSC_SOURCE_FACE = 4 /* 0.2: rasterise ten DMM digits once, before they are needed. */
};

/*
 * Texts are printable ASCII (0x20..0x7E, the id: a-z 0-9 . _ -), at least one character and one NUL, and
 * zero to the end of the field. Exact file size: header + param_count records + wasm_bytes.
 */
typedef struct OscPackageParam {
    char label[16];
    double initial, low, high; /* Finite, low <= initial <= high. */
} OscPackageParam;

typedef struct OscPackageHeader {
    char magic[4];
    uint8_t abi_major, abi_minor;
    uint8_t kind, source;
    uint32_t wasm_bytes; /* 1..OSC_MAX_WASM_BYTES */
    uint32_t revision;   /* The author's own version of the plugin, from 1. */
    char id[32];
    char name[24];
    char unit[8];        /* Of a scalar result. A block plugin names its units in OscReadout: "-" here. */
    uint8_t param_count; /* 0..OSC_MAX_PARAMS, or up to OSC_BLOCK_PARAMS for a block in 0.2. */
    uint8_t decimals;    /* Decimal places of a scalar result, 0..OSC_MAX_DECIMALS. */
    uint8_t reserved[10]; /* 0.2 and 0.4: reserved[0] is the profile's feature bits. 0.3 and 0.5: required and optional port masks, two little-endian u32s. Unused bytes zero. */
    uint32_t crc32;      /* As in zlib, over bytes [0, 92) and then [96, end of file). */
} OscPackageHeader;

/* Requested facilities. The instrument controls when an action is allowed. */
enum {
    OSC_FEATURE_HOLD = 1u << 0,
    OSC_FEATURE_LOG = 1u << 1,
    OSC_FEATURE_SAVE = 1u << 2,
    OSC_FEATURE_TICKS = 1u << 3,
    OSC_FEATURE_VIDEO = 1u << 4,
    OSC_FEATURE_DUAL = 1u << 5,
    OSC_FEATURE_KEY = 1u << 6,
    OSC_FEATURE_REFERENCE = 1u << 7
};

/* Scalar 0.2 only. The result selects a native visual cue instead of a second reading. */
enum {
    OSC_METER_INDICATOR = 1u << 0,
    OSC_INDICATOR_OFF = 0,
    OSC_INDICATOR_YELLOW = 1,
    OSC_INDICATOR_WHITE = 2,
    OSC_INDICATOR_TOP = 3
};

/* ---- The module ----------------------------------------------------------------------------------- */

/*
 * A WebAssembly 1.0 (MVP) module without imports, start function, table growth or host pointers.
 *
 * Scalar: exports only  double osc_eval_v1(double x, double p0, double p1, double p2, double p3).
 *   No memory, table, data or mutable global: a call leaves nothing behind.
 * Block: exports only   uint32_t osc_step_v1(uint32_t input_bytes)  and "memory", exactly one page of
 *   64 KiB that cannot grow. The host writes OscInput at OSC_INPUT_OFFSET and reads OscOutput at
 *   OSC_OUTPUT_OFFSET. Everything the module owns (data, zeroed data, its stack) lies at
 *   OSC_GUEST_OFFSET or above. Address 0 holds nothing: it stays the C null pointer.
 * Neither has custom sections: the packager removes them. The limits below hold for both.
 */
#define OSC_EVAL_EXPORT "osc_eval_v1"
#define OSC_STEP_EXPORT "osc_step_v1"
#define OSC_MEMORY_EXPORT "memory"

#define OSC_MEMORY_BYTES 65536u
#define OSC_INPUT_OFFSET 16u
#define OSC_CONTEXT_OFFSET 1024u
#define OSC_REQUEST_OFFSET 3072u
#define OSC_OUTPUT_OFFSET 4096u
#define OSC_GUEST_OFFSET 8192u

#define OSC_MODULE_TYPES 64u           /* Function signatures, */
#define OSC_MODULE_FUNCTIONS 256u      /* functions, */
#define OSC_MODULE_GLOBALS 64u         /* global variables of WebAssembly, */
#define OSC_MODULE_TABLE_ELEMENTS 256u /* and functions called through a pointer in one module. */
#define OSC_FUNCTION_PARAMETERS 16u    /* Parameters */
#define OSC_FUNCTION_LOCALS 128u       /* and further locals of one function. */

/* WebAssembly instructions one call may take. The host stops a call that needs more and unloads the module. */
#define OSC_EVAL_INSTRUCTIONS 2048u
#define OSC_STEP_INSTRUCTIONS 4096u
#define OSC_SCOPE_MAX_STEPS 32768u

/* What osc_step_v1 returns. Any other value stops the plugin and is shown as its error code. */
enum {
    OSC_DONE = 0, /* The job is finished: the host publishes what the steps wrote. */
    OSC_MORE = 1, /* Use the next block. Invalid on OSC_INPUT_LAST. */
    OSC_AGAIN = 2, /* Scope 0.2: continue on this block, even the last one. */
    OSC_SEEK = 3   /* Scope 0.2: continue from OscRequest.next_offset. */
};

/* ---- The block profile's input --------------------------------------------------------------------- */

#define OSC_BLOCK_SAMPLES 512u
#define OSC_NO_TRIGGER 0xFFFFFFFFu
#define OSC_AWG_MAX_POINTS 1024u
#define OSC_AWG_MAX_CODE 4095u
#define OSC_AWG_MAX_STEPS 256u /* Steps an AWG job may take: the last one carries OSC_INPUT_LAST. */

enum {
    OSC_INPUT_FIRST = 1u << 0,  /* A new job starts: forget the one before, finished or not. */
    OSC_INPUT_LAST = 1u << 1,    /* The block reaches the end of the record or the AWG step limit. */
    OSC_INPUT_AMPERES = 1u << 2, /* A current probe is set for the channel: "volts" below are amperes. */
    OSC_INPUT_TICK = 1u << 3,    /* A single idle call without samples. Return OSC_DONE. */
    OSC_INPUT_FACE = 1u << 4     /* Digit atlas. As AWG, but no point limits. Return A8 rows. */
};

/*
 * One step of a job. The scalar fields are the same in every step of a job except flags, step, count and
 * offset. A Scope job walks one record from its first sample to its last: every block holds
 * OSC_BLOCK_SAMPLES samples, the last one what is left. input_bytes is offsetof(OscInput, samples) + count.
 *
 * An AWG job has no samples (count, offset, total, channel, sample_rate, seconds_per_div and the volts are
 * zero, trigger is OSC_NO_TRIGGER). Its steps only spread a long calculation.
 *
 * The module's memory lives as long as the module is enabled, through every job. The host starts a new job
 * for a new record or a changed parameter; it may drop a job at any step.
 */
typedef struct OscInput {
    uint32_t flags;    /* OSC_INPUT_* */
    uint32_t sequence; /* The record the samples belong to. The same number again: the same record. */
    uint32_t step;     /* 0 in the first call of a job, then one more in each. */
    uint32_t count;    /* Samples in this block. */
    uint32_t offset;   /* Record index of samples[0]. */
    uint32_t total;    /* Samples in the record. */
    uint32_t channel;  /* 1 or 2. */
    uint32_t trigger;  /* Record index of the trigger, or OSC_NO_TRIGGER. */
    uint32_t awg_min_points, awg_max_points; /* The table lengths this instrument plays. Zero in a Scope job. */
    double sample_rate;     /* Samples per second. */
    double seconds_per_div; /* The horizontal scale of the record; 0: unknown. */
    /*
     * volts = volts_offset + code * volts_per_code, at the probe tip. volts_per_code > 0, so a higher code
     * is always a higher voltage. Both are 0 on an uncalibrated channel: only the codes are known then.
     */
    double volts_per_code, volts_offset;
    double params[OSC_MAX_PARAMS]; /* The settings, in the order of the package. Unused ones are 0. */
    uint8_t samples[OSC_BLOCK_SAMPLES]; /* Codes 0..255; 0 and 255 are the converter's limits. */
} OscInput;

/* ---- The block profile's output -------------------------------------------------------------------- */

#define OSC_CANVAS_WIDTH 160u
#define OSC_CANVAS_HEIGHT 120u
#define OSC_OUTPUT_ROWS 16u
#define OSC_READOUTS 2u

/* Block 0.2. The host refreshes these fields on each step. Treat them as read-only. */
enum {
    OSC_CONTEXT_HELD = 1u << 0,
    OSC_CONTEXT_ARMED = 1u << 1,
    OSC_CONTEXT_KEY = 1u << 2,
    OSC_CONTEXT_OTHER = 1u << 3,
    OSC_CONTEXT_REFERENCE = 1u << 4,
    OSC_CONTEXT_OTHER_AMPERES = 1u << 5 /* 0.3: the second channel is current. */
};

typedef struct OscContext {
    uint32_t now_ms, record_ms; /* Wrapping millisecond counters. Use unsigned subtraction for intervals. */
    uint32_t flags, dropped;    /* OSC_CONTEXT_* and the number of abandoned jobs. */
    double params[OSC_BLOCK_PARAMS]; /* Includes the first four in OscInput for compatibility. */
    double other_per_code, other_offset;
    uint8_t other[OSC_BLOCK_SAMPLES]; /* Synchronous input from the other channel when OTHER is set. */
    uint8_t ref_low[OSC_CANVAS_WIDTH], ref_high[OSC_CANVAS_WIDTH]; /* Reference envelope in ADC codes. */
} OscContext;

/* The host clears this area before every step. An action is a request on OSC_DONE only. */
enum {
    OSC_ACTION_HOLD = 1u << 0,
    OSC_ACTION_LOG = 1u << 1,
    OSC_ACTION_RAW = 1u << 2,
    OSC_ACTION_CSV = 1u << 3,
    OSC_ACTION_PNG = 1u << 4
};

typedef struct OscRequest {
    uint32_t next_offset; /* First sample for OSC_SEEK, strictly less than total. */
    uint32_t actions;     /* Scope: OSC_ACTION_* bits. Select at most one file format. */
    uint32_t awg_rate;    /* AWG: suggested samples per second. Zero keeps the current rate. */
} OscRequest;

/* ABI 0.4: foreground Scope blocks. These regions and extension events are mutually exclusive. */
#define OSC_STREAM_WIDTH 300u
#define OSC_STREAM_HEIGHT 160u
#define OSC_STREAM_ROWS 4u
#define OSC_STREAM_OFFSET 2048u
#define OSC_STREAM_RESULT_OFFSET 3104u
#define OSC_STREAM_TAPS 16u
enum { OSC_STREAM_RGB565 = 0, OSC_STREAM_YUYV = 1, OSC_STREAM_GRAY8 = 2, OSC_STREAM_PLANAR = 3 };
/* One byte per sample of Y, U and V (300, 150, 150). Each plane is a byte offset in the
 * page after this step's filter, or OSC_STREAM_CONSTANT + a byte for a uniform plane. */
#define OSC_STREAM_CONSTANT 65536u
typedef struct OscStreamPlanes {
    uint32_t y, u, v;
} OscStreamPlanes;
OSC_STATIC_ASSERT(sizeof(OscStreamPlanes) == 12, "stream planes");

/* A row format and an optional native operation on bytes of the module's page. Cleared before each call.
 * Output i uses bytes starting at source + floor(i * stride / 65536). With taps, accumulate the signed
 * products in Q8, add bias, round to nearest (ties up) and saturate to a byte. Without taps, just sample.
 * The entire source span must be in the page and disjoint from OscStreamResult. */
typedef struct OscStream {
    uint32_t format, count; /* count 1..512 for the next call, 0 for none (required with OSC_DONE). */
    uint32_t source, stride, taps;
    int32_t bias; /* -65536..65536, Q8. */
    int16_t weights[OSC_STREAM_TAPS];
    uint32_t threshold; /* 0..255 */
} OscStream;

typedef struct OscStreamResult {
    uint32_t minimum, maximum, sum;
    uint32_t crossing; /* First i > 0 where samples[i-1] < threshold <= samples[i], or 0. */
    uint8_t samples[OSC_BLOCK_SAMPLES];
} OscStreamResult;

OSC_STATIC_ASSERT(sizeof(OscStream) == 60 && OSC_STREAM_OFFSET + sizeof(OscStream) <= OSC_REQUEST_OFFSET, "stream layout");
OSC_STATIC_ASSERT(sizeof(OscStreamResult) == 528 && OSC_STREAM_RESULT_OFFSET + sizeof(OscStreamResult) <= OSC_OUTPUT_OFFSET, "stream result");
OSC_STATIC_ASSERT(OSC_CONTEXT_OFFSET + sizeof(OscContext) <= OSC_STREAM_OFFSET &&
                  OSC_REQUEST_OFFSET + sizeof(OscRequest) <= OSC_STREAM_RESULT_OFFSET, "stream inputs");

/* RGB332: red in bits 7..5, green in bits 4..2, blue in bits 1..0. */
#define OSC_RGB332(r, g, b) ((uint8_t)(((r) & 0xE0u) | (((g) & 0xE0u) >> 3) | (((b) & 0xC0u) >> 6)))

/*
 * One number under the picture. label and unit follow the rules of the package texts, but may be empty.
 * An empty label hides the readout. value must be finite; NaN shows as "--".
 */
typedef struct OscReadout {
    double value;
    char label[12];
    char unit[8];
    uint32_t decimals; /* 0..OSC_MAX_DECIMALS */
} OscReadout;

/*
 * The host clears everything before `rows` before every call and reads it after the call, whatever osc_step_v1
 * returned (OSC_MORE or OSC_DONE). A field left alone therefore means "nothing new". `rows` and `codes` are never
 * cleared: they keep what the module wrote, from step to step.
 *
 * Scope: up to OSC_OUTPUT_ROWS rows of the picture a step, first_row + row_count <= OSC_CANVAS_HEIGHT, in any
 * order, each row as often as needed. The host starts a job with a black picture and shows it when the job
 * is done. Readouts and the status keep the last value a step of the job gave them.
 * AWG: awg_count codes with OSC_DONE, awg_min_points..awg_max_points of 0..OSC_AWG_MAX_CODE. The steps before may
 * fill `codes` part by part. The host keeps the table and never starts the output with it by itself.
 * A job that cannot give a picture or a table still returns OSC_DONE: with a status that says what is missing.
 */
typedef struct OscOutput {
    uint32_t first_row, row_count; /* Scope: row_count 0 for no rows in this step. */
    uint32_t awg_count;            /* AWG, with OSC_DONE; 0 for no table. */
    uint32_t readout_count;        /* 0..OSC_READOUTS; 0 leaves the readouts of the steps before. */
    OscReadout readouts[OSC_READOUTS];
    char status[48]; /* A short line in English, printable ASCII with a NUL; empty: no change. */
    union {
        uint8_t rows[OSC_OUTPUT_ROWS][OSC_CANVAS_WIDTH]; /* rows[0] is row first_row. */
        uint16_t codes[OSC_AWG_MAX_POINTS];
        uint16_t stream[OSC_STREAM_ROWS][OSC_STREAM_WIDTH]; /* 0.4: RGB565 or Y0 U Y1 V. */
        OscStreamPlanes planes[OSC_STREAM_ROWS];
        uint8_t gray[OSC_STREAM_ROWS][OSC_STREAM_WIDTH]; /* 0.4: tightly packed GRAY8. */
    };
} OscOutput;

/* ---- 0.3 and 0.5 extensions: osc_step_v1 with a page, including the 0.2 input/context/readouts ---- */
enum {
    OSC_PORT_HOLD = 1u << 0,
    OSC_PORT_LOG = 1u << 1,
    OSC_PORT_SAVE = 1u << 2,
    OSC_PORT_TIMER = 1u << 3,
    OSC_PORT_RECORD = 1u << 4,
    OSC_PORT_DUAL = 1u << 5,
    OSC_PORT_KEY = 1u << 6,
    OSC_PORT_REFERENCE = 1u << 7,
    OSC_PORT_METER = 1u << 8,
    OSC_PORT_LIVE = 1u << 9,
    OSC_PORT_TRACE = 1u << 10,
    OSC_PORT_MARKER = 1u << 11,
    OSC_PORT_DECODER = 1u << 12,
    OSC_PORT_EDGES = 1u << 13,
    OSC_PORT_FFT = 1u << 14,
    OSC_PORT_CURSORS = 1u << 15,
    OSC_PORT_PANEL = 1u << 16,
    OSC_PORT_STORE = 1u << 17,
    OSC_PORT_COMMAND = 1u << 18,
    OSC_PORT_CAPTURE = 1u << 19,
    OSC_PORT_SINGLE = 1u << 20,
    OSC_PORT_GENERATOR = 1u << 21,
    OSC_PORT_RANGE = 1u << 22,
    OSC_PORT_STATS = 1u << 23,
    OSC_PORT_INSTRUMENT = 1u << 24,
    OSC_PORT_CUES = 1u << 25,
    OSC_PORT_SOUND = 1u << 26,
    OSC_PORT_THRESHOLD = 1u << 27,
    OSC_PORT_RECORDER = 1u << 28,
};
#define OSC_LEGACY_PORTS 0xffffffu
#define OSC_KNOWN_PORTS 0x1fffffffu
#define OSC_EVENT_OFFSET 2048u
#define OSC_STORE_OFFSET 3088u
#define OSC_REPLY_OFFSET 6784u
#define OSC_STORE_BYTES 256u
#define OSC_MAX_EDGES 64u
#define OSC_FFT_BANDS 64u
#define OSC_TRACE_POINTS 640u
#define OSC_MARKERS 16u
#define OSC_PACKETS 192u
#define OSC_WIDGETS 24u
#define OSC_STEP_POINTS 48u
#define OSC_STEP_PACKETS 6u
#define OSC_STEP_WIDGETS 12u
#define OSC_STEP_MARKERS 4u
enum {
    OSC_EVENT_START = 1, OSC_EVENT_RECORD = 2, OSC_EVENT_METER = 3, OSC_EVENT_KEY = 4,
    OSC_EVENT_TIMER = 5, OSC_EVENT_SETTINGS = 6, OSC_EVENT_COMMAND = 7, OSC_EVENT_RESULT = 8,
    OSC_EVENT_FFT = 9, OSC_EVENT_INSTRUMENT = 10
};
enum {
    OSC_METER_VALID = 1, OSC_METER_HELD = 2, OSC_METER_AUTO = 4, OSC_METER_RELATIVE = 8,
    OSC_METER_GAP = 16, OSC_METER_AC = 32
};
enum {
    OSC_CONTROL_TIMEBASE = 1, OSC_CONTROL_RANGE = 2, OSC_CONTROL_TRIGGER = 3, OSC_CONTROL_SINGLE = 4,
    OSC_CONTROL_FREQUENCY = 5, OSC_CONTROL_RESTORE = 6, OSC_CONTROL_AUTO = 7
};
enum {
    OSC_RESULT_OK = 1, OSC_RESULT_BUSY = 2, OSC_RESULT_DENIED = 3, OSC_RESULT_INVALID = 4,
    OSC_RESULT_UNSUPPORTED = 5, OSC_RESULT_STALE = 6
};
enum {
    OSC_WIDGET_TEXT = 1, OSC_WIDGET_LINE = 2, OSC_WIDGET_BOX = 3
};

typedef struct OscEdge {
    uint32_t index, level;
} OscEdge;

typedef struct OscEvent {
    uint32_t kind, ports, key, result;
    uint32_t cursor_a, cursor_b; /* Record indices or OSC_NO_TRIGGER. */
    uint32_t meter_flags, meter_sequence, meter_ms, meter_source;
    double meter_value, meter_secondary; /* Base units. Invalid values are NaN. */
    char command[64]; /* A PLUG:EXEC message, copied verbatim. */
    uint32_t edge_count, initial_level;
    OscEdge edges[OSC_MAX_EDGES]; /* Rising (1) or falling (0). Default threshold: 128. */
    double minimum, maximum, mean, rms; /* Block statistics in unsigned code units. */
    double fft_hz; /* Frequency span of one band. */
    float bands[OSC_FFT_BANDS]; /* Peak amplitudes of consecutive FFT bands. */
    uint32_t store_size, operation; /* Bytes at OSC_STORE_OFFSET. Operation completed for RESULT. */
    /* STATS + DUAL: calibrated moments over this block inside both cursors (inclusive), or the whole
     * block without a cursor pair. Zero count if the channels cannot be calibrated or no samples intersect. */
    uint32_t pair_count, peak_index;
    double sum_xx, sum_xy, sum_yy, peak_xy;
} OscEvent;

/* UART.OPR is a sequence of 1..4 checksummed records without executable code. */
#define OSC_UART_PRESETS 4u
typedef struct OscUartPreset {
    char magic[4], name[16];
    uint32_t baud;
    uint8_t bits, parity, stop_half_bits, msb_first, inverted, ascii, channel, reserved;
    uint32_t crc;
} OscUartPreset;
OSC_STATIC_ASSERT(sizeof(OscUartPreset) == 36, "UART preset layout");

/* ABI 0.5 extends event plugins only. Both regions were unused by 0.3. */
#define OSC_INSTRUMENT_OFFSET 3032u
#define OSC_OPTIONS_OFFSET 3344u
#define OSC_RULES 6u
enum {
    OSC_DMM_UNKNOWN = 0, OSC_DMM_DC_V = 1, OSC_DMM_AC_V = 2, OSC_DMM_OHM = 3,
    OSC_DMM_CONTINUITY = 4, OSC_DMM_DIODE = 5, OSC_DMM_CAPACITANCE = 6,
    OSC_DMM_DC_A = 7, OSC_DMM_AC_A = 8, OSC_DMM_DC_MV = 9, OSC_DMM_AC_MV = 10,
    OSC_DMM_DC_MA = 11, OSC_DMM_AC_MA = 12, OSC_DMM_TEMPERATURE = 13, OSC_DMM_LOOP = 14
};
enum {
    OSC_READING_OFF = 0, OSC_READING_OK = 1, OSC_READING_OVERLOAD = 2,
    OSC_READING_TRANSITION = 3, OSC_READING_STALE = 4, OSC_READING_MISSING = 5, OSC_READING_INVALID = 6
};
enum {
    OSC_MODE_SCOPE = 1, OSC_MODE_METER = 2, OSC_MODE_GENERATOR = 3,
    OSC_GEN_ENABLED = 1, OSC_GEN_CONFIRMED = 2
};
typedef struct OscInstrument {
    double raw_value, full_scale, frequency_hz; /* Raw SI when paired, range in converted SI, requested GEN Hz. */
    uint32_t raw_source, mode, generator_flags;
    uint8_t function, range, status, secondary_source; /* One-based range, zero if unknown. */
} OscInstrument;

/* Rules operate on absolute live readings in base units. The first matching interval wins.
 * A rule cannot apply to another quantity after a clamp or thermocouple conversion. */
enum { OSC_RULE_BODY = 1 };
typedef struct OscRule {
    double low, high, hysteresis; /* Inclusive interval, extra margin to leave it. */
    uint32_t function, source, rgb;
    uint16_t on_ms, off_ms, pitch_hz; /* Zero pitch: silent. */
    uint8_t pulses, confirm;
    char caption[16];
    uint16_t caption_ms, flags; /* Zero: until the contact ends, top band. */
} OscRule;

#define OSC_MENUS 4u
#define OSC_CHOICES 6u
typedef struct OscMenu {
    uint32_t parameter, count;
    char labels[OSC_CHOICES][12];
} OscMenu;

enum { OSC_SET_RULES = 1, OSC_SET_EDGES = 2, OSC_SET_MENUS = 4 };
typedef struct OscOptions {
    uint32_t set, rule_count, falling, rising; /* Falling below, rising at or above the ADC code. */
    OscRule rules[OSC_RULES];
    uint32_t menu_count;
    OscMenu menus[OSC_MENUS];
} OscOptions;

OSC_STATIC_ASSERT(OSC_EVENT_OFFSET + sizeof(OscEvent) <= OSC_INSTRUMENT_OFFSET &&
                  OSC_INSTRUMENT_OFFSET + sizeof(OscInstrument) <= OSC_REQUEST_OFFSET, "instrument layout");
OSC_STATIC_ASSERT(OSC_STORE_OFFSET + OSC_STORE_BYTES <= OSC_OPTIONS_OFFSET &&
                  OSC_OPTIONS_OFFSET + sizeof(OscOptions) <= OSC_OUTPUT_OFFSET, "options layout");

typedef struct OscControl {
    uint32_t op, channel;
    double value;
} OscControl;
typedef struct OscPoint {
    uint32_t index;
    float value;
} OscPoint;
typedef struct OscMarker {
    uint32_t index;
    char text[20];
} OscMarker;
typedef struct OscPacket {
    uint32_t first, last, value, flags;
    char text[32];
} OscPacket;
typedef struct OscWidget {
    uint32_t kind;
    int16_t x, y, x2, y2;
    uint32_t rgb;
    char text[24];
} OscWidget;

typedef struct OscReply {
    OscControl control; /* One operation, on OSC_DONE only. */
    uint32_t point_count, marker_count, packet_count, widget_count;
    uint32_t store_size; /* Nonzero replaces the private data when the user saves settings. */
    uint32_t clear_panel;
    OscPoint points[OSC_STEP_POINTS];
    OscMarker markers[OSC_STEP_MARKERS];
    OscPacket packets[OSC_STEP_PACKETS];
    OscWidget widgets[OSC_STEP_WIDGETS];
} OscReply;

OSC_STATIC_ASSERT(sizeof(OscEvent) == 984 && OSC_EVENT_OFFSET + sizeof(OscEvent) <= OSC_REQUEST_OFFSET, "event layout");
OSC_STATIC_ASSERT(sizeof(OscReply) == 1288 && OSC_REPLY_OFFSET + sizeof(OscReply) <= OSC_GUEST_OFFSET, "reply layout");
OSC_STATIC_ASSERT(OSC_CONTEXT_OFFSET + sizeof(OscContext) <= OSC_EVENT_OFFSET, "context precedes event");
OSC_STATIC_ASSERT(OSC_OUTPUT_OFFSET + sizeof(OscOutput) <= OSC_REPLY_OFFSET, "output precedes reply");
OSC_STATIC_ASSERT(OSC_REQUEST_OFFSET + sizeof(OscRequest) <= OSC_STORE_OFFSET && OSC_STORE_OFFSET + OSC_STORE_BYTES <= OSC_OUTPUT_OFFSET, "store layout");

/* ---- The layouts, the same for every compiler ------------------------------------------------------ */

OSC_STATIC_ASSERT(sizeof(double) == 8, "binary64 expected");
OSC_STATIC_ASSERT(sizeof(OscPackageParam) == OSC_PACKAGE_PARAM_BYTES, "package parameter layout");
OSC_STATIC_ASSERT(offsetof(OscPackageParam, initial) == 16, "package parameter layout");
OSC_STATIC_ASSERT(sizeof(OscPackageHeader) == OSC_PACKAGE_HEADER_BYTES, "package header layout");
OSC_STATIC_ASSERT(offsetof(OscPackageHeader, wasm_bytes) == 8, "package header layout");
OSC_STATIC_ASSERT(offsetof(OscPackageHeader, id) == 16, "package header layout");
OSC_STATIC_ASSERT(offsetof(OscPackageHeader, name) == 48, "package header layout");
OSC_STATIC_ASSERT(offsetof(OscPackageHeader, unit) == 72, "package header layout");
OSC_STATIC_ASSERT(offsetof(OscPackageHeader, param_count) == 80, "package header layout");
OSC_STATIC_ASSERT(offsetof(OscPackageHeader, crc32) == OSC_PACKAGE_CRC_OFFSET, "package header layout");

OSC_STATIC_ASSERT(offsetof(OscInput, sample_rate) == 40, "input layout");
OSC_STATIC_ASSERT(offsetof(OscInput, volts_per_code) == 56, "input layout");
OSC_STATIC_ASSERT(offsetof(OscInput, params) == 72, "input layout");
OSC_STATIC_ASSERT(offsetof(OscInput, samples) == 104, "input layout");
OSC_STATIC_ASSERT(sizeof(OscInput) == 616, "input layout");
OSC_STATIC_ASSERT(OSC_INPUT_OFFSET % 8 == 0 && OSC_INPUT_OFFSET + sizeof(OscInput) <= OSC_CONTEXT_OFFSET, "input fits its page");
OSC_STATIC_ASSERT(sizeof(OscContext) == 960 && offsetof(OscContext, other) == 128, "context layout");
OSC_STATIC_ASSERT(OSC_CONTEXT_OFFSET % 8 == 0 && OSC_CONTEXT_OFFSET + sizeof(OscContext) <= OSC_REQUEST_OFFSET, "context fits its page");
OSC_STATIC_ASSERT(sizeof(OscRequest) == 12 && OSC_REQUEST_OFFSET + sizeof(OscRequest) <= OSC_OUTPUT_OFFSET, "request layout");

OSC_STATIC_ASSERT(sizeof(OscReadout) == 32, "readout layout");
OSC_STATIC_ASSERT(offsetof(OscOutput, readouts) == 16, "output layout");
OSC_STATIC_ASSERT(offsetof(OscOutput, status) == 80, "output layout");
OSC_STATIC_ASSERT(offsetof(OscOutput, rows) == 128, "output layout");
OSC_STATIC_ASSERT(offsetof(OscOutput, codes) == 128, "output layout");
OSC_STATIC_ASSERT(sizeof(OscOutput) == 2688, "output layout");
OSC_STATIC_ASSERT(OSC_OUTPUT_OFFSET + sizeof(OscOutput) <= OSC_GUEST_OFFSET, "output fits its page");

#ifdef __cplusplus
}
#endif
#endif
