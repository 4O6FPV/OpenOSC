# OpenOSC plugin SDK

Write plugins in C for the OpenOSC DMM, Scope and generator. The [plugin guide](../../docs/PLUGINS.md)
covers setup, the API and device-specific display and generator limitations.

[Extension guide](../../docs/PLUGIN_EXTENSIONS.md) covers ABI 0.3, the standard menus, permissions,
record processing and replay. The [stream guide](../../docs/PLUGIN_STREAMS.md) covers ABI 0.4,
native filters and colour output on the Scope. [Instrument extensions](../../docs/PLUGIN_INSTRUMENTS.md)
cover ABI 0.5, including DMM cues, Recorder input, decoder helpers and generator state.
Examples are source for your own plugins.

Build each `.OPL` once for STM32 and GD32H737. Both use the same WebAssembly format and plugin API.

With Node.js 22.2 or later, `clang` and `wasm-ld` installed, from the folder that holds `sdk`:

```bash
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/pressure
node sdk/plugins/osc-plugin.mjs eval PRESSURE.OPL 0.5 2.5 4.5
node sdk/plugins/osc-plugin.mjs replay sdk/plugins/examples/charge sdk/plugins/examples/charge/session.json
node sdk/plugins/osc-plugin.mjs scope sdk/plugins/examples/raster sine --png raster.png
node sdk/plugins/osc-plugin.mjs replay sdk/plugins/examples/junction sdk/plugins/examples/junction/replay.json
node sdk/plugins/osc-plugin.mjs preset sdk/plugins/presets/uart.json
```

| Path | Content |
| --- | --- |
| `osc-plugin.mjs` | The tool: builds packages and runs them on the computer with the instrument's limits |
| `examples/` | Sensor conversions, continuity cues, DMM digits, maps, mask testing, video, generation, charge, power, MIDI and automation |
| `include/osc_plugin.h`, `include/osc_math.h`, `include/osc_decode.h` | Plugin API, math and decoder helpers |
| `presets/` | UART profiles for the built-in decoder |
| `support/` | `memcpy`, `memmove`, `memcmp` and `memset` for the compiler |
| `tools/` | The parts of the tool |

The SDK also needs [`include/openosc/plugin/abi.h`](../../include/openosc/plugin/abi.h) at its place in the repository. It is the contract with the firmware.
