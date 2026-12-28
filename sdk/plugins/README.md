# OpenOSC plugin SDK

Everything to write plugins for the DMM, the Scope and the generator of OpenOSC in C. The guide is [docs/PLUGINS.md](../../docs/PLUGINS.md).

With Node.js 22.2 or later, `clang` and `wasm-ld` installed, from the folder that holds `sdk`:

```bash
node sdk/plugins/osc-plugin.mjs build sdk/plugins/examples/pressure
node sdk/plugins/osc-plugin.mjs eval PRESSURE.OPL 0.5 2.5 4.5
```

| Path | Content |
| --- | --- |
| `osc-plugin.mjs` | The tool: builds packages and runs them on the computer with the instrument's limits |
| `examples/` | Five plugins to copy from |
| `include/osc_plugin.h`, `include/osc_math.h` | What a plugin includes |
| `support/` | `memcpy`, `memmove` and `memset` for the compiler |
| `tools/` | The parts of the tool |

The SDK also needs [`include/openosc/plugin/abi.h`](../../include/openosc/plugin/abi.h) at its place in the repository. It is the contract with the firmware.
