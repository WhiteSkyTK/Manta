# 1. System architecture and threading

## Assumptions

| Item | Value used here |
|---|---|
| Guest page | 4 KB |
| Host page | 16 KB on iOS, 4 KB or 16 KB on Android: always query it |
| Cache line | Pad shared indices to 128 bytes (Apple). Many Android cores use 64 |
| Frame budget | 16.68 ms (NTSC, 59.94 Hz) or 20 ms (PAL, 50 Hz) |
| EE clock | 294.912 MHz, about 4.92 M cycles per NTSC frame |
| VU1 | 16 KB program memory + 16 KB data memory |
| GS memory | 4 MB = 512 pages of 8 KB = 16,384 blocks of 256 bytes |
| Reference phone | 6 GB RAM, 2 performance + 4 efficiency cores (A16) |

## Threads

```mermaid
flowchart LR
  EE["EE thread<br/>R5900, VU0, IOP, DMAC"] -- "VIF1 packets (SPSC)" --> VU1["VU1 thread<br/>(MTVU)"]
  EE -- "PATH2/PATH3 packets (SPSC)" --> GS["GS thread<br/>decode, hazards, encoding"]
  VU1 -- "PATH1 XGKICK (SPSC)" --> GS
  GS -- "command buffers" --> GPU[(GPU)]
  GPU -- "timeline value" --> GS
  GS -- "pipeline requests (MPSC)" --> PSO["PSO workers"]
  PSO -- "atomic pipeline pointer" --> GS
  EE -- "SPU2 samples (SPSC)" --> AU["Audio callback"]
  GS -. "finished-frame mark" .-> EE
```

| Thread | Priority | May block on |
|---|---|---|
| EE + VU0 + IOP | highest, performance core | VU1 or GS catching up |
| VU1 | highest, performance core | empty queue |
| GS / submission | high | empty queue, free frame slot |
| PSO workers (1-2) | utility | job queue |
| Cache writer | background | job queue |
| Audio callback | real time | **nothing, ever** |

One thread per PS2 chip would be slower. The EE reads VU0 registers directly
(COP2) and polls the IOP often, so locking costs more than it gains. VU1 is the
exception: data enters through VIF1 and leaves through the GIF, so it splits off
cleanly.

The A16 has only two performance cores, and the EE and VU1 threads need both. The
GS thread may land on an efficiency core, so keep its work per draw small.

## Queues

The packet queues use [`spsc_ring.h`](../include/ps2bp/spsc_ring.h).

1. The producer writes slots, then publishes `head` with **release**.
2. The consumer loads `head` with **acquire**, then reads the slots.
3. A packet is pushed whole or not at all, so the GS never sees half a GIF tag.
4. Each side caches the other's index, so the shared line moves only when needed.

Pipeline requests have several producers. Use a mutex-protected queue there: they
are rare, and a lock-free MPSC queue would add risk without a measurable gain.

`seq_cst` is needed in one place, the sleep/wake handshake. The consumer sets "I am
sleeping" and re-checks the queue. The producer publishes and then checks the flag.
Both need store-load ordering, which acquire/release does not give.

**GIF path order.** PATH1, PATH2 and PATH3 must reach the GS in the order the GIF
unit chose. With VU1 on its own thread, the EE inserts a placeholder in the GS queue
for each XGKICK batch, and the GS thread waits there until VU1 delivers. Without it,
geometry flickers or disappears.

## Fences between units

| Event | Rule |
|---|---|
| EE writes VU1 memory | Send it through the VIF1 queue, never directly |
| EE reads VU1 state (`VPU_STAT`, VU1 memory) | Drain the VU1 queue first |
| EE waits for GS `FINISH` | Complete it when the GS *thread* passes the mark, not the GPU |
| DMA into EE RAM | Write, tell the SMC tracker, then raise the interrupt |
| EE to IOP (SIF) | Same thread, synchronised at scheduled events |
| Code cache reset | Only while every thread is outside JIT code |

## Memory budget (6 GB phone)

| Region | Budget |
|---|---|
| Guest memories (EE 32 MB, IOP 2 MB, GS 4 MB, others) | 40 MB |
| Code caches | 128 MB |
| Render targets and texture cache | 512 MB, evict above |
| Staging, uniform and readback rings | 64 MB |
| Shader and pipeline objects | 128 MB |
| **Total** | **about 870 MB** |

The iOS limit depends on the device and on the `increased-memory-limit`
entitlement. Read `os_proc_available_memory()` at start and shrink the texture cache
first.
