"""The WebAssembly engine of the plugins (src/plugin/runtime): WAMR 2.4.6, its classic interpreter only.

The sources are not in this repository. The first build of an STM32 application downloads the pinned archive
(6 MB) into PlatformIO's workspace (.pio/plugin_runtime), checks its SHA-256 and unpacks its core/ folder.
To build without a network, put the same archive there beforehand (the name is ARCHIVE).
"""
from pathlib import Path, PurePosixPath
import hashlib
import os
import shutil
import tarfile
import tempfile
import urllib.request

VERSION = "2.4.6"
COMMIT = "0fa421193212b3fb45c7f59ec53662cc2851fcc7"
URL = f"https://codeload.github.com/wasm-micro-runtime/wasm-micro-runtime/tar.gz/{COMMIT}"
SHA256 = "b88e781ec4b27fc568de0f758a87dd1be13e8b275efaa32bcf9d5046493dc9e7"
ARCHIVE = f"wamr-{VERSION}.tar.gz"
MAX_ARCHIVE = 16 * 1024 * 1024

PORT = Path(__file__).resolve().parents[1] / "src/plugin/runtime"
# Compiled as they are. The interpreter itself, wasm_interp_classic.c, is included by PORT/interpreter.c.
SOURCES = (
    "iwasm/common/wasm_exec_env.c", "iwasm/common/wasm_loader_common.c", "iwasm/common/wasm_memory.c",
    "iwasm/common/wasm_native.c", "iwasm/common/wasm_runtime_common.c",
    "iwasm/interpreter/wasm_loader.c", "iwasm/interpreter/wasm_runtime.c",
    "shared/mem-alloc/mem_alloc.c", "shared/mem-alloc/ems/ems_alloc.c", "shared/mem-alloc/ems/ems_kfc.c",
    "shared/utils/bh_common.c", "shared/utils/bh_leb128.c", "shared/utils/bh_list.c",
)
INCLUDES = ("iwasm/include", "iwasm/common", "iwasm/interpreter", "shared/mem-alloc", "shared/platform/include",
            "shared/utils")


class EngineError(RuntimeError):
    """The engine's sources cannot be had: the message says what to do."""


def include_dirs(core):
    return [PORT, *(core / folder for folder in INCLUDES)]


def fetch(workspace):
    """The folder with the engine's sources (WAMR's core/), downloaded and unpacked once."""
    folder = Path(workspace) / "plugin_runtime"
    core = folder / f"wamr-{SHA256[:12]}"
    if not core.is_dir():
        folder.mkdir(parents=True, exist_ok=True)
        archive = folder / ARCHIVE
        if not archive.is_file():
            _download(archive)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != SHA256:
            raise EngineError(f"{archive} is not WAMR {VERSION} (SHA-256 {SHA256}): delete it and build again")
        _unpack(archive, core)
    missing = [name for name in SOURCES if not (core / name).is_file()]
    if missing:
        raise EngineError(f"{core} is incomplete ({missing[0]}): delete it and build again")
    return core


def _download(archive):
    print(f"Downloading WAMR {VERSION}: {URL}")
    try:
        with urllib.request.urlopen(URL, timeout=60) as response:
            content = response.read(MAX_ARCHIVE + 1)
    except OSError as error:
        raise EngineError(f"WAMR {VERSION} was not downloaded ({error}). Save {URL} as {archive}") from error
    if hashlib.sha256(content).hexdigest() != SHA256:
        raise EngineError(f"{URL} did not return WAMR {VERSION} (SHA-256 {SHA256})")
    descriptor, name = tempfile.mkstemp(dir=archive.parent, prefix=ARCHIVE)
    with os.fdopen(descriptor, "wb") as stream:
        stream.write(content)
    os.replace(name, archive) # Whole or absent, also with two builds at once.


def _unpack(archive, core):
    staging = Path(tempfile.mkdtemp(dir=core.parent, prefix="unpack-"))
    try:
        with tarfile.open(archive) as content:
            for member in content:
                # <repository>-<commit>/core/<path>
                path = PurePosixPath(member.name).parts[1:]
                if not member.isfile() or path[:1] != ("core",) or ".." in path:
                    continue
                target = staging.joinpath(*path[1:])
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(content.extractfile(member).read())
        try:
            os.rename(staging, core)
        except OSError:
            if not core.is_dir(): # Another build unpacked the same archive first.
                raise
    finally:
        shutil.rmtree(staging, ignore_errors=True)


def add(env, workspace):
    """Compile the engine into this application, with src/plugin/runtime as its platform."""
    core = fetch(workspace)
    env.Append(CPPDEFINES=[("OPENOSC_PLUGINS", 1)], CPPPATH=[str(path) for path in include_dirs(core)])
    env.BuildSources(env.subst("$BUILD_DIR/plugin_runtime"), str(core),
                     src_filter=["-<*>", *(f"+<{name}>" for name in SOURCES)])
