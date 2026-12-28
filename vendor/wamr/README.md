# WAMR

The plugin engine is the classic interpreter of [WebAssembly Micro Runtime 2.4.6](https://github.com/wasm-micro-runtime/wasm-micro-runtime/tree/0fa421193212b3fb45c7f59ec53662cc2851fcc7), licensed under Apache-2.0 with the LLVM exception.
Its sources are downloaded by the build and are not stored in this repository. [scripts/plugin_runtime.py](../../scripts/plugin_runtime.py) pins the archive and its SHA-256, and lists the files that are compiled, unmodified.
The platform layer is in [src/plugin/runtime](../../src/plugin/runtime).

The application images for ZT703S and ZT706S contain this engine. Anyone who redistributes them passes on the [LICENSE](LICENSE) with them.
