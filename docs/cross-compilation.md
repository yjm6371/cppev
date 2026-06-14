# cppev Cross-Compilation Guide

This document explains how to cross-compile cppev for embedded Linux targets (ARM 32-bit / AArch64).

---

## Table of Contents

1. [Prerequisites](#1-prerequisites)
2. [Quick Start (CMake Presets)](#2-quick-start-cmake-presets)
3. [Traditional Command Line](#3-traditional-command-line)
4. [Third-Party Library Paths](#4-third-party-library-paths)
5. [Sanitizers](#5-sanitizers)
6. [Install into sysroot](#6-install-into-sysroot)
7. [FAQ](#7-faq)

For a full example of extracting `cppev.tar.gz` from an external project Makefile, specifying the toolchain and the three library paths, see [external-makefile-build.md](external-makefile-build.md).

---

## 1. Prerequisites

### 1.1 Install a Cross Toolchain

**Ubuntu / Debian:**

```bash
# ARM 32-bit (Cortex-A, hard-float)
sudo apt install gcc-arm-linux-gnueabihf g++-arm-linux-gnueabihf

# ARM 64-bit (AArch64)
sudo apt install gcc-aarch64-linux-gnu g++-aarch64-linux-gnu
```

**Linaro / ARM official toolchain:**

Download from [developer.arm.com](https://developer.arm.com/downloads/-/gnu-a), add `bin/` to `PATH`, and override the default prefix with `-DCROSS_COMPILE=<prefix>-`.

### 1.2 CMake Version Requirements

| Feature | Minimum version |
|---------|-----------------|
| Basic cross-compile (toolchain file) | CMake 3.14 |
| CMakePresets.json (optional) | CMake 3.21 |

Verify your version:

```bash
cmake --version
```

---

## 2. Quick Start (CMake Presets)

> Requires CMake 3.21+. For older CMake without Presets, see [Section 3](#3-traditional-command-line).

List available presets:

```bash
cmake --list-presets
```

### 2.1 Available Presets

| Preset | Description | Compiler |
|--------|-------------|----------|
| `host-debug` | Host Debug with ASan + UBSan | host gcc |
| `host-release` | Host Release | host gcc |
| `embedded-minimal` | core + framework only, no extensions | host gcc |
| `embedded-tls` | core + framework + TLS | host gcc |
| `arm32-minimal` | ARM 32-bit, no extensions | arm-linux-gnueabihf-g++ |
| `arm32-tls` | ARM 32-bit + TLS | arm-linux-gnueabihf-g++ |
| `aarch64-minimal` | AArch64, no extensions | aarch64-linux-gnu-g++ |
| `aarch64-tls` | AArch64 + TLS | aarch64-linux-gnu-g++ |

### 2.2 Example: Minimal AArch64 Build

```bash
cmake --preset aarch64-minimal
cmake --build --preset aarch64-minimal
```

Artifacts are under `build/aarch64-minimal/`.

### 2.3 Example: AArch64 + TLS (with sysroot)

```bash
cmake --preset aarch64-tls \
    -DCMAKE_SYSROOT=/path/to/buildroot/output/staging
cmake --build --preset aarch64-tls
```

---

## 3. Traditional Command Line

Works with any CMake 3.14+; does not require Presets.

### 3.1 Minimal Build (No Extensions)

```bash
cmake -S . -B build-arm32 \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-linux-gnueabihf.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF \
    -DCPPEV_BUILD_EXTENSIONS=OFF

cmake --build build-arm32 -j$(nproc)
```

### 3.2 Build with TLS Extension

```bash
cmake -S . -B build-arm32-tls \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-linux-gnueabihf.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF \
    -DOPENSSL_ROOT_DIR=/opt/arm-openssl

cmake --build build-arm32-tls -j$(nproc)
```

### 3.3 Custom Toolchain Prefix

```bash
cmake -S . -B build-custom \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-linux-gnueabihf.cmake \
    -DCROSS_COMPILE=arm-poky-linux-gnueabi- \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXTENSIONS=OFF
```

### 3.4 Without Project Toolchain Files (Compilers on PATH)

Use this when the cross toolchain is **already on `PATH`** (for example after `source
/path/to/environment-setup-<triplet>` from Yocto, Buildroot SDK, or a vendor script).
You do **not** need `cmake/toolchains/*.cmake`; pass the compilers and target system
directly on the `cmake` command line. **CMake itself still runs on the host**—only
`gcc` / `g++` come from the cross toolchain.

**One-shot configure (AArch64 example):**

```bash
cmake -S . -B build-aarch64 \
    -DCMAKE_SYSTEM_NAME=Linux \
    -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
    -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
    -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF
```

Then build:

```bash
cmake --build build-aarch64 -j$(nproc)
```

**ARM 32-bit (hard-float)** — same pattern, change processor and compiler names:

```bash
cmake -S . -B build-arm32 \
    -DCMAKE_SYSTEM_NAME=Linux \
    -DCMAKE_SYSTEM_PROCESSOR=arm \
    -DCMAKE_C_COMPILER=arm-linux-gnueabihf-gcc \
    -DCMAKE_CXX_COMPILER=arm-linux-gnueabihf-g++ \
    -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF
```

**After `source environment-setup-*` (SDK sets `CC` / `CXX`):**

Many SDK scripts export `CC`, `CXX`, and sometimes `SDKTARGETSYSROOT`. Reuse them
instead of hard-coding compiler names:

```bash
source /path/to/environment-setup-aarch64-poky-linux

cmake -S . -B build-aarch64 \
    -DCMAKE_SYSTEM_NAME=Linux \
    -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
    -DCMAKE_C_COMPILER="${CC}" \
    -DCMAKE_CXX_COMPILER="${CXX}" \
    -DCMAKE_SYSROOT="${SDKTARGETSYSROOT}" \
    -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
    -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF
```

| Flag | Purpose |
|------|---------|
| `CMAKE_SYSTEM_NAME` / `CMAKE_SYSTEM_PROCESSOR` | Tell CMake this is a cross build (enables `CMAKE_CROSSCOMPILING`, so tests stay off) |
| `CMAKE_C_COMPILER` / `CMAKE_CXX_COMPILER` | Cross `gcc` / `g++` from `PATH` |
| `CMAKE_FIND_ROOT_PATH_MODE_*=ONLY` | Prefer libraries and headers from sysroot, not the host |
| `CMAKE_SYSROOT` | Optional; set when the SDK provides a staging/sysroot path |

Extensions (OpenSSL, curl, mosquitto) still use the same variables as in
[Section 4](#4-third-party-library-paths)—append them to the same `cmake` line, e.g.
`-DOPENSSL_ROOT_DIR=...` or `-DCMAKE_SYSROOT=...`.

---

## 4. Third-Party Library Paths

The extensions directory depends on three external libraries:

| Library | CMake finder | Recommended override variable |
|---------|--------------|------------------------------|
| OpenSSL | built-in `find_package(OpenSSL)` | `OPENSSL_ROOT_DIR` |
| libcurl | built-in `find_package(CURL)` | `CURL_ROOT` |
| libmosquitto | custom `find_library` | `MOSQUITTO_ROOT` |

### Method A: Sysroot (Recommended for Buildroot / Yocto)

Buildroot and Yocto produce a full target sysroot under `output/staging/` with all libraries and headers.
Set `CMAKE_SYSROOT` only; all `find_*` commands search inside the sysroot:

```bash
cmake -S . -B build \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake \
    -DCMAKE_SYSROOT=/path/to/buildroot/output/staging \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF
```

Enable packages in Buildroot (`make menuconfig`):

```
Target packages → Libraries → Networking → openssl
Target packages → Libraries → Networking → libcurl
Target packages → Libraries → Networking → mosquitto
```

### Method B: Unified Prefix (`CMAKE_PREFIX_PATH`)

When multiple libraries share one install prefix (e.g. `/opt/arm-sysroot`):

```
/opt/arm-sysroot/
├── include/
│   ├── openssl/
│   ├── curl/
│   └── mosquitto.h
└── lib/
    ├── libssl.a
    ├── libcurl.a
    └── libmosquitto.a
```

```bash
cmake -S . -B build \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-linux-gnueabihf.cmake \
    -DCMAKE_PREFIX_PATH=/opt/arm-sysroot \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF
```

### Method C: Per-Library Overrides

When each library has its own install tree:

```bash
cmake -S . -B build \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/arm-linux-gnueabihf.cmake \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DOPENSSL_ROOT_DIR=/opt/arm-openssl \
    -DCURL_ROOT=/opt/arm-curl \
    -DMOSQUITTO_ROOT=/opt/arm-mosquitto
```

Expected `MOSQUITTO_ROOT` layout:

```
/opt/arm-mosquitto/
├── include/
│   └── mosquitto.h
└── lib/
    └── libmosquitto.so  (or .a)
```

### Combining Methods

Methods can be mixed. For example, OpenSSL and curl live in the sysroot, but mosquitto was built separately:

```bash
cmake -S . -B build \
    -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/aarch64-linux-gnu.cmake \
    -DCMAKE_SYSROOT=/path/to/sysroot \
    -DMOSQUITTO_ROOT=/opt/aarch64-mosquitto \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF
```

---

## 5. Sanitizers

AddressSanitizer (ASan) and UndefinedBehaviorSanitizer (UBSan) are enabled by default for host Debug builds.
They are disabled automatically when cross-compiling because target platforms usually lack sanitizer runtimes.

| Scenario | `CPPEV_ENABLE_SANITIZERS` default | Effect |
|----------|-----------------------------------|--------|
| Host Debug | ON | ASan + UBSan enabled |
| Host Release | ON (ignored: not Debug) | disabled |
| Cross-compile (any build type) | ON (skipped: `CMAKE_CROSSCOMPILING=TRUE`) | disabled |

Disable manually on host Debug:

```bash
cmake -S . -B build-debug \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCPPEV_ENABLE_SANITIZERS=OFF
```

---

## 6. Install into sysroot

After building, install libraries into a Buildroot staging directory or a custom sysroot for downstream apps:

```bash
cmake --install build-aarch64 --prefix /path/to/staging/usr
```

Typical install layout:

```
/path/to/staging/usr/
├── include/
│   ├── ev_event_loop.h
│   ├── ev_channel.h
│   └── ...
└── lib/
    ├── libcppev_event.a
    ├── libcppev_framework.a
    └── cmake/cppev/
        └── cppevConfig.cmake
```

---

## 7. FAQ

### Q: cmake reports "could not find compiler arm-linux-gnueabihf-gcc"

Ensure the toolchain is installed and on `PATH`:

```bash
which arm-linux-gnueabihf-gcc
arm-linux-gnueabihf-gcc --version
```

### Q: `find_package(OpenSSL)` picked the host OpenSSL

Check that the toolchain file sets `CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY`.
Custom toolchain files must include this line.

### Q: Link fails with missing `-lmosquitto`

`find_library` did not locate mosquitto; `cppev_ext_mqtt` is skipped (STATUS message only).
Set `-DMOSQUITTO_ROOT=...` explicitly, or install the library inside the sysroot.

### Q: Tests were disabled automatically

Expected. With `CMAKE_CROSSCOMPILING=TRUE`, GTest is usually absent from the target sysroot,
so tests are forced off (`CPPEV_BUILD_TESTS=OFF`).

To run target binaries on the host, use QEMU user-mode emulation:

```bash
# aarch64 example
sudo apt install qemu-user-static
qemu-aarch64-static ./build-aarch64/tests/test_ev_buffer
```

### Q: How to verify the artifact target architecture

```bash
file build-arm32/event/libcppev_event.a
# Expect output containing: ELF 32-bit LSB ... ARM
```
