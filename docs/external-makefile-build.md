# Integrating cppev from an External Project Makefile

This document explains how to build cppev from **`cppev.tar.gz`** inside another project's Makefile: extract sources, select a cross toolchain, and point extensions at OpenSSL, libcurl, and libmosquitto (separate prefixes or a shared sysroot).

For general cross-compilation topics, see [cross-compilation.md](cross-compilation.md).

---

## Table of Contents

1. [Workflow](#1-workflow)
2. [CMake Variables](#2-cmake-variables)
3. [Makefile Template (Per-Library Paths)](#3-makefile-template-per-library-paths)
4. [Extracting the Toolchain Too](#4-extracting-the-toolchain-too)
5. [All Three Libraries in One sysroot](#5-all-three-libraries-in-one-sysroot)
6. [Linking cppev from Your Application](#6-linking-cppev-from-your-application)
7. [Notes](#7-notes)

---

## 1. Workflow

1. **Extract** `cppev.tar.gz` to a fixed directory (e.g. `$(BUILD_DIR)/cppev-src`).
2. **Configure** with `cmake -S <source> -B <build-dir>` and pass:
   - `-DCMAKE_TOOLCHAIN_FILE=...` (cross-compile)
   - library paths (or a single `CMAKE_SYSROOT`)
3. **Build / install** with `cmake --build` and `cmake --install` for your application to link against.

When cross-compiling, the root [CMakeLists.txt](../CMakeLists.txt) disables GTest automatically (`CPPEV_BUILD_TESTS=OFF`). Library discovery in extensions is defined in [extensions/CMakeLists.txt](../extensions/CMakeLists.txt).

---

## 2. CMake Variables

### 2.1 Third-party libraries (extensions)

| Library | CMake variable | Expected layout |
|---------|----------------|-----------------|
| OpenSSL | `OPENSSL_ROOT_DIR` | `$(OPENSSL_ROOT_DIR)/include/openssl/...`, `lib/libssl.a` |
| libcurl | `CURL_ROOT` | `include/curl/...`, `lib/libcurl.a` |
| libmosquitto | `MOSQUITTO_ROOT` | `include/mosquitto.h`, `lib/libmosquitto.a` |

OpenSSL and libcurl use CMake's built-in `find_package` with official variable names. libmosquitto uses `find_library` + `find_path` and must be pointed at via `MOSQUITTO_ROOT` (see extensions/CMakeLists.txt).

### 2.2 Toolchain

| Approach | Usage |
|----------|--------|
| cppev toolchain file | `-DCMAKE_TOOLCHAIN_FILE=$(CPPEV_SRC)/cmake/toolchains/arm-linux-gnueabihf.cmake` |
| Non-default compiler prefix | `-DCROSS_COMPILE=arm-xxx-linux-gnueabihf-` |
| Toolchain on `PATH` | Add extracted `bin/` to `PATH`, or set `CROSS_COMPILE` |

### 2.3 Common cppev build options

| Variable | Recommended for cross-compile | Notes |
|----------|------------------------------|-------|
| `CMAKE_BUILD_TYPE` | `Release` | Typical for firmware |
| `CPPEV_BUILD_TESTS` | `OFF` | Forced off by root CMakeLists when cross-compiling |
| `CPPEV_BUILD_EXAMPLES` | `OFF` | Faster builds |
| `CPPEV_ENABLE_SANITIZERS` | `OFF` | Targets usually lack ASan runtime |
| `CMAKE_INSTALL_PREFIX` | Writable app directory | `cmake --install` destination |

---

## 3. Makefile Template (Per-Library Paths)

Use this when OpenSSL, libcurl, and libmosquitto are installed under **different prefixes**.

```makefile
# ---------- Configurable (override from command line or parent Makefile) ----------
CPPEV_TARBALL       ?= cppev.tar.gz
BUILD_DIR           ?= $(CURDIR)/build
CPPEV_SRC           ?= $(BUILD_DIR)/cppev-src
CPPEV_BUILD         ?= $(BUILD_DIR)/cppev-build
CPPEV_INSTALL       ?= $(BUILD_DIR)/cppev-install

# Cross toolchain: toolchain file inside cppev + optional prefix
CPPEV_TOOLCHAIN     ?= $(CPPEV_SRC)/cmake/toolchains/arm-linux-gnueabihf.cmake
CROSS_COMPILE       ?= arm-linux-gnueabihf-

# Third-party libraries (per-library prefixes)
OPENSSL_ROOT_DIR    ?= /opt/arm-openssl
CURL_ROOT           ?= /opt/arm-curl
MOSQUITTO_ROOT      ?= /opt/arm-mosquitto

CMAKE               ?= cmake
JOBS                ?= $(shell nproc 2>/dev/null || echo 4)

CPPEV_CMAKE_FLAGS   := \
    -DCMAKE_TOOLCHAIN_FILE=$(CPPEV_TOOLCHAIN) \
    -DCROSS_COMPILE=$(CROSS_COMPILE) \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF \
    -DCPPEV_ENABLE_SANITIZERS=OFF \
    -DOPENSSL_ROOT_DIR=$(OPENSSL_ROOT_DIR) \
    -DCURL_ROOT=$(CURL_ROOT) \
    -DMOSQUITTO_ROOT=$(MOSQUITTO_ROOT) \
    -DCMAKE_INSTALL_PREFIX=$(CPPEV_INSTALL)

.PHONY: all cppev cppev-configure cppev-build cppev-install clean

all: cppev-install

# Extract tarball when source tree is missing
$(CPPEV_SRC)/CMakeLists.txt: $(CPPEV_TARBALL)
	mkdir -p $(BUILD_DIR)
	rm -rf $(CPPEV_SRC)
	tar -xzf $(CPPEV_TARBALL) -C $(BUILD_DIR)
	# If the archive top-level is cppev/, adjust:
	# mv $(BUILD_DIR)/cppev $(CPPEV_SRC)

cppev: cppev-build

cppev-configure: $(CPPEV_SRC)/CMakeLists.txt
	$(CMAKE) -S $(CPPEV_SRC) -B $(CPPEV_BUILD) $(CPPEV_CMAKE_FLAGS)

cppev-build: cppev-configure
	$(CMAKE) --build $(CPPEV_BUILD) -j$(JOBS)

cppev-install: cppev-build
	$(CMAKE) --install $(CPPEV_BUILD)

clean:
	rm -rf $(BUILD_DIR)
```

**Example invocation:**

```bash
make OPENSSL_ROOT_DIR=/path/to/openssl \
     CURL_ROOT=/path/to/curl \
     MOSQUITTO_ROOT=/path/to/mosquitto \
     CROSS_COMPILE=arm-linux-gnueabihf- \
     CPPEV_TARBALL=vendor/cppev.tar.gz
```

---

## 4. Extracting the Toolchain Too

If the toolchain is shipped as another archive, extract it and prepend `bin/` to `PATH` before configuring cppev:

```makefile
TOOLCHAIN_TARBALL   ?= gcc-arm.tar.gz
TOOLCHAIN_DIR       ?= $(BUILD_DIR)/toolchain

$(TOOLCHAIN_DIR)/bin/arm-linux-gnueabihf-gcc: $(TOOLCHAIN_TARBALL)
	mkdir -p $(BUILD_DIR)
	tar -xf $(TOOLCHAIN_TARBALL) -C $(BUILD_DIR)
	# Adjust TOOLCHAIN_DIR to match the actual extract layout

export PATH := $(TOOLCHAIN_DIR)/bin:$(PATH)

CROSS_COMPILE       ?= arm-linux-gnueabihf-
```

CMake will invoke `$(CROSS_COMPILE)gcc` from `PATH`; extract the toolchain before `cppev-configure`.

---

## 5. All Three Libraries in One sysroot

When Buildroot / Yocto staging already contains all dependencies, set `CMAKE_SYSROOT` only—no per-library `*_ROOT` variables:

```makefile
SYSROOT             ?= /path/to/buildroot/output/staging

CPPEV_CMAKE_FLAGS   := \
    -DCMAKE_TOOLCHAIN_FILE=$(CPPEV_SRC)/cmake/toolchains/aarch64-linux-gnu.cmake \
    -DCMAKE_SYSROOT=$(SYSROOT) \
    -DCMAKE_BUILD_TYPE=Release \
    -DCPPEV_BUILD_TESTS=OFF \
    -DCPPEV_BUILD_EXAMPLES=OFF \
    -DCMAKE_INSTALL_PREFIX=$(CPPEV_INSTALL)
```

See [cross-compilation.md §4](cross-compilation.md#4-third-party-library-paths).

---

## 6. Linking cppev from Your Application

Typical layout after `cmake --install`:

```
$(CPPEV_INSTALL)/
├── include/              # ev_*.h, extensions headers
└── lib/
    ├── libcppev_event.a
    ├── libcppev_framework.a
    ├── libcppev_ext_tls.a      # if OpenSSL was found
    ├── libcppev_ext_curl.a     # if libcurl was found
    ├── libcppev_ext_mqtt.a     # if libmosquitto was found
    └── cmake/cppev/
        └── cppevConfig.cmake
```

**Plain Makefile application example:**

```makefile
CPPEV_CFLAGS = -I$(CPPEV_INSTALL)/include
CPPEV_LIBS   = -L$(CPPEV_INSTALL)/lib \
               -lcppev_framework -lcppev_event \
               -lcppev_ext_tls -lssl -lcrypto
# Add -lcppev_ext_curl -lcurl, -lcppev_ext_mqtt -lmosquitto as needed
```

Prefer CMake for the application: set `CMAKE_PREFIX_PATH=$(CPPEV_INSTALL)` or use `find_package` against the installed cppev targets.

---

## 7. Notes

1. **Archive top-level directory**  
   Extraction may produce `cppev/` or a versioned folder; align with `CPPEV_SRC` (use `mv` in the Makefile if needed).

2. **Extensions are optional**  
   If a third-party library is not found, that extension is **skipped** (STATUS only); configure does not fail. Ensure `MOSQUITTO_ROOT` is correct if your product requires MQTT.

3. **CMake cache**  
   After changing `OPENSSL_ROOT_DIR`, `CURL_ROOT`, or `MOSQUITTO_ROOT`, remove `$(CPPEV_BUILD)` and re-run `cmake` to avoid stale paths.

4. **CMake version**  
   Host CMake ≥ 3.14 is enough; Presets are not required—pass `-D` flags from the Makefile.

5. **Verify artifact architecture**  

   ```bash
   file $(CPPEV_INSTALL)/lib/libcppev_event.a
   # Expect: ELF 32-bit ... ARM  or  ELF 64-bit ... ARM aarch64
   ```
