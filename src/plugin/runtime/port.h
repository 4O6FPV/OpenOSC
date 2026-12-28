#pragma once
#include <stdbool.h>
#include <stdint.h>

/* What OpenOSC's side of WAMR (platform.c, interpreter.c) gives Runtime. */
#ifdef __cplusplus
extern "C" {
#endif

/* The memory of the one module, 64 KiB: WAMR gets it, cleared, when it instantiates a module that has one. */
extern uint8_t openosc_plugin_page[65536];

/* The code bytes the next call may read to find where its blocks end (interpreter.c). */
void openosc_plugin_set_search_limit(uint32_t bytes);
bool openosc_plugin_search_limit_exceeded(void);

#ifdef __cplusplus
}
#endif
