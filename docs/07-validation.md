# 7. Build, profiling and release gates

## Measure first

Record per frame: `ee_ms`, `vu1_ms`, `gs_ms`, `gpu_ms`, `render_passes`, `pso_miss`,
`readback_wait_ms`, `thermal_state` and `speed_percent`.

| Largest value | Work on |
|---|---|
| `ee_ms` or `vu1_ms` | JIT, VU code cache, EE rate |
| `gs_ms` | Draw decoding, state changes, pipeline lookup |
| `gpu_ms` | Render passes, resolution, blending accuracy |
| None, but frames are late | Waits: readback, queue, shader compile |

## Targets

These are goals, not results. Test a full deathmatch on the reference phone.

| Metric | Goal |
|---|---|
| Emulation speed | at least 99.5% over 5 minutes |
| Frame time p95 / p99 | at most 16.7 ms / 20 ms |
| 1% low | at least 50 FPS |
| Pipelines compiled in a race, second run | 0 |
| Readback wait | at most 0.5 ms per frame |
| After 20 minutes | still meets the p95 goal |

1% low = 1000 / (mean of the slowest 1% of frame times).

## Tools

| Tool | Use |
|---|---|
| Vulkan validation + synchronisation validation | Every debug build, zero errors |
| RenderDoc | Wrong pixels on Android |
| Android GPU Inspector, `simpleperf` | Tile load/store, CPU hot spots |
| Xcode GPU capture, Metal API validation | Wrong pixels and pass structure on iOS |
| Metal HUD, Instruments | Frame times and heat on a device |

## Automated tests

| Test | Passes when |
|---|---|
| Unit and fuzz tests in this repo | Green on x86-64 and ARM64, and with ASan, UBSan and TSan |
| JIT against interpreter | Registers and memory hash match after every block |
| Determinism | Two runs of one input recording give the same RAM CRC every 60 frames, with stale readback off |
| GS replay | Recorded GS dumps give the same image hash per GPU family |
| Cache damage | Any corrupt file still starts the game |
| Kill test | The app is killed during 100 saves and the cache always loads |

Save states and GS dumps contain game data. Keep them out of the public repo.

## Release gate

1. CI is green on every platform.
2. No image hash changed without a reviewed reason.
3. Targets are met cold and after 20 minutes.
4. Each profile change names the scene it was tested on.
