# OpenOSC plugin SDK

Write plugins in C for the OpenOSC DMM, Scope and generator. The [plugin guide](../../docs/PLUGINS.md)
covers setup, the API and device-specific display and generator limitations.

Build each `.OPL` once for STM32 and GD32H737. Both use the same WebAssembly format and plugin API.

With Node.js 22.2 or later, `clang` and `wasm-ld` installed, from the folder that holds `sdk`:

```bash
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/pressure
node sdk/plugins/osc-plugin.mjs eval PRESSURE.OPL 0.5 2.5 4.5
```

| Path | Content |
| --- | --- |
| `osc-plugin.mjs` | The tool: builds packages and runs them on the computer with the instrument's limits |
| `examples/` | Sensor conversions, continuity cues, DMM digits, maps, mask testing, video and generator examples |
| `include/osc_plugin.h`, `include/osc_math.h` | What a plugin includes |
| `support/` | `memcpy`, `memmove` and `memset` for the compiler |
| `tools/` | The parts of the tool |

The SDK also needs [`include/openosc/plugin/abi.h`](../../include/openosc/plugin/abi.h) at its place in the repository. It is the contract with the firmware.
