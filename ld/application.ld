ENTRY(Reset_Handler)
/* One script for both MCUs: scripts/build.py passes --defsym=__openosc_gd32h737=1 for the GD32H737.
   GD32H737 with its factory option bytes (ITCM_SZ_SHRRAM 0111, DTCM_SZ_SHRRAM 1000): ITCM 64 KiB, DTCM
   128 KiB and 832 KiB of AXI SRAM from 0x24000000 (512 KiB AXI SRAM, then the 320 KiB of the shared RAM
   left to AXI from 0x24080000); SRAM0 and SRAM1 (16 KiB each) at 0x30000000, where the STM32H7B0 has AHB
   SRAM1-2; no SRAM4. Region AHB holds Roll and, on STM32, record bank 0. Region SRAM4 (generator tables and settings
   workspace: CPU and DMA, no TCM) is the last 32 KiB of AXI SRAM on the GD32H737. */
MEMORY {
    FLASH (rx) : ORIGIN = 0x08040400, LENGTH = __openosc_flash_end - 0x08040400
    RAM (rw) : ORIGIN = 0x20000000, LENGTH = 0x1FF00
    AXI (rw) : ORIGIN = 0x24000000, LENGTH = DEFINED(__openosc_gd32h737) ? 800K : 1M
    AHB (rw) : ORIGIN = 0x30000000, LENGTH = DEFINED(__openosc_gd32h737) ? 32K : 128K
    SRAM4 (rw) : ORIGIN = DEFINED(__openosc_gd32h737) ? 0x240C8000 : 0x38000000, LENGTH = 32K
    /* ITCM (64 KiB at 0; the CPU, the debugger and MDMA reach it, DMA1/2 and DMA2D do not): the
       decoder workspace and, in firmware_trace builds, the USB trace ring (sections below). The
       first 1 KiB stays unused, so no object has the null address. */
    ITCM (rw) : ORIGIN = 0x00000400, LENGTH = 63K
}
_estack = ORIGIN(RAM) + LENGTH(RAM);
SECTIONS {
    .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
    .bootstrap : { KEEP(*(.bootstrap*)) . = ALIGN(4); } > FLASH
    .text : {
        _stext = .;
        *(.text*) *(.rodata*)
        . = ALIGN(4); KEEP(*(.init)) KEEP(*(.fini))
        __preinit_array_start = .; KEEP(*(.preinit_array*)) __preinit_array_end = .;
        __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .;
        __fini_array_start = .; KEEP(*(.fini_array*)) __fini_array_end = .;
        . = ALIGN(4); _etext = .;
    } > FLASH
    _sitext = _stext;
    .ARM.extab : { *(.ARM.extab*) } > FLASH
    .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; } > FLASH
    /* The runtime vector table (VTOR) first, at DTCM's 1 KiB-aligned start: inside .bss its alignment
       left holes. NOLOAD, not zeroed: Reset_Handler writes all of it. */
    .runtime_vectors (NOLOAD) : { KEEP(*(.runtime_vectors)) } > RAM
    .data : { . = ALIGN(4); _sdata = .; *(.data*) *(.dtcm_const) . = ALIGN(4); _edata = .; } > RAM AT> FLASH
    _sidata = LOADADDR(.data);
    .bss (NOLOAD) : { . = ALIGN(8); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(8); _ebss = .; } > RAM
    .framebuffer (NOLOAD) : { . = ALIGN(64); KEEP(*(.framebuffer)) . = ALIGN(64); } > AXI
    .dma (NOLOAD) : { . = ALIGN(32); *(.dma .dma.*) . = ALIGN(32); } > AXI
    .dma_data : {
        . = ALIGN(32); _sdma_data = .; KEEP(*(.dma_data))
        . = ALIGN(32); _edma_data = .;
    } > AXI AT> FLASH
    _sidma_data = LOADADDR(.dma_data);
    .scope_plot (NOLOAD) : { . = ALIGN(32); KEEP(*(.scope_plot)) . = ALIGN(32); } > AXI
    .lvgl_heap (NOLOAD) : { . = ALIGN(32); KEEP(*(.lvgl_heap)) . = ALIGN(32); } > AXI
    /* GD32 main loop code occupies the last 20 KiB below the CPU data window. */
    .gd32_text_main (LENGTH(AHB) == 32K ? 0x2405b000 : .) : ALIGN(8) {
        _sgd32_text_main = .; *(.gd32_text.main) . = ALIGN(8); _egd32_text_main = .;
    } > AXI AT> FLASH
    _sigd32_text_main = LOADADDR(.gd32_text_main);
    /* GD32 dedicated AXI SRAM (TARG6): the MPU caches only this CPU workspace.
       Framebuffers, the LVGL draw heap and DMA buffers precede it. */
    .gd32_cpu_axi (LENGTH(AHB) == 32K ? 0x24060000 : .) (NOLOAD) : {
        _sgd32_cpu_axi = .; KEEP(*(.gd32_cpu_axi.*)) . = ALIGN(32); _egd32_cpu_axi = .;
    } > AXI
    .gd32_text_service (LENGTH(AHB) == 32K ? 0x2407b000 : .) : ALIGN(8) {
        _sgd32_text_service = .; *(.gd32_text.service) . = ALIGN(8); _egd32_text_service = .;
    } > AXI AT> FLASH
    _sigd32_text_service = LOADADDR(.gd32_text_service);
    /* GD32: four 64 KiB banks at the start of shared AXI SRAM (TARG7).
       STM32: three 128 KiB AXI banks after the scope and LVGL heap. */
    .capture_arena (LENGTH(AHB) == 32K ? 0x24080000 : ALIGN(32)) (NOLOAD) : { KEEP(*(.capture_arena)) } > AXI
    .capture_trial (NOLOAD) : { KEEP(*(.capture_trial)) } > AXI
    /* MDMA linked-list nodes of a split record (HistoryCopy): the MDMA cannot fetch them from DTCM. */
    .capture_nodes (NOLOAD) : { . = ALIGN(8); KEEP(*(.capture_nodes)) } > AXI
    .screenshot_writer (NOLOAD) : { *(.screenshot_writer) . = ALIGN(8); } > AXI
    /* The font pack's cached glyph bitmaps (src/ui/external_fonts); none in a build without a pack. */
    .font_cache (NOLOAD) : ALIGN(4) { *(.font_cache) } > AXI
    /* The plugin session persists here. On GD32 the interpreter and picture borrow the back buffer,
       on STM32 they also live here. Each owner initializes its own storage. */
    .plugin_arena (NOLOAD) : ALIGN(32) { *(.plugin_arena .plugin_arena.*) } > AXI
    .gd32_column_means (NOLOAD) : ALIGN(4) { *(.gd32_column_means) } > AXI
    .acquisition (NOLOAD) : { . = ALIGN(32); KEEP(*(.acquisition)) } > AHB
    .generator (NOLOAD) : { . = ALIGN(32); KEEP(*(.generator)) } > SRAM4
    .settings_workspace (NOLOAD) : { . = ALIGN(32); KEEP(*(.settings_workspace)) . = ALIGN(32); } > SRAM4
    . = ALIGN(8); _end = .; PROVIDE(end = .);
    /* ITCM (CPU and MDMA only, no DMA1/2 or DMA2D): the protocol decoder's workspace (its job, lease and
       two result sets) and, in OPENOSC_USB_TRACE builds, the trace ring. Reset_Handler enables ITCM and
       zeroes both in 64-bit ECC words before any constructor runs (the job is built in place later). */
    .decode_workspace (NOLOAD) : { . = ALIGN(8); _sdecode_workspace = .; KEEP(*(.decode_workspace)) . = ALIGN(8); _edecode_workspace = .; } > ITCM
    .usb_trace (NOLOAD) : { _susb_trace = .; KEEP(*(.usb_trace)) . = ALIGN(8); _eusb_trace = .; } > ITCM
    /* Software drawing's reusable silhouette, initialized in 64-bit ECC words at reset. */
    .scope_glow (NOLOAD) : { . = ALIGN(8); _sscope_glow = .; KEEP(*(.scope_glow)) . = ALIGN(8); _escope_glow = .; } > ITCM
    /* The frequency response session (GitHub #72, both boards: its settings, sweep and 256 points), zeroed
       at reset in 64-bit ECC words, built in place on first use. */
    .bode (NOLOAD) : { . = ALIGN(8); _sbode = .; KEEP(*(.bode)) . = ALIGN(8); _ebode = .; } > ITCM
    /* SCPI: WAV:MEAS? RECord's one record-readouts job (any session) and two MMEM:DATA? 512 B stages; zeroed at reset. */
    .scpi_measure (NOLOAD) : { . = ALIGN(8); _sscpi_measure = .; KEEP(*(.scpi_measure)) . = ALIGN(8); _escpi_measure = .; } > ITCM
    /* The DMM session recorder (GitHub #144: its file, record and accumulators), zeroed at reset, built in place on first use. */
    .dmm_log (NOLOAD) : { . = ALIGN(8); _sdmm_log = .; KEEP(*(.dmm_log)) . = ALIGN(8); _edmm_log = .; } > ITCM
    /* Settings > Device > Memory (GitHub #458, src/application/memory_layout.cpp): where the linked objects
       of each RAM region end. Sections go to their region in script order, so these markers stay last. */
    .dtcm_end (NOLOAD) : { __openosc_dtcm_end = .; } > RAM
    .axi_end (NOLOAD) : { __openosc_axi_end = .; } > AXI
    .ahb_end (NOLOAD) : { __openosc_ahb_end = .; } > AHB
    .sram4_end (NOLOAD) : { __openosc_sram4_end = .; } > SRAM4
    .itcm_end (NOLOAD) : { __openosc_itcm_end = .; } > ITCM
    /DISCARD/ : { *(.comment) *(.note*) }
    /* The configured regions and the program's end in Flash, including RAM load images. */
    __openosc_dtcm_origin = ORIGIN(RAM); __openosc_dtcm_limit = ORIGIN(RAM) + LENGTH(RAM);
    __openosc_axi_origin = ORIGIN(AXI); __openosc_axi_limit = ORIGIN(AXI) + LENGTH(AXI);
    __openosc_ahb_origin = ORIGIN(AHB); __openosc_ahb_limit = ORIGIN(AHB) + LENGTH(AHB);
    __openosc_sram4_origin = ORIGIN(SRAM4); __openosc_sram4_limit = ORIGIN(SRAM4) + LENGTH(SRAM4);
    __openosc_itcm_origin = ORIGIN(ITCM); __openosc_itcm_limit = ORIGIN(ITCM) + LENGTH(ITCM);
    __openosc_flash_origin = ORIGIN(FLASH);
    __openosc_image_end = MAX(LOADADDR(.dma_data) + SIZEOF(.dma_data),
                          MAX(SIZEOF(.gd32_text_main) ? LOADADDR(.gd32_text_main) + SIZEOF(.gd32_text_main) : 0,
                              SIZEOF(.gd32_text_service) ? LOADADDR(.gd32_text_service) + SIZEOF(.gd32_text_service) : 0));
    __openosc_gui_heap = ADDR(.lvgl_heap);
    ASSERT(_ebss + 49152 < _estack, "Application leaves less than 48 KiB stack")
    ASSERT(ADDR(.runtime_vectors) == ORIGIN(RAM) && SIZEOF(.runtime_vectors) == 1024, "Runtime vectors must open DTCM")
    ASSERT(ADDR(.framebuffer) == 0x24000000, "Panel framebuffer address changed")
    ASSERT(SIZEOF(.framebuffer) == 2 * 320 * 240 * 2, "The display and screenshots share two RGB565 frames")
    ASSERT(SIZEOF(.dma_data) >= 1024, "Initialized USB DMA buffers were not linked")
    ASSERT(ADDR(.dma_data) + SIZEOF(.dma_data) <= 0x24080000, "USB DMA buffers exceed their qualified AXI region")
    ASSERT(SIZEOF(.lvgl_heap) == 61440, "LVGL DMA2D workspace must reside in AXI SRAM")
    ASSERT(LENGTH(AHB) == 32K ? (ADDR(.lvgl_heap) + SIZEOF(.lvgl_heap) <= 0x24060000 &&
           ADDR(.gd32_cpu_axi) == 0x24060000 && SIZEOF(.gd32_cpu_axi) > 0 && SIZEOF(.gd32_cpu_axi) <= 128K &&
           ADDR(.capture_arena) == 0x24080000) : SIZEOF(.gd32_cpu_axi) == 0,
           "CPU and DMA workspaces must fit their MPU regions")
    ASSERT(LENGTH(AHB) == 32K ?
           (ADDR(.lvgl_heap) + SIZEOF(.lvgl_heap) <= 0x2405b000 && SIZEOF(.gd32_text_main) <= 20K &&
            ADDR(.gd32_cpu_axi) + SIZEOF(.gd32_cpu_axi) <= 0x2407b000 && SIZEOF(.gd32_text_service) <= 20K) :
           (SIZEOF(.gd32_text_main) + SIZEOF(.gd32_text_service) == 0),
           "GD32 hot code and adjacent buffers must fit their MPU regions")
    ASSERT((SIZEOF(.gd32_text_main) == 0 || LOADADDR(.gd32_text_main) % 8 == 0) &&
           (SIZEOF(.gd32_text_service) == 0 || LOADADDR(.gd32_text_service) % 8 == 0),
           "GD32 hot code load images must be aligned for 64-bit startup copies")
    ASSERT(SIZEOF(.acquisition) == LENGTH(AHB), "Roll must fill the AHB SRAM")
    ASSERT(SIZEOF(.capture_arena) == (LENGTH(AHB) == 32K ? 256K : 384K), "Unexpected AXI record size")
    ASSERT(ORIGIN(SRAM4) == 0x38000000 || (ORIGIN(SRAM4) == ORIGIN(AXI) + LENGTH(AXI) && ORIGIN(SRAM4) + LENGTH(SRAM4) == 0x240D0000),
           "GD32H737: the generator and settings area must be the last 32 KiB of its 832 KiB AXI SRAM")
    ASSERT(SIZEOF(.decode_workspace) <= 40960, "Decoder workspace exceeds its 40 KiB plan")
    ASSERT(SIZEOF(.decode_workspace) + SIZEOF(.usb_trace) + SIZEOF(.scope_glow) + SIZEOF(.bode) + SIZEOF(.scpi_measure) + SIZEOF(.dmm_log) <= LENGTH(ITCM),
           "ITCM: decoder, trace ring, Glow silhouette, Bode session, SCPI measure and DMM session recorder exceed usable RAM")
    ASSERT(SIZEOF(.capture_trial) == 16384, "The AutoSetup trial area must be AXI SRAM")
    ASSERT(SIZEOF(.capture_nodes) == 960, "MDMA history nodes must be AXI SRAM")
    ASSERT(SIZEOF(.plugin_arena) <= (LENGTH(AHB) == 32K ? 8K : 132K), "Plugin storage exceeds its AXI SRAM budget")
    ASSERT(__openosc_image_end <= __openosc_flash_end, "Application exceeds Flash reservation")
}
