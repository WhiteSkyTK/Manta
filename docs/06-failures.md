# 6. Failure modes and regressions

| Symptom | Likely cause | Fix | Metric that proves it |
|---|---|---|---|
| ~5 FPS when cars are close | No JIT: EE and VU1 are interpreted | [Track A](02-jit.md) | `ee_ms + vu1_ms` far above 16.7 while the GPU is mostly idle |
| The same with JIT | VU1 recompiles, or the EE waits for it | VU code cache, VU1 thread | `vu1_compiles_per_s`, `ee_wait_vu1_ms` |
| The same, GPU busy | Too many passes, resolution too high | Hazard resolver, 1x resolution | `render_passes`, `gpu_ms` |
| Slow only when an effect first appears | Pipeline compiled in play | Warm-up, uber-shader | `pso_miss` = 0 in a race |
| Good for 5 minutes, then slow | Thermal throttling | Governor, less CPU load | `thermal_state` |
| Single long frames, evenly spaced | Synchronous readback | Readback ring | `readback_wait_ms` |
| Dips with normal sound and low load | The game itself, as on a real PS2 | `ee_rate_up` | `speed_percent` stays at 100 |
| Exhaust flames float beside the car | VU1 finishes instantly | `instant_vu1: false` | Frame comparison |
| Broken character models | Texture read from inside a target | `texture_inside_rt: 1` | Frame comparison |
| Missing HUD or shadows | Skipped draw or missed hazard | Never skip on a miss. Add the scene to the tests | `draws_skipped` = 0 |
| Flicker | GIF path order lost between threads | Queue placeholder | `path_order_errors` = 0 |
| Wrong colours for a frame | Palette read from guest memory | Hash the internal palette | `clut_loads` against CLD |
| Audio crackle | Speed below 100%, or a blocked callback | Speed first, then time-stretch | `audio_underruns`, `speed_percent` |
| Black screen at 60 FPS | Presentation runs, the game does not | Check BIOS, disc and CPU state | `ee_pc` moves, `gs_draws` > 0 |
| Crash at launch on iOS | `brk` without a debugger, or no 4 GB reservation | Check `CS_DEBUGGED`, use vTLB | Startup log |
| Black screen at launch, iOS 26+ | JIT script and app use different protocols | Match them, add a timeout | `jit_prepare_ms` |
| Hangs on "Saving Data" (v1.00) | Game bug, known upstream | ARMSX2 patch for CRC `3091E6FB` | Save completes |
| Player 2 is white in split-screen | Open PCSX2 issue | Software renderer | Frame comparison |
| Crash after a driver update | Old pipeline blob | Driver version in the fingerprint | `cache_rejected` |
