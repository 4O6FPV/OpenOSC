/*
 * WAMR's platform header for OpenOSC (its sources include it by this name) and the engine's configuration:
 * the classic interpreter alone, on one thread, without an operating system or a heap of the system.
 * WAMR reads its own config.h after this file, which leaves everything not named here switched off.
 */
#ifndef OPENOSC_PLUGIN_PLATFORM_INTERNAL_H
#define OPENOSC_PLUGIN_PLATFORM_INTERNAL_H

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WASM_ENABLE_INTERP 1
#define WASM_ENABLE_INSTRUCTION_METERING 1
/* Every access to the module's memory is compared with its size: no guard pages here. */
#define WASM_DISABLE_HW_BOUND_CHECK 1
/* On in config.h: the memory keeps its whole page, and there are no precompiled modules. */
#define WASM_ENABLE_SHRUNK_MEMORY 0
#define WASM_ENABLE_QUICK_AOT_ENTRY 0
#define WASM_ENABLE_AOT_INTRINSICS 0

#define BH_MALLOC wasm_runtime_malloc
#define BH_FREE wasm_runtime_free
/* The log texts stay out of the image: Runtime::error() has what a caller needs. */
#define BH_LOG openosc_plugin_log

typedef int korp_tid, korp_thread, korp_mutex, korp_cond, korp_rwlock, korp_sem;
typedef int os_file_handle, os_raw_file_handle;
typedef void *os_dir_stream;

/* wasm_loader.c keeps one variable for another configuration. */
#pragma GCC diagnostic ignored "-Wunused-variable"

static inline os_file_handle os_get_invalid_handle(void) { return -1; }
static inline int os_getpagesize(void) { return 4096; }

#endif
