/* WAMR's platform functions (platform_api_vmcore.h). One module runs at a time, in the main loop. */
#include "platform_api_vmcore.h"
#include "port.h"

uint8_t openosc_plugin_page[65536] __attribute__((section(".plugin_arena"), aligned(32)));

int bh_platform_init(void) { return 0; }
void bh_platform_destroy(void) {}

/* WAMR allocates from Runtime's pool (Alloc_With_Pool). */
void *os_malloc(unsigned size) { return NULL; }
void *os_realloc(void *ptr, unsigned size) { return NULL; }
void os_free(void *ptr) {}

/* Only a module's linear memory is mapped, and the checked profile gives it exactly one page. */
void *os_mmap(void *hint, size_t size, int prot, int flags, os_file_handle file) {
    if (size != sizeof openosc_plugin_page) return NULL;
    return memset(openosc_plugin_page, 0, sizeof openosc_plugin_page);
}
void os_munmap(void *addr, size_t size) {}
int os_mprotect(void *addr, size_t size, int prot) { return 0; }
void *os_mremap(void *old_addr, size_t old_size, size_t new_size) { return NULL; } /* The page never grows. */

int os_mutex_init(korp_mutex *mutex) { return 0; }
int os_mutex_destroy(korp_mutex *mutex) { return 0; }
int os_mutex_lock(korp_mutex *mutex) { return 0; }
int os_mutex_unlock(korp_mutex *mutex) { return 0; }
korp_tid os_self_thread(void) { return 0; }
uint8 *os_thread_get_stack_boundary(void) { return NULL; } /* Not checked: a wasm call uses no C stack. */

int os_printf(const char *format, ...) { return 0; }
int os_vprintf(const char *format, va_list ap) { return 0; }
void openosc_plugin_log(uint32 level, const char *file, int line, const char *format, ...) {}

/* How WAMR would enter a host function. A module has no imports, so there is none to enter. */
void invokeNative(void (*function)(void), uint32 *arguments, uint32 count) {}
struct wasm_trap_t;
void wasm_trap_delete(struct wasm_trap_t *trap) {} /* Of the C API's host functions: that API is not built. */
