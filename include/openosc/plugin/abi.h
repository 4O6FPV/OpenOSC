#ifndef OPENOSC_PLUGIN_ABI_H
#define OPENOSC_PLUGIN_ABI_H
/*
 * OpenOSC plugin ABI 0.2: the one definition of what the instrument, a plugin and the packager agree on.
 * Included by the firmware (C++17), by a plugin (C11, wasm32) and by host tools, so it is plain C with
 * fixed layouts. The guide for authors is docs/PLUGINS.md.
 *
 * All integers and IEEE 754 binary64 fields are little endian. The 0.2 host also runs 0.1 packages
 * with their original layouts and limits. All extensions use previously unused space in the same page.
 */
#include <stddef.h>
#include <stdint.h>

#define OSC_ABI_MAJOR 0
#define OSC_ABI_MINOR 2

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
    uint8_t reserved[10]; /* 0.2: reserved[0] is the profile's feature bits. All other bytes zero. */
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
    OSC_CONTEXT_REFERENCE = 1u << 4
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
    };
} OscOutput;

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
