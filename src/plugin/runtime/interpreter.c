/*
 * WAMR's classic interpreter, with a limit on the one thing its instruction count does not see: a branch out
 * of a block, or an `if`, reads the code up to the block's end when that address is not in its cache. A module
 * made for it could read 16 KiB in every instruction.
 */
#include "wasm_loader.h"
#include "port.h"

static uint32 search_left;

void openosc_plugin_set_search_limit(uint32_t bytes) { search_left = bytes; }
bool openosc_plugin_search_limit_exceeded(void) { return !search_left; }

static bool find_block_addr(WASMExecEnv *exec_env, BlockAddr *cache, const uint8 *start, const uint8 *code_end,
                            uint8 label_type, uint8 **else_addr, uint8 **end_addr) {
    if (!search_left || !wasm_loader_find_block_addr(exec_env, cache, start, code_end, label_type, else_addr, end_addr))
        return false;
    uint32 bytes = (uint32)(*end_addr - start);
    search_left = bytes < search_left ? search_left - bytes : 0;
    return true;
}

#define wasm_loader_find_block_addr find_block_addr
#include "wasm_interp_classic.c"
