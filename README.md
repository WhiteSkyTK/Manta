# Manta

[![CI](https://github.com/WhiteSkyTK/Manta/actions/workflows/ci.yml/badge.svg)](https://github.com/WhiteSkyTK/Manta/actions/workflows/ci.yml)

A tested blueprint: a design for running demanding PlayStation 2 games on ARM64 phones, with *Jak X: Combat
Racing* as the test case. The difficult parts are real C++20 modules with tests.

> **This is not an emulator and cannot run games.** It is a design plus building blocks.
> To play Jak X today, use one of the projects below.

## Play Jak X today

| Project | What it is | Where it runs |
|---|---|---|
| [OpenGOAL](https://opengoal.dev) | Native port, no emulation. Jak X is in beta | PC |
| [ARMSX2](https://github.com/ARMSX2/ARMSX2) | PCSX2 fork with an ARM64 JIT | Android, iOS (sideloaded) |

Both need your own copy of the game.

## Documents

| | |
|---|---|
| [1. Architecture](docs/01-architecture.md) | Threads, queues, fences, memory budget |
| [2. JIT](docs/02-jit.md) | Recompiler, self-modifying code, iOS with and without JIT |
| [3. Graphics](docs/03-graphics.md) | GS to Vulkan and Metal, hazards, readbacks, palettes |
| [4. Caching](docs/04-caching.md) | File format, keys, avoiding first-lap stutter |
| [5. Profile](docs/05-profile.md) | Jak X settings and experiments |
| [6. Failures](docs/06-failures.md) | Symptom, cause, fix, metric |
| [7. Validation](docs/07-validation.md) | Targets, tools, release gates |

## Modules

Each one can be copied into another project on its own, together with `types.h`.

| Module | Purpose |
|---|---|
| [`spsc_ring.h`](include/ps2bp/spsc_ring.h) | Lock-free packet queue between threads |
| [`smc.h`](include/ps2bp/smc.h) | Self-modifying code on 4 KB and 16 KB pages, and block linking |
| [`gs_hazard.h`](include/ps2bp/gs_hazard.h) | Decides when a draw needs a target, a copy or neither |
| [`readback_ring.h`](include/ps2bp/readback_ring.h) | GPU downloads without stalls |
| [`cache_file.h`](include/ps2bp/cache_file.h) | Crash-safe, corruption-safe cache file (needs `cache_key.h`) |
| [`cache_key.h`](include/ps2bp/cache_key.h) | Field-by-field keys, XXH64, fingerprint |
| [`jit_memory.h`](include/ps2bp/jit_memory.h) | W^X code memory for Linux, Android and macOS |
| [`ps2_float.h`](include/ps2bp/ps2_float.h) | PS2 float clamping and rounding |
| [`governor.h`](include/ps2bp/governor.h) | Lowers quality before the phone throttles |

## Build and test

You need CMake 3.22 and a C++20 compiler (GCC 13, Clang 16 or Xcode 15, or newer).

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

Add `-DPS2BP_SANITIZE=address,undefined` or `-DPS2BP_SANITIZE=thread` to the first
command for a sanitizer build.

## What is proven

| Claim | Status |
|---|---|
| Module logic | Tested, including fuzzing and damaged cache files |
| ARM64 code | Tested |
| `jit_memory` on an Android phone | Not tested |
| iOS code memory | Described only, no code |
| Frame-rate targets | Goals only. Nothing was measured on a phone |

## Licence

GPL-3.0-or-later. The safe settings in the Jak X profile come from the PCSX2 and ARMSX2
game database, which uses the same licence. This project is not affiliated with Sony,
Naughty Dog, PCSX2, ARMSX2 or OpenGOAL, and it contains no game or BIOS files.
