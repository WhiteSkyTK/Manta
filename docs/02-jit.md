# 2. JIT and fallback execution

## Pipeline

| Stage | Rule |
|---|---|
| **Fetch** | Read guest words only after the page is protected (`add_block` first) |
| **Decode** | End at a branch and its delay slot, at `SYSCALL`/`ERET`, or at a size limit |
| **IR** | SSA per block. Values are 32, 64 or 128 bits, with a "known sign-extended" flag |
| **Optimise** | Constant folding, `LUI`+`ORI` merging, dead-flag removal, load/store pairing |
| **Allocate** | Linear scan in the block. Hot guest registers stay pinned across links |
| **Emit** | Write through the RW alias, then flush the instruction cache on the RX alias |
| **Link** | Direct `B` to a known target, otherwise to the dispatcher |
| **Guard** | Entry check for blocks on manually tracked pages |

### Register plan (AArch64)

| Registers | Use |
|---|---|
| `x19` / `x20` / `w21` | CPU state / fastmem base / cycles until the next event |
| `x22-x28` | Pinned guest GPRs, low 64 bits |
| `x0-x15` | Allocatable, spilled at calls |
| `x16`, `x17` | Veneers only |
| `x18` | **Never touch.** The platform reserves it on iOS and Android |
| `v8-v15` | Pinned, but calls preserve only the low 64 bits |
| other `v` | VF registers and 128-bit GPRs |

### Accuracy rules

- **Delay slots.** Evaluate the condition before the slot runs, because the slot may
  overwrite the compared register. "Likely" branches skip the slot when not taken.
- **Exception in a delay slot.** Report the branch address and set `Cause.BD`. Keep a
  side table from host offset to guest PC instead of storing the PC every time.
- **Events.** Check at block ends and backward branches only.
- **Idle loops.** If a block loops to itself without side effects, skip to the next
  event. Never do this for a block with a manual entry check.

### Floats

The PS2 has no NaN, infinity or denormals, and it rounds toward zero.

- Set `FPCR.FZ` and `FPCR.RMode = 0b11` around JIT code and restore them after.
- Clamp with integer minimums, so a NaN keeps its sign:
  [`ps2_float.h`](../include/ps2bp/ps2_float.h).
- Do not put C++ float expressions in that FPCR scope. The compiler may move them out.
  This repo's first ARM64 test failed for exactly that reason.

| Clamp mode | Clamps |
|---|---|
| None | Nothing |
| Normal | FMAC results, 2 NEON instructions each |
| Extra | Operands as well |
| Extra + preserve sign | Operands, keeping the sign of NaN values |

## Fastmem

Reserve 4 GB of address space and map guest RAM into it, so a guest load becomes one
`LDR`. When an access faults, replace it with a branch to a slow path and resume.
A software page table (vTLB) must exist as a fallback, because:

1. iOS may refuse the 4 GB reservation without `extended-virtual-addressing`.
2. A 4 KB guest mapping fits a 16 KB host page only if its neighbours line up too.
3. Hardware registers cannot be mapped. Patch those sites after the first fault.

**TLB shootdowns.** Removing access with `mprotect` interrupts every core that runs
the process. Protect whole host pages, and stop protecting a page that keeps faulting.

## Self-modifying code

Implemented and fuzz-tested in [`smc.h`](../include/ps2bp/smc.h). The hot path:

```cpp
// A write fault makes the whole host page writable, so EVERY block in the group must
// die, including blocks on the neighbouring 4 KB guest pages.
FaultResult on_write_fault(u32 offset, BlockId running)
{
    Group& grp = groups_[offset / page_];
    if (grp.mode != Mode::Protected)
        return {};                                   // not ours: next handler
    const bool died = kill_all(copy_of(grp.blocks), running);
    grp.mode = ++grp.faults > max_faults_ ? Mode::Manual : Mode::Untracked;
    host_.protect(group_start(offset), page_, /*writable=*/true);
    return {true, died};                             // died: leave the block after this store
}
```

Do not reuse a dead block's memory at once: the EE thread may still be inside it.
Free it when that thread is back in the dispatcher.

**Linking.** Patch exactly one `B` instruction. ARM64 allows that change while another
core executes it, but not a change to a `MOVZ/MOVK` sequence. `B` reaches ±128 MB, so
keep each code cache below that.

## Code memory

| Platform | Method |
|---|---|
| Android | `memfd_create` mapped twice, RX and RW ([`jit_memory.cpp`](../src/jit_memory.cpp)). If policy blocks it, toggle with `mprotect` |
| macOS | `MAP_JIT` + `pthread_jit_write_protect_np` |
| iOS before 26 | Debugger attached once (`CS_DEBUGGED`), then toggle with `mprotect` |
| iOS 26+, no TXM | RX mapping + RW alias from `vm_remap` |
| iOS 26+, TXM (A15 and newer, so also the A16) | The debugger prepares the RX region, then `vm_remap` |

On TXM devices, `MAP_JIT` does not work for sideloaded apps. The known sequence:

1. Check `CS_DEBUGGED` with `csops`. Without a debugger, `brk` kills the process.
2. `mmap` the region as RX.
3. `x16 = 1`, `x0 = address`, `x1 = size`, `brk #0xf00d`. StikDebug's `universal.js`
   answers this. The legacy protocol is `brk #0x69`.
4. Create the RW alias with `vm_remap(copy = false)`.
5. `x16 = 0`, `brk #0xf00d` to detach.

Run step 3 on a helper thread with a timeout, because it can hang. ARMSX2 has a working
version: `DarwinMisc::MmapCodeDualMap` in `common/Darwin/DarwinMisc.cpp`. **This repo
has no iOS code, because it could not be tested on a device.**

After every write, call `sys_icache_invalidate` (Apple) or `__builtin___clear_cache`
(others) **on the RX address**. A thread already in that range also needs an `ISB`.

## Two tracks on iOS

```text
CS_DEBUGGED is set and a test stub in RX memory returns 42?
  yes -> Track A: JIT
  no  -> Track B: no JIT
```

Run the stub. Flags alone do not prove that memory is executable.

**Track A** (sideloaded, debugger attached) is everything above.

**Track B** (App Store) may not generate CPU code at run time:

| Part | Method |
|---|---|
| EE, IOP | Cached interpreter: decode once into handler pointers + operands, chain with `[[clang::musttail]]`, fuse common pairs |
| VU0, VU1 | The same with NEON handlers. Compute flags only when they are read |
| VU1, experimental | Translate stable programs to **Metal compute shaders**, which iOS may compile at run time. Results must return to the GIF path in order |
| Ahead of time | Compile this game's code on a Mac and link it into a private build. It contains game code, so it cannot be shared |

> **Limit.** Do not expect Track B to hold full speed in Jak X. PCSX2's wiki also notes
> that its own EE interpreter does not boot this game. Track B is a compatibility mode.

## A better source than machine code

Jak X was written mostly in GOAL, Naughty Dog's own language. **OpenGOAL** decompiles
and recompiles it natively, and it released a Jak X beta in December 2026. For this
one game, a native port removes the EE and VU costs that this document only reduces.
Its official builds are for PCs, not phones.
